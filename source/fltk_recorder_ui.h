// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

#pragma once

#include "recorder_ui.h"

class UserInterface;

// The shipped FLTK window, behind the toolkit-neutral seam. main.cpp drives this and never names an
// FLTK type; the .fl's own callbacks forward here.
class fltk_recorder_ui final : public osr::RecorderUi
{
 public:
  fltk_recorder_ui();
  ~fltk_recorder_ui() override;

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

  // The .fl's callbacks are free functions; this is how they find the window they act on.
  static fltk_recorder_ui* instance();

  // The installed actions, for the .fl callbacks (fltk_jxs_panes.cpp's too).
  const Actions& actions() const;

 private:
  struct State;

  UserInterface* shell_ = nullptr;
  State* state_ = nullptr;
};
