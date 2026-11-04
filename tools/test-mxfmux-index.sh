#!/usr/bin/env bash
# Regression test for the patched mxfmux index implementation.
#
# Covers the three ways the index used to break:
#   1. a clean capture still writes one contiguous segment (no regression)
#   2. dropped frames (a gap larger than the int8 temporal offset) no longer abort the process
#   3. a file longer than one index segment advances the next segment's start position
#
# usage: tools/test-mxfmux-index.sh <plugin-dir> [--long]
#   <plugin-dir> is the directory holding the patched libgstmxf.so
#                (see tools/build-patched-gstmxf-linux.sh, default build/patched-gst-plugins)
#   --long       also run the 6200-frame segment-rollover case (about a minute)
set -euo pipefail

PLUGIN_DIR="${1:?usage: test-mxfmux-index.sh <plugin-dir> [--long]}"
LONG=0
[ "${2:-}" = "--long" ] && LONG=1

HERE="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
SO="$PLUGIN_DIR/libgstmxf.so"
[ -f "$SO" ] || { echo "error: $SO not found" >&2; exit 1; }

export GST_PLUGIN_PATH="$PLUGIN_DIR"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT

fail=0
work() { # <name> <out> <frames> <extra element chain or empty>
  local name="$1" out="$2" frames="$3" extra="${4:-}"
  set +e
  # shellcheck disable=SC2086
  gst-launch-1.0 -e videotestsrc num-buffers="$frames" \
    ! video/x-raw,format=Y42B,width=1280,height=720,framerate=30/1 \
    $extra ! avenc_dnxhd profile=1 threads=1 ! mxfmux ! filesink location="$out" \
    >"$TMP/$name.log" 2>&1
  local rc=$?
  set -e
  if grep -q "assertion failed" "$TMP/$name.log"; then
    echo "FAIL $name: mxfmux aborted (index assertion)"
    fail=1
    return 1
  fi
  if [ "$rc" -ne 0 ]; then
    echo "FAIL $name: gst-launch exited $rc"
    fail=1
    return 1
  fi
  echo "PASS $name: completed"
  return 0
}

segments() { python3 "$HERE/mxf-index-segments.py" "$1" | sed -n 's/.*start=\([0-9]*\) duration=\([0-9]*\)/\1 \2/p'; }

# 1. clean capture: one segment, no gaps invented.
if work clean "$TMP/clean.mxf" 120 ""; then
  read -r count <<<"$(segments "$TMP/clean.mxf" | wc -l)"
  read -r start dur <<<"$(segments "$TMP/clean.mxf" | head -1)"
  if [ "$count" -eq 1 ] && [ "$start" -eq 0 ] && [ "$dur" -eq 120 ]; then
    echo "PASS clean: one segment 0..120"
  else
    echo "FAIL clean: expected one segment 0..120, got $count segment(s)"; fail=1
  fi
fi

# 2. dropped frames: must survive, and record the jump where it happened.
if work gap "$TMP/gap.mxf" 400 "! identity drop-probability=0.5"; then
  mapfile -t segs < <(segments "$TMP/gap.mxf")
  if [ "${#segs[@]}" -lt 2 ]; then
    echo "FAIL gap: expected the discontinuity to open a second segment, got ${#segs[@]}"
    fail=1
  else
    read -r s0 _ <<<"${segs[0]}"
    read -r s1 _ <<<"${segs[1]}"
    if [ "$s0" -eq 0 ] && [ "$s1" -gt "$s0" ]; then
      echo "PASS gap: discontinuity recorded as a new segment at $s1"
    else
      echo "FAIL gap: segment starts not increasing (${s0}, ${s1})"; fail=1
    fi
  fi
fi

# 3. rollover: >5957 frames must advance the next segment's start position.
if [ "$LONG" -eq 1 ]; then
  if work rollover "$TMP/roll.mxf" 6200 ""; then
    mapfile -t segs < <(segments "$TMP/roll.mxf")
    if [ "${#segs[@]}" -ne 2 ]; then
      echo "FAIL rollover: expected 2 segments, got ${#segs[@]}"; fail=1
    else
      read -r s0 d0 <<<"${segs[0]}"
      read -r s1 _ <<<"${segs[1]}"
      if [ "$s0" -eq 0 ] && [ "$s1" -eq "$d0" ]; then
        echo "PASS rollover: second segment starts at $s1 (= first duration)"
      else
        echo "FAIL rollover: second start $s1, expected $d0"; fail=1
      fi
    fi
  fi
fi

exit "$fail"
