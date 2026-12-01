// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

#pragma once

#include <functional>
#include <mutex>
#include <string>
#include <vector>

#include "recorder_ui.h"

class qt_user_interface;

// The Qt console as the recorder's window. main.cpp drives this exactly as it drives the FLTK one:
// same application, same pipelines, same take lifecycle, in the same process.
//
// Every member except post()/schedule() runs on the UI thread, and post() queues with
// QMetaObject::invokeMethod - a widget is never written from a worker.
class qt_recorder_ui final : public osr::RecorderUi
{
 public:
  explicit qt_recorder_ui(qt_user_interface& shell);

  void set_transport_state(const std::string& record_label, bool record_enabled,
                           const std::string& preview_label, bool preview_enabled) override;
  void set_filename(const std::string& text) override;
  std::string filename() const override;

  void set_sources(const std::vector<std::string>& lines) override;
  std::vector<std::string> sources() const override;
  int selected_source() const override;
  void select_source(int index) override;

  void append_log(const std::string& line) override;
  std::string log_buffer() const override;

  void set_camera_state(const std::string& text) override;

  void set_devices(const std::vector<std::string>& video_names,
                   const std::vector<std::string>& audio_names,
                   const std::vector<std::string>& audio2_names) override;

  void post(std::function<void()> task) override;
  void schedule(double seconds, std::function<void()> task, bool repeating) override;

  void set_actions(Actions actions) override;

  void show(int argc, char** argv) override;
  int run() override;
  void quit() override;

 private:
  qt_user_interface& shell_;
  Actions actions_;

  mutable std::mutex log_mutex_;
  std::string log_text_;

  std::vector<std::string> sources_;
  int selected_ = -1;
  std::vector<std::string> video_names_;
  std::vector<std::string> audio_names_;
  std::vector<std::string> audio2_names_;
  std::string camera_state_;
};
