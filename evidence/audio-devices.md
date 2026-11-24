# Evidence: several audio devices per source

A device source records one BWF track per audio device, alongside its video. Every number below is
from the capture box (gst-plugins 1.28.7, patched `mxfmux` from `build/vcpkg/gst-plugins`), not from
reading the app's own structures back.

## Gate

`tools/build-and-test.sh build/gate` in the worktree: **17/17 tests pass** (9 before this change).
The new cases pin the session file's audio field (v2 with two devices, v2 with none, a v1 line
loading as one) and the branch construction (two devices -> two `intersink_a`, two `intersrc_a`, two
`mux.` branches; one device -> the same chain as before under an indexed name).

## A device source with two audio devices

Pipeline as the app builds it: `v4l2src /dev/video2` + RTC timecode + DNxHR HQ, and both devices
(UGREEN HDMI Capture audio, Zoom H1) each converted to the IPC contract and into their own `mux.`
request pad.

```
ffprobe /tmp/osr-2dev.mxf
  index=0 codec_name=dnxhd     width=1920 height=1080
  index=1 codec_name=pcm_s24le sample_rate=48000 channels=2
  index=2 codec_name=pcm_s24le sample_rate=48000 channels=2
  TAG:timecode=22:07:47:27
```

Three streams in one file and a real time-of-day timecode.

## A device source with one audio device

Same pipeline with the H1 branch removed: `index=0 dnxhd`, `index=1 pcm_s24le`,
`TAG:timecode=22:08:07:07` - two streams, exactly what this source produced before the change.

## session.conf

Run with the real binary (`~/osr-audio-wt/build/gate/OpenStudioRecorder`), the app's own load/save
path:

| file written before start | what the app left behind |
| --- | --- |
| `v 1` + `device /dev/video2 <hdmi-audio> cam0` | `v 2` + the same single identity, filename kept |
| `v 2` + `device /dev/video2 <hdmi-audio>\|<h1> cam0` | unchanged: both identities, in order |
| `v 2` + `device /dev/video2 - cam0` | unchanged: `-` (no audio) |

The log line `Session: restored 1 source(s)` accompanies each run.

## Drift (`tools/audio-drift-check.py`)

38.6 minutes (2314.5 s of video) of two-device audio + video, ProRes into Matroska:

```
video: first=0.000000s last=2314.514000s span=2314514.0 ms packets=25770

track  codec  start_offset_ms  end_offset_ms  drift_ms  audio_span_ms
    1  pcm_s24le             14.0          443.0     429.0      2314943.0
    2  pcm_s24le             20.0          551.0     531.0      2315045.0

worst |drift| = 531.0 ms over 38.6 min of take
```

Both tracks run slow against the video: +429 ms (HDMI capture audio) and +531 ms (H1), i.e. about
11-14 ms per minute. Scaled to the 30 minutes the plan asks about that is 330-410 ms - far past the
~40 ms the plan treats as the point to stop at. Clocking was not changed.

The take is 38.6 min rather than 30 because the fixed-length stop did not tear the live pipeline
down; the SIGINT/EOS never completed and the file was closed with SIGTERM after the recording had
already stopped growing.

## Known blocker: `mxfmux` segfaults on a second BWF track

The MXF path cannot carry the second track beyond a fraction of a second when both audio branches
are `pipewiresrc` with `do-timestamp=true` (the app's audio source element sets it):

```
Thread 4 "mux:src" received signal SIGSEGV
0x00007fffebc81cbe in gst_mxf_mux_handle_buffer (... pad=vc3_video_sink_0)
    at ../gst/mxf/mxfmux.c:1495
```

Reproduced on every run (3 of 3) within ~1.9 MB of output; `p mux->index_table->len` = 1,
`mux->current_index_pos` = 0, `pad->pos` = 6 at the fault. The same pipeline with
`audiotestsrc` for both audio branches, or with one audio branch, does not fault, and neither does
the two-device MXF with `do-timestamp` removed from the two `pipewiresrc` branches
(`/home/pat/takes/e2.mxf`: 20.7 s, dnxhd + 2 x pcm_s24le, timecode `22:24:56:04`). The fault is in
the patched muxer's index bookkeeping, not in the routing: the second track is written correctly
until the muxer faults.

Consequence: two-device **MXF** records are not usable until that is fixed (or the audio timestamp
source is changed - a clocking decision, which this change deliberately did not make). The
measurement above was therefore taken through the app's other record path, ProRes/Matroska.
