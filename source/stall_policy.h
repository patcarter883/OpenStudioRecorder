#pragma once

#include <cstdint>

// When a camera's capture branch is treated as dead.
//
// A branch can stop delivering frames with no GStreamer ERROR and no EOS: a failed URB resubmit
// leaves the pipeline PLAYING and silent. During a take that silence is destructive, because the
// other branches keep running - the muxer then writes a track longer than the video it holds, and
// the file's index ends up past the last picture (unreadable in an NLE, and the failure only shows
// up after the event). Silence must therefore cause a segment rotation, not just a red indicator.
//
// Kept here so the decision is unit-tested without GStreamer, a device or a pipeline: the cases
// that matter are exactly the boundaries of this predicate.
namespace osr
{

struct StallPolicy
{
  // A take is live, and this camera has produced no frames for this long.
  int64_t stall_seconds = 4;
  // A segment that has only just started must be given time to produce its first frames: a camera
  // coming up is silent for a moment by nature, and rotating it then would loop forever.
  int64_t arming_seconds = 8;

  auto should_restart(bool recording, bool gave_up, int64_t seconds_since_frames_moved,
                      int64_t seconds_since_first_frames) const -> bool
  {
    if (!recording)
      return false;  // preview-only: nobody is writing a file, so silence costs nothing
    if (gave_up)
      return false;  // the thread has already stopped trying; flagging it again adds nothing
    if (seconds_since_first_frames < arming_seconds)
      return false;
    return seconds_since_frames_moved >= stall_seconds;
  }
};

}  // namespace osr
