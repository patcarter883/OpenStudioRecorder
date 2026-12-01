// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

#pragma once

#include <cstddef>
#include <functional>
#include <string>
#include <vector>

#include "main.h"  // osr::JxsCamera, osr::JxsTransport, osr::Config (no toolkit headers)
#include "recorder_ui.h"

namespace osr::control
{
class Backend;
}

// The recorder's one log entry point: writes the process log file and hands the line to the window.
// Defined in main.cpp for both front ends.
void logAppend(std::string message);

namespace osr
{

// The one application entry point. main() lives in each front end's own translation unit; both call
// this with their RecorderUi, so the recorder is one process in both builds.
int run_app(int argc, char** argv, RecorderUi& ui);

// The recorder's own control backend (the Stage 1 HTTP API's other side). Exposed so a front end can
// hand it to its panes before run_app() starts the server; run_app() must be given the same object,
// and it is.
control::Backend& control_backend();

// ---- the JPEG XS camera core, for the FLTK panes -------------------------------
//
// The dialogs that gather these values are FLTK (the shipped build's operator console) and live in
// fltk_jxs_panes.cpp. What a camera *is* - deriving its port, asking it whether it carries audio,
// pushing it into Config, steering its stream here - is the recorder's and stays in main.cpp.

// One camera a discovery scan found, as the pane saw it. Passed through so a multicast group index
// can be auto-assigned from what the LAN already reports, exactly as before.
struct JxsDiscovered
{
  std::string instance;
  std::string address;
  std::string api_port;
};

struct JxsCameraSpec
{
  std::string host;
  std::string api_port;
  std::string name;
  JxsTransport transport = JxsTransport::Unicast;
  std::string group_base;
  std::string group_index;  // raw field text; blank = auto-assign
  std::vector<JxsDiscovered> discovered;
};

// Adds the camera exactly as the old dialog's callback did: derives the port, probes the stream's
// audio, labels it, saves the session, then steers the camera's stream at this host.
void add_jxs_camera(const JxsCameraSpec& spec);

// The A-record address the camera manager found, if this host came from a scan. Unused by the sway
// of the pane, kept for the "pick a found camera" path.
bool slot_is_jxs(std::size_t slot);
std::string slot_label(std::size_t slot);
std::size_t slot_count();

// The control-API base URL of a slot ("http://host:port"), empty when it is a device camera or its
// API port was never learned.
std::string jxs_controls_url(std::size_t slot);

// The default master for a match walk (the Raspberry Pi reference when it is in the session).
int default_match_master(std::size_t slave_slot);

// What moved between the camera set's start and finish.
struct MatchOutcome
{
  bool ok = false;
  bool absolute = false;
  std::size_t slave = 0;
  std::size_t master = 0;
  double residual = -1.0;
  double best_score = -1.0;
  double gamma = 0.0;
  double contrast = 0.0;
  int tested = 0;
  std::string message;
};

// Runs the image-match walk on its own thread; `done` is invoked through ui.post() on the UI
// thread, whatever thread the walk ran on. Returns false when the walk cannot start (no API on the
// slave, no second camera, nothing running) with `why` set.
bool start_match_walk(std::size_t slave, std::size_t master, bool absolute,
                      std::function<void(const MatchOutcome&)> done, std::string& why);

}  // namespace osr
