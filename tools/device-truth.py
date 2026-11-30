#!/usr/bin/env python3
"""Ask a capture device what it is actually sending, at all three levels.

A UVC host cannot read the HDMI wire: the capture chip consumes the AVI/SPD
InfoFrames, so nothing the camera puts on the cable reaches the host. What is
available is three progressively more honest levels, and a take can only be
judged if all three are known at once:

  advertised  the intervals and colourimetry the device's descriptors offer
  negotiated  the format and timeperframe the pipeline actually agreed to
  delivered   what leaves the wire - arrival interval distribution, and how
              many frames are repeats of their predecessor

The gap between the second and third is where a rate-converting chip (MS2130/
MS2131 class: "output is a configured framerate, irregardless of the input
framerate") silently manufactures duplicates. A frame count cannot show it -
a converter always delivers its nominal cadence - so the measurement that
matters is arrival spacing: a chip repeat puts two buffers microseconds apart,
which is a different signature from a static scene producing identical images
at normal spacing.

    tools/device-truth.py                    # descriptors + negotiation only
    tools/device-truth.py --capture 30       # plus a 30 s delivery sample
    tools/device-truth.py --capture 30 --json
    tools/device-truth.py --devices /dev/video0 /dev/video2 --capture 30

Read-only against the devices. Run it on the capture box; the units must be
attached and, for --capture, the cameras must be sending a signal. Do not run
it while the recorder is recording the same device - two consumers on one UVC
node drop buffers and invalidate the result.
"""

import argparse
import collections
import json
import os
import re
import subprocess
import sys

BY_ID = "/dev/v4l/by-id"


def run(cmd, timeout=60):
    """Return (stdout+stderr, ok). A missing tool is a finding, not a crash."""
    try:
        p = subprocess.run(cmd, capture_output=True, text=True, timeout=timeout)
        return p.stdout + p.stderr, p.returncode == 0
    except FileNotFoundError:
        return f"(missing tool: {cmd[0]})", False
    except subprocess.TimeoutExpired:
        return "(timeout)", False


def candidate_devices(explicit):
    if explicit:
        return explicit
    devs = []
    if os.path.isdir(BY_ID):
        for name in sorted(os.listdir(BY_ID)):
            if "video-index0" in name:
                devs.append(os.path.realpath(os.path.join(BY_ID, name)))
    if not devs and os.path.isdir("/dev"):
        devs = [f"/dev/{n}" for n in sorted(os.listdir("/dev"))
                if re.fullmatch(r"video\d+", n)]
    seen, out = set(), []
    for d in devs:
        if d not in seen:
            seen.add(d)
            out.append(d)
    return out


def usb_identity(dev):
    """VID:PID, bus position and product from sysfs - not from a name."""
    node = os.path.basename(os.path.realpath(dev))
    driver = None
    try:
        with open(f"/sys/class/video4linux/{node}/device/uevent") as fh:
            for line in fh:
                if line.startswith("DRIVER="):
                    driver = line.strip().split("=", 1)[1]
    except OSError:
        pass
    usb, cur = {}, f"/sys/class/video4linux/{node}/device"
    for _ in range(5):
        try:
            cur = os.path.dirname(os.path.realpath(cur))
        except OSError:
            break
        for field in ("idVendor", "idProduct", "busnum", "devnum", "product"):
            path = os.path.join(cur, field)
            if field in usb or not os.path.exists(path):
                continue
            try:
                with open(path) as fh:
                    usb[field] = fh.read().strip()
            except OSError:
                pass
        if "idVendor" in usb:
            break
    return {
        "driver": driver,
        "vid_pid": (f"{usb['idVendor']}:{usb['idProduct']}"
                    if "idVendor" in usb and "idProduct" in usb else None),
        "bus_position": (f"{usb['busnum']}/{usb['devnum']}"
                         if "busnum" in usb and "devnum" in usb else None),
        "product": usb.get("product"),
    }


def advertised(dev):
    """Formats, sizes and discrete frame intervals from the descriptors."""
    out, ok = run(["v4l2-ctl", "-d", dev, "--list-formats-ext"])
    if not ok and "missing tool" in out:
        return [], out
    rows, fmt = [], None
    for line in out.splitlines():
        m = re.match(r"\s*\[\d+\]:\s+'(\w+)'\s+\(([^)]*)\)", line)
        if m:
            fmt = f"{m.group(1)} ({m.group(2)})"
            continue
        m = re.search(r"Size:\s+Discrete\s+(\d+x\d+)", line)
        if m:
            rows.append({"format": fmt, "size": m.group(1), "fps": []})
            continue
        m = re.search(r"Interval:\s+Discrete\s+([\d.]+)s\s+\(([\d.]+)\s+fps\)", line)
        if m and rows:
            rows[-1]["fps"].append(float(m.group(2)))
    return rows, None


def negotiated(dev):
    """The format and timeperframe the device is actually set to."""
    out, ok = run(["v4l2-ctl", "-d", dev, "--get-fmt-video", "--get-parm"])
    if not ok and "missing tool" in out:
        return {}, out
    def grab_f(pattern):
        m = re.search(pattern, out)
        return float(m.group(1)) if m else None

    def grab_s(pattern):
        m = re.search(pattern, out)
        return m.group(1) if m else None

    size = re.search(r"Width/Height\s*:\s*(\d+)/(\d+)", out)
    return {
        "fourcc": grab_s(r"Pixel Format\s*:\s*'(\w+)'"),
        "size": f"{size.group(1)}x{size.group(2)}" if size else None,
        "fps": grab_f(r"Frames per second\s*:\s*([\d.]+)"),
        "timeperframe_s": grab_f(r"Time per frame\s*:\s*([\d.]+)"),
    }, None


FFMPEG_FORMAT = {"YUYV": "yuyv422", "MJPG": "mjpeg", "NV12": "nv12", "BGR3": "bgr24"}


def delivered(dev, seconds, fourcc, size, fps):
    """Arrival spacing and repeat estimate over a real capture, in one device open."""
    import tempfile
    rate = str(int(round(fps or 30)))
    video_format = FFMPEG_FORMAT.get((fourcc or "YUYV").upper(), (fourcc or "yuyv422").lower())
    with tempfile.NamedTemporaryFile(suffix=".md5", delete=False) as tmp:
        path = tmp.name
    base = ["ffmpeg", "-hide_banner", "-y", "-v", "info",
            "-f", "v4l2",
            "-input_format", video_format,
            "-video_size", size or "1920x1080",
            "-framerate", rate, "-t", str(seconds), "-i", dev,
            "-vf", "showinfo", "-f", "framemd5", path]
    out, ok = run(base, timeout=seconds + 120)
    try:
        with open(path) as fh:
            md5_text = fh.read()
    except OSError:
        md5_text = ""
    finally:
        try:
            os.unlink(path)
        except OSError:
            pass
    pts = [float(x) for x in re.findall(r"pts_time:([\d.]+)", out)]
    intervals = sorted(round(b - a, 4) for a, b in zip(pts, pts[1:]) if b > a)
    hashes = [l.split(",")[-1].strip() for l in md5_text.splitlines()
              if l and not l.startswith("#")]
    repeats = sum(1 for a, b in zip(hashes, hashes[1:]) if a == b)

    result = {"frames": len(hashes), "capture_s": seconds,
              "repeat_frames": repeats, "ok": ok}
    if not hashes:
        # Surface why, rather than reporting a silent zero.
        result["error_tail"] = [l for l in out.splitlines() if l.strip()][-4:]
    if intervals:
        nominal = 1.0 / (fps or 30.0)
        result.update({
            "interval_p50_s": intervals[len(intervals) // 2],
            "interval_p95_s": intervals[min(len(intervals) - 1, int(len(intervals) * 0.95))],
            "interval_max_s": intervals[-1],
            "nominal_interval_s": round(nominal, 4),
            "bursty_pairs": sum(1 for x in intervals if x < nominal * 0.5),
            "common_intervals": [[k, v] for k, v in collections.Counter(intervals).most_common(5)],
        })
    return result


def report(dev, capture_s):
    entry = {"device": dev}
    entry.update(usb_identity(dev))
    rows, err = advertised(dev)
    entry["advertised"] = rows
    if err:
        entry["advertised_error"] = err
    cur, err = negotiated(dev)
    entry["negotiated"] = cur
    if err:
        entry["negotiated_error"] = err

    # A negotiated interval the device never advertised is itself a finding.
    if cur.get("fps") and rows:
        offered = {round(f, 2) for r in rows if r["size"] == cur.get("size") for f in r["fps"]}
        entry["negotiated_was_offered"] = (round(cur["fps"], 2) in offered) if offered else None

    if capture_s and cur.get("fourcc") and cur.get("size"):
        entry["delivered"] = delivered(dev, capture_s, cur["fourcc"], cur["size"], cur["fps"])
    return entry


def main():
    ap = argparse.ArgumentParser(
        description=(__doc__ or "Ask a capture device what it is actually sending.").splitlines()[0])
    ap.add_argument("--capture", type=int, default=0, metavar="SECONDS",
                    help="sample delivery for this many seconds (0 = descriptors only)")
    ap.add_argument("--devices", nargs="*", default=None,
                    help="explicit device paths (default: every video node found)")
    ap.add_argument("--json", action="store_true", help="emit JSON instead of text")
    args = ap.parse_args()

    devs = candidate_devices(args.devices)
    if not devs:
        print("no V4L2 video devices present (nothing attached?)")
        return 0

    entries = [report(d, args.capture) for d in devs]

    if args.json:
        print(json.dumps(entries, indent=2))
        return 0

    for e in entries:
        print("=" * 78)
        print(f"device            {e['device']}")
        if e.get("vid_pid"):
            print(f"usb               {e['vid_pid']}  bus {e.get('bus_position')}  "
                  f"{e.get('product') or ''}")
        if e.get("driver"):
            print(f"driver            {e['driver']}")
        for r in e["advertised"]:
            fps = ", ".join(f"{f:g}" for f in r["fps"]) or "(no discrete intervals)"
            print(f"advertises        {str(r['format']):26} {r['size']:10} {fps}")
        cur = e["negotiated"]
        if cur.get("fourcc"):
            print(f"negotiated        {cur['fourcc']} {cur['size']} "
                  f"timeperframe={cur['timeperframe_s']}s  ({cur['fps']} fps)")
        if e.get("negotiated_was_offered") is False:
            print("NOTE              negotiated rate is NOT one the device advertises")
        d = e.get("delivered")
        if d:
            print(f"captured          {d['frames']} frames in {d['capture_s']}s")
            if "interval_p50_s" in d:
                print(f"arrival interval  p50={d['interval_p50_s']:.4f}s "
                      f"p95={d['interval_p95_s']:.4f}s max={d['interval_max_s']:.4f}s "
                      f"nominal={d['nominal_interval_s']:.4f}s")
                print(f"bursty pairs      {d['bursty_pairs']} intervals under half a frame")
            print(f"repeats           {d['repeat_frames']} of {d['frames']} frames "
                  f"identical to their predecessor")
            if d.get("error_tail"):
                for line in d["error_tail"]:
                    print(f"  ffmpeg          {line}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
