#!/usr/bin/env bash
# Verify the HTJ2K record leg end to end, in the shape build_encode_pipeline() builds:
#   videoconvert -> openjphenc -> mxfmux (+ a PCM audio branch)
#
# The element ships with the app (source/gst-plugin/openjphenc), so point GST_PLUGIN_PATH at the
# directory holding libgstopenjph.so - normally <exe dir>/gst-plugins beside the recorder.
#
# Asserts, in order:
#   1. the element is registered
#   2. an MXF is produced carrying codec_name=jpeg2000 and one PCM audio stream
#   3. reversible=true is genuinely lossless: decoded output is bit-identical to the source
#   4. the codestream carries the CAP marker (ff 50) that marks it as Part 15, not classic J2K
set -euo pipefail

PLUGIN_DIR=${PLUGIN_DIR:-}
SRC=${SRC:-/home/pat/workspace/video/research/bench-codec-intra-20261121/ref_derf_12f.yuv}
WORK=${WORK:-${TMPDIR:-/tmp}/osr-htj2k-verify}
FRAMES=${FRAMES:-30}
mkdir -p "$WORK"

if [ -n "$PLUGIN_DIR" ]; then
  export GST_PLUGIN_PATH="$PLUGIN_DIR${GST_PLUGIN_PATH:+:$GST_PLUGIN_PATH}"
fi

echo "== 1. element registration"
gst-inspect-1.0 openjphenc > /dev/null
echo "   openjphenc registered from: $(gst-inspect-1.0 openjphenc | sed -n 's/^  Filename *//p' | head -1)"

echo "== 2. record leg -> MXF with audio (8-bit 4:2:2, the capture's own shape)"
# Explicit pads: mxfmux takes JPEG 2000 on jpeg2000_video_sink_%u and PCM on bwf_audio_sink_%u.
# The app links its encoder chain to the muxer automatically, which resolves to the same pads.
# No muxer properties: component-depth is VC-3 only, and the app does not pass it for HTJ2K.
gst-launch-1.0 -q \
  mxfmux name=mux \
  videotestsrc num-buffers=$FRAMES pattern=ball \
  ! video/x-raw,format=YUY2,width=1920,height=1080,framerate=30/1 \
  ! videoconvert ! openjphenc reversible=false qstep=0.0156 \
  ! mux.jpeg2000_video_sink_0 \
  audiotestsrc num-buffers=$FRAMES \
  ! audio/x-raw,format=S24LE,rate=48000,channels=2,layout=interleaved \
  ! mux.bwf_audio_sink_0 \
  mux.src ! filesink location="$WORK/take.mxf" sync=false async=false

ffprobe -v error -show_entries stream=codec_name,pix_fmt,width,height -of csv=p=0 "$WORK/take.mxf" \
  | tee "$WORK/streams.txt"
grep -q '^jpeg2000' "$WORK/streams.txt" || { echo "FAIL: no jpeg2000 stream"; exit 1; }
grep -q '^pcm' "$WORK/streams.txt" || { echo "FAIL: no audio stream"; exit 1; }
echo "   OK: jpeg2000 essence + PCM audio in one MXF"

echo "== 3. reversible mode is bit-exact"
ffmpeg -v error -y -f rawvideo -pix_fmt yuv420p -s 1920x1080 -i "$SRC" \
  -vf format=yuv422p -frames:v 2 "$WORK/src422.yuv"
split -b $((1920*1080*2)) -d -a 2 "$WORK/src422.yuv" "$WORK/f"
for n in 00 01; do
  mv "$WORK/f$n" "$WORK/f$n.yuv"
  gst-launch-1.0 -q filesrc location="$WORK/f$n.yuv" \
    ! rawvideoparse format=Y42B width=1920 height=1080 framerate=30/1 \
    ! openjphenc reversible=true \
    ! filesink location="$WORK/f$n.j2c" > /dev/null 2>&1
  ojph_expand -i "$WORK/f$n.j2c" -o "$WORK/f$n.dec.yuv" > /dev/null
done
cat "$WORK/f00.dec.yuv" "$WORK/f01.dec.yuv" > "$WORK/dec_all.yuv"
if cmp -s "$WORK/src422.yuv" "$WORK/dec_all.yuv"; then
  echo "   OK: decode is byte-identical to the source (lossless)"
else
  echo "FAIL: reversible=true did not round-trip bit-exactly"
  exit 1
fi

echo "== 4. Part 15 marker"
if head -c 400 "$WORK/f00.j2c" | xxd -p | tr -d '\n' | grep -q 'ff50'; then
  echo "   OK: CAP marker (ff 50) present - this is HTJ2K, not classic JPEG 2000"
else
  echo "FAIL: no CAP marker; the codestream is classic JPEG 2000"
  exit 1
fi

echo "ALL CHECKS PASSED  (artifacts in $WORK)"
