// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

#pragma once

#include <functional>
#include <string>
#include <vector>

// The recorder's operator surface, in toolkit-neutral terms.
//
// main.cpp is the recorder: it owns the GStreamer pipelines, the camera threads, the take lifecycle,
// the session and the control API. Everything it needs from a *window* is stated here and nothing
// else: no FLTK type, no Qt type, no event loop, no widget. Each toolkit supplies one implementation
// (fltk_recorder_ui for the shipped FLTK build, qt_recorder_ui for the Qt console) and both entry
// points then run the same osr::run_app().
//
// Threading contract - the one rule that matters:
//   * Every method except post() and schedule() is called on the UI thread only.
//   * A worker thread marshals with post() (or schedule() for a timer). It captures VALUES, never a
//     reference to something that dies with the worker's stack.
//   * No implementation may write a widget from the calling thread inside post(): post() queues onto
//     the toolkit's own event loop.

namespace osr
{

// Which chooser a device pick came from. Video/Audio are the first-source choosers; Audio2 is the
// optional second audio device of a new source.
enum class DeviceSlot
{
  Video,
  Audio,
  Audio2
};

class RecorderUi
{
 public:
  virtual ~RecorderUi() = default;

  // ---- transport buttons ---------------------------------------------------
  // The FLTK panel has two buttons whose labels flip; the Qt console derives the same state from
  // the real status document. Both are told the same thing, so neither invents a session.
  virtual void set_transport_state(const std::string& record_label, bool record_enabled,
                                   const std::string& preview_label, bool preview_enabled) = 0;

  // ---- the take's label field ---------------------------------------------
  virtual void set_filename(const std::string& text) = 0;
  virtual std::string filename() const = 0;

  // ---- the source roster ---------------------------------------------------
  // One already-formatted line per camera slot, in slot order.
  virtual void set_sources(const std::vector<std::string>& lines) = 0;
  virtual std::vector<std::string> sources() const = 0;
  // 0-based slot of the selected row, -1 when nothing is selected.
  virtual int selected_source() const = 0;
  virtual void select_source(int index) = 0;

  // ---- the log -------------------------------------------------------------
  // Safe from any thread, and never drops a line: the whole log is what an incident is answerable
  // from. append_log() may queue; log_buffer() is the accumulated text.
  virtual void append_log(const std::string& line) = 0;
  virtual std::string log_buffer() const = 0;

  // ---- the selected camera's state line ------------------------------------
  virtual void set_camera_state(const std::string& text) = 0;

  // ---- the device choosers -------------------------------------------------
  // Names only; main.cpp keeps the GstDevice* each index stands for. audio2_names carries the
  // "(none)" entry at index 0. A toolkit that has no chooser (the Qt console's Configure page
  // builds its roster from osr::Config) simply keeps the lists.
  virtual void set_devices(const std::vector<std::string>& video_names,
                           const std::vector<std::string>& audio_names,
                           const std::vector<std::string>& audio2_names) = 0;

  // ---- worker -> UI thread -------------------------------------------------
  // Queues `task` onto the toolkit's event loop. Safe from any thread. The task must own everything
  // it touches.
  virtual void post(std::function<void()> task) = 0;

  // ---- a timer on the UI thread --------------------------------------------
  // `seconds` from now; re-arms itself when `repeating`. Safe from any thread.
  virtual void schedule(double seconds, std::function<void()> task, bool repeating) = 0;

  // ---- what the toolkit's own buttons and choosers do ----------------------
  // Installed once by main.cpp before the window is shown. A null member is a control that toolkit
  // does not have (the Qt console has no JXS panes, for one) and must stay disabled, never fake a
  // result.
  struct Actions
  {
    std::function<void()> refresh_sources;
    std::function<void()> add_source;
    std::function<void()> remove_source;
    std::function<void()> preview;  // the Preview button
    std::function<void()> record;   // the Record button
    std::function<void()> stop;     // the Stop button
    std::function<void(int)> camera;  // 0 start, 1 stop, 2 restart, on the selected slot
    std::function<void(DeviceSlot, int)> device_selected;  // -1 = nothing chosen
    std::function<void()> add_audio_track;
    std::function<void()> drop_audio_track;
    std::function<void()> open_jxs_cameras;   // the camera manager (FLTK build)
    std::function<void()> open_jxs_controls;  // the selected camera's controls pane (FLTK build)
  };
  virtual void set_actions(Actions actions) = 0;

  // ---- lifecycle -----------------------------------------------------------
  // Creates the window if the toolkit needs one and shows it. Called once, on the UI thread.
  virtual void show(int argc, char** argv) = 0;
  // Runs the toolkit's event loop until quit(). Returns the toolkit's exit status.
  virtual int run() = 0;
  // Ends the event loop. Safe from the UI thread (a timer or a callback).
  virtual void quit() = 0;
};

// The process's one window. main.cpp installs it before any camera thread exists; both entry points
// point it at their own adapter.
extern RecorderUi* ui;

}  // namespace osr
