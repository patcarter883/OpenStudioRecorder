#pragma once

#include <atomic>

// One camera's lifecycle, separate from the app-wide run/stop flags: a single camera can be stopped
// and started again while every other camera keeps recording. What such a stop must never do is touch
// another camera, so the flag logic lives here - where the gate can drive it without a pipeline, a
// device or a window - and the pipeline work stays in main.cpp.
namespace osr
{

// The value of SourceState::state. Idle is also what a camera that has never run carries.
enum CameraState : int
{
  kCameraIdle = 0,
  kCameraStarting = 1,
  kCameraRunning = 2,
  kCameraStopping = 3,
  kCameraFailed = 4
};

// The operator-facing name of a state; an unknown value reads as "idle" rather than as nothing.
const char* camera_state_name(int state);

// A camera whose thread is expected to be alive.
inline bool camera_is_active(int state)
{
  return state == kCameraStarting || state == kCameraRunning;
}

// Only a camera that is not already running may be started: starting one that is stopping would put
// two threads behind one slot.
inline bool camera_can_start(int state)
{
  return state == kCameraIdle || state == kCameraFailed;
}

// Mark this camera as starting and clear the stop it may still be carrying from an earlier stop.
inline void camera_begin_start(std::atomic<int>& state, std::atomic_bool& stop)
{
  stop.store(false);
  state.store(kCameraStarting);
}

// Ask this camera's thread to finish. False when there is nothing to stop, in which case nothing
// changes; the flags of every OTHER camera are never touched, which is what keeps one operator stop
// from ending the take.
inline bool camera_request_stop(std::atomic<int>& state, std::atomic_bool& stop)
{
  if (!camera_is_active(state.load()))
    return false;
  state.store(kCameraStopping);
  stop.store(true);
  return true;
}

// The thread is gone: the state it leaves behind is its own outcome, not the requester's.
inline void camera_finish(std::atomic<int>& state, bool gave_up)
{
  state.store(gave_up ? kCameraFailed : kCameraIdle);
}

}  // namespace osr
