#include "camera_control.h"

namespace osr
{

const char* camera_state_name(int state)
{
  switch (state) {
  case kCameraStarting:
    return "starting";
  case kCameraRunning:
    return "running";
  case kCameraStopping:
    return "stopping";
  case kCameraFailed:
    return "failed";
  case kCameraIdle:
  default:
    return "idle";
  }
}

}  // namespace osr
