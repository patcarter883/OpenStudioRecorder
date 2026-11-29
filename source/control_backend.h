#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

// What the control API may ask of the recorder, and nothing more: no GStreamer, no FLTK, no sockets.
// The HTTP handler is a pure function over this interface, so the gate drives the whole API with a
// stub instead of a rig, a pipeline or a window.
namespace osr::control
{

// One camera as the API reports it. Everything here is read from state a camera thread already
// publishes; nothing in this snapshot can start, stop or block a camera.
struct CameraSnapshot
{
  std::size_t index = 0;
  std::string label;   // the operator's label for this camera, from the session
  std::string state;   // osr::camera_state_name(): idle, starting, running, stopping, failed
  double fps = 0.0;    // frames per second arriving from this camera now
  std::int64_t drops = 0;
  std::uint64_t frames = 0;
  std::string file;    // the segment this camera is writing; empty before its first segment
  std::string error;   // the last warning or failure recorded for this camera
};

// Not `Status`: Xlib defines that as a macro, and main.cpp sees Xlib through FLTK.
struct RecorderStatus
{
  std::string session;  // idle | preview | recording
  std::string root;     // the take's output root, which every file name is built from
  std::vector<CameraSnapshot> cameras;
};

class Backend
{
 public:
  virtual ~Backend() = default;

  virtual RecorderStatus status() = 0;

  // Each action returns false with `reason` filled in when it cannot run as asked; the API turns
  // that into 409. True means ACCEPTED, not finished: stopping a camera waits for its muxer to
  // write a footer, so the work is queued on a worker and the caller must poll status().
  virtual bool camera_start(std::size_t index, std::string& reason) = 0;
  virtual bool camera_stop(std::size_t index, std::string& reason) = 0;
  virtual bool camera_restart(std::size_t index, std::string& reason) = 0;
  virtual bool session_start(bool record, std::string& reason) = 0;
  virtual bool session_stop(std::string& reason) = 0;
  virtual bool config_reload(std::string& reason) = 0;
};

}  // namespace osr::control
