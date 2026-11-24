#!/usr/bin/env python3
"""Measure per-audio-track A/V drift in a take recorded by OpenStudioRecorder.

Two devices whose crystals differ are muxed into one file; the muxer writes each as its own BWF
track. This script records a throwaway take with exactly that shape (one video + N audio branches
into one mxfmux instance) and then reports, per audio track, where the track starts and ends against
the video, and the drift between the two - the number the routing change has to be judged on.

    tools/audio-drift-check.py analyse TAKE.mxf
    tools/audio-drift-check.py record  --seconds 1800 --out /tmp/drift.mxf \
        --video 'v4l2src device=/dev/video0' \
        --audio 'pipewiresrc target-object=alsa_input.usb-HDMI' \
        --audio 'pipewiresrc target-object=alsa_input.usb-Zoom_H1'

Recording needs the app's own convention: S24LE/48k/2ch into mxfmux's BWF request pads via
`mux.`, with the RTC timecode stamper on the video leg. GST_PLUGIN_PATH must point at the patched
mxfmux (on the capture box: ~/OpenStudioRecorder/build/vcpkg/gst-plugins).
"""

import argparse
import csv
import io
import shlex
import subprocess
import sys

VIDEO_CAPS = ("video/x-raw,format=YUY2,width=1920,height=1080,framerate=30/1,"
              "pixel-aspect-ratio=1/1,chroma-site=dv")
IPC_CAPS = "audio/x-raw,format=F32LE,rate=48000,channels=2"
AUDIO_CAPS = "audio/x-raw,format=S24LE,rate=48000,channels=2"


def record(args: argparse.Namespace) -> int:
    if not args.audio:
        sys.exit("record: give at least one --audio source")
    # The app's own chain: capture converted to the F32LE IPC contract, then to the S24LE depth the
    # muxer is handed, one branch per device at its own request pad.
    branches: list[str] = []
    for src in args.audio:
        branches += shlex.split(src)
        branches += ["!", "audioconvert", "!", "audioresample", "!", IPC_CAPS, "!",
                     "queue", "!", "audioconvert", "!", "audioresample", "!", AUDIO_CAPS, "!",
                     "queue", "max-size-buffers=3", "!", "mux."]
    if args.container == "mkv":
        encoder = ["avenc_prores_ks", "name=encoder_v", "profile=3"]
        muxer = ["matroskamux", "name=mux"]
    else:
        encoder = ["avenc_dnxhd", "name=encoder_v", "threads=auto", "profile=3"]
        muxer = ["mxfmux", "name=mux", "component-depth=8"]
    pipeline = [
        "timeout", "--signal=INT", str(args.seconds),
        "gst-launch-1.0", "-e",
        *shlex.split(args.video), "!", VIDEO_CAPS,
        "!", "timecodestamper", "auto-resync=false", "set=always", "source=rtc",
        "!", "queue", "!", "videoconvert", "!", *encoder, "!",
        "queue", "max-size-buffers=3", "!", "mux.",
        *branches,
        *muxer, "!", "filesink", f"location={args.out}",
    ]
    print("+ " + " ".join(pipeline), flush=True)
    # SIGINT is gst-launch's clean stop: it sends EOS, so the muxer writes its footer and index.
    # `timeout` exits 124 when it had to stop the take, which is the normal end of a fixed take.
    result = subprocess.run(pipeline)
    return 0 if result.returncode in (0, 124) else result.returncode


def packets(path: str, selector: str) -> dict[int, list[float]]:
    """pts_time per stream index, in file order."""
    out = subprocess.run(
        ["ffprobe", "-v", "error", "-select_streams", selector,
         "-show_entries", "packet=stream_index,pts_time", "-of", "csv=p=0", path],
        check=True, capture_output=True, text=True).stdout
    by_stream: dict[int, list[float]] = {}
    for row in csv.reader(io.StringIO(out)):
        if len(row) < 2 or row[0] == "" or row[1] == "":
            continue
        by_stream.setdefault(int(row[0]), []).append(float(row[1]))
    for times in by_stream.values():
        times.sort()
    return by_stream


def analyse(path: str) -> int:
    streams = subprocess.run(
        ["ffprobe", "-v", "error", "-show_entries", "stream=index,codec_type,codec_name",
         "-of", "csv=p=0", path], check=True, capture_output=True, text=True).stdout
    print("streams:")
    for line in streams.strip().splitlines():
        print("  " + line)

    video = packets(path, "v")
    audio = packets(path, "a")
    if not video:
        sys.exit("analyse: no video packets")
    if not audio:
        sys.exit("analyse: no audio packets")

    v = next(iter(video.values()))
    v_first, v_last = v[0], v[-1]
    v_span_ms = (v_last - v_first) * 1000.0
    print(f"\nvideo: first={v_first:.6f}s last={v_last:.6f}s span={v_span_ms:.1f} ms "
          f"packets={len(v)}")

    print("\ntrack  codec  start_offset_ms  end_offset_ms  drift_ms  audio_span_ms")
    audio_indices = sorted(audio)
    worst = 0.0
    for stream_index in audio_indices:
        pts = audio[stream_index]
        first, last = pts[0], pts[-1]
        start_ms = (first - v_first) * 1000.0
        end_ms = (last - v_last) * 1000.0
        drift_ms = end_ms - start_ms
        span_ms = (last - first) * 1000.0
        codec = subprocess.run(
            ["ffprobe", "-v", "error", "-select_streams", str(stream_index),
             "-show_entries", "stream=codec_name", "-of", "csv=p=0", path],
            check=True, capture_output=True, text=True).stdout.strip()
        print(f"{stream_index:5d}  {codec:5s}  {start_ms:15.1f}  {end_ms:13.1f}  "
              f"{drift_ms:8.1f}  {span_ms:13.1f}")
        worst = max(worst, abs(drift_ms))

    print(f"\nworst |drift| = {worst:.1f} ms over {v_span_ms / 1000.0 / 60.0:.1f} min of take")
    return 0


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest="command", required=True)

    p_analyse = sub.add_parser("analyse", help="report per-track A/V drift in a recorded file")
    p_analyse.add_argument("file")

    p_record = sub.add_parser("record", help="record a throwaway two-device take")
    p_record.add_argument("--seconds", type=int, default=1800)
    p_record.add_argument("--out", default="/tmp/osr-audio-drift.mxf")
    p_record.add_argument("--container", choices=["mxf", "mkv"], default="mxf",
                          help="mxf (DNxHR) or mkv (ProRes): the app's two record paths")
    p_record.add_argument("--video", default="v4l2src device=/dev/video0 do-timestamp=true")
    p_record.add_argument("--audio", action="append",
                          help="a GStreamer audio source string; repeat for each device")

    args = parser.parse_args()
    return analyse(args.file) if args.command == "analyse" else record(args)


if __name__ == "__main__":
    sys.exit(main())
