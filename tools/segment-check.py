#!/usr/bin/env python3
"""Find (and optionally repair) recordings whose audio runs on past their picture.

A capture branch that stalls writes a file whose video track ends early while the audio track
keeps going. The MXF header then declares the audio length, so `ffprobe -show_streams` looks
normal - the only trustworthy measure is the last packet each track actually carries. Files in
that state are the ones an NLE refuses to open, or opens with a timeline that runs past the
picture and then crashes.

Default is read-only: it reports. With --repair it remuxes the file to its real picture length
(-c copy, so nothing is re-encoded), verifies the result, and only then swaps it in, keeping the
original under <dir>/.originals/ with the same relative path.

Usage:
    segment-check.sh DIR [DIR...]
    segment-check.sh --repair DIR
"""
import argparse
import json
import os
import shutil
import subprocess
import sys
import tempfile

CONTAINERS = (".mxf", ".mkv")
# A container rounds track boundaries; a sub-second gap is normal and not crash-triggering.
TOLERANCE_S = 1.2


def probe_streams(path):
    out = subprocess.run(
        ["ffprobe", "-v", "error", "-show_streams", "-show_format", "-of", "json", path],
        capture_output=True, text=True,
    )
    if out.returncode != 0:
        raise RuntimeError(out.stderr.strip() or "ffprobe failed")
    return json.loads(out.stdout)


def last_pts(path, stream):
    """The PTS of the last packet this stream really carries, or None when it carries none.

    Sequential by design: a broken index is the defect being measured, so it cannot be used to
    seek.
    """
    out = subprocess.run(
        ["ffprobe", "-v", "error", "-select_streams", stream,
         "-show_entries", "packet=pts_time", "-of", "default=nokey=1:noprint_wrappers=1", path],
        capture_output=True, text=True,
    )
    if out.returncode != 0:
        raise RuntimeError(out.stderr.strip() or "ffprobe packets failed")
    last = None
    for line in out.stdout.splitlines():
        line = line.strip().split(",")[0]
        try:
            value = float(line)
        except ValueError:
            continue
        if last is None or value > last:
            last = value
    return last


def frame_seconds(streams):
    for s in streams:
        if s.get("codec_type") != "video":
            continue
        rate = s.get("avg_frame_rate") or s.get("r_frame_rate") or "0/1"
        try:
            num, den = (int(x) for x in rate.split("/"))
            if num > 0 and den > 0:
                return den / num
        except ValueError:
            pass
    return 0.04


def measure(path):
    meta = probe_streams(path)
    streams = meta.get("streams", [])
    if not any(s.get("codec_type") == "audio" for s in streams):
        return None  # a silent camera has nothing to outlive its picture
    video_end = last_pts(path, "v:0")
    audio_ends = [last_pts(path, f"a:{i}")
                  for i in range(sum(1 for s in streams if s.get("codec_type") == "audio"))]
    audio_ends = [a for a in audio_ends if a is not None]
    if video_end is None:
        return {"video_end": None, "audio_end": max(audio_ends) if audio_ends else None,
                "gap": None}
    audio_end = max(audio_ends) if audio_ends else video_end
    return {"video_end": video_end, "audio_end": audio_end, "gap": audio_end - video_end,
            "frame": frame_seconds(streams)}


def repair(path, m):
    cut = m["video_end"] + m["frame"]  # the last picture, not the frame after it
    directory = os.path.dirname(path)
    fd, tmp = tempfile.mkstemp(suffix=os.path.splitext(path)[1], dir=directory)
    os.close(fd)
    try:
        subprocess.run(
            ["ffmpeg", "-v", "error", "-y", "-i", path, "-map", "0", "-c", "copy",
             "-t", f"{cut:.3f}", tmp],
            check=True, capture_output=True, text=True,
        )
        checked = measure(tmp)
        if checked is None or checked["gap"] is None or abs(checked["gap"]) > TOLERANCE_S:
            raise RuntimeError("repair did not align the tracks")
        backup = os.path.join(directory, ".originals", os.path.basename(path))
        os.makedirs(os.path.dirname(backup), exist_ok=True)
        if not os.path.exists(backup):
            shutil.copy2(path, backup)
        os.replace(tmp, path)
    finally:
        if os.path.exists(tmp):
            os.unlink(tmp)


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("paths", nargs="+")
    parser.add_argument("--repair", action="store_true",
                        help="remux flagged files to their real picture length")
    parser.add_argument("--tolerance", type=float, default=TOLERANCE_S)
    args = parser.parse_args()

    files = []
    for root in args.paths:
        if os.path.isfile(root):
            files.append(root)
            continue
        for directory, _, names in os.walk(root):
            if os.path.basename(directory) == ".originals":
                continue
            files.extend(os.path.join(directory, n) for n in sorted(names)
                         if n.lower().endswith(CONTAINERS))
    if not files:
        print("no recordings found", file=sys.stderr)
        return 2

    bad = 0
    for path in files:
        try:
            m = measure(path)
        except RuntimeError as error:
            bad += 1
            print(f"UNREADABLE  {path}: {error}")
            continue
        if m is None:
            print(f"skip        {path} (no audio track)")
            continue
        if m["video_end"] is None:
            bad += 1
            print(f"NO PICTURE  {path}: the video track carries no packets")
            continue
        gap = m["gap"]
        if abs(gap) <= args.tolerance:
            print(f"ok          {path}  (audio {gap:+.2f} s vs picture)")
            continue
        if gap < 0:
            print(f"TRUNCATED   {path}  (audio ends {gap:.2f} s BEFORE the picture - check the "
                  f"tail by eye before trusting it)")
            bad += 1
            continue
        bad += 1
        if not args.repair:
            print(f"AUDIO TAIL  {path}  (picture ends {m['video_end']:.2f} s, audio runs to "
                  f"{m['audio_end']:.2f} s: +{gap:.2f} s)")
            continue
        print(f"AUDIO TAIL  {path}  (+{gap:.2f} s) - repairing to {m['video_end']:.2f} s ...")
        try:
            repair(path, m)
            print(f"repaired    {path}")
            bad -= 1
        except (RuntimeError, subprocess.CalledProcessError) as error:
            detail = getattr(error, "stderr", "") or str(error)
            print(f"FAILED      {path}: {detail.strip().splitlines()[-1] if detail else error}")

    print(f"\n{len(files)} file(s), {bad} needing attention")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
