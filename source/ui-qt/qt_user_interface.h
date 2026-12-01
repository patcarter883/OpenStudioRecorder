// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

#pragma once

#include <functional>
#include <memory>
#include <string>

#include "control_backend.h"

// The recorder's one log entry point (main.cpp, in both binaries): it writes the process log file and
// hands the line to this window. Declared here so the Qt front end logs the way the recorder does.
void logAppend(std::string message);

class QApplication;
class QLabel;
class QLineEdit;
class QMainWindow;
class QPlainTextEdit;
class QPushButton;
class QStackedWidget;
class QTabBar;
class QTimer;
class QToolButton;
class QString;
class QWidget;

namespace osr
{
struct Config;
class RecorderUi;
}

namespace osr::control
{
class Backend;
}

// The Qt console: the shell only. The panes themselves are the two extension points
// (configure_panes, live_panes) and are constructed here, never edited here.
//
// Threading: every widget write happens on the UI thread. Backend::status() is polled by a QTimer on
// that thread, and the buttons call the Backend's actions from it too. Anything arriving from a
// worker thread goes through post() or logAppend(), both of which queue with
// QMetaObject::invokeMethod rather than touching a widget.
class qt_user_interface
{
 public:
  // `backend` is the Stage 1 seam (control_backend.h) and `config` is the recorder's own session
  // state. Neither is owned; main owns both. `config` may be null while the Qt app is being stood
  // up without the recorder core.
  qt_user_interface(osr::control::Backend* backend, osr::Config* config);
  ~qt_user_interface();

  qt_user_interface(const qt_user_interface&) = delete;
  qt_user_interface& operator=(const qt_user_interface&) = delete;

  // Shows the window. Safe to call with no display under QT_QPA_PLATFORM=offscreen.
  void show();
  // Runs the Qt loop. Returns non-zero only when the QApplication exists but exec() failed.
  int run();

  // The shell's top-level widget: the smoke test and any later pane test find controls from here.
  QWidget* window() const;

  // Pulls Backend::status() once and applies it, outside the poll timer. The smoke test drives this
  // so it never has to wait on the clock.
  void refresh_now();

  // Queues `task` onto the UI thread. Safe from any thread.
  void post(std::function<void()> task);

  // One line into the log strip, categorised and filtered. Safe from any thread: it queues.
  void append_log(const std::string& message);

  // ---- the recorder's own surface (qt_recorder_ui) ------------------------------------------
  // The transport buttons as the recorder states them: labels are the recorder's, enablement is the
  // recorder's. Once this is called the 400 ms status poll keeps the chips and the panes in step but
  // stops re-deriving the buttons: the recorder knows about a transition in flight and the poll does
  // not.
  void apply_transport(const std::string& record_label, bool record_enabled,
                       const std::string& preview_label, bool preview_enabled);
  // The selected camera's state line, under the subtitle.
  void set_camera_state(const std::string& text);
  // Rebuilds the Configure page from osr::Config (the recorder's one copy).
  void refresh_configure();
  int selected_source() const;
  void select_source(int slot);

 private:
  struct log_store;  // defined in the .cpp: the strip's lines, categories and filter

  void build_shell();
  QWidget* build_header();
  QWidget* build_rail();
  QWidget* build_log_strip();
  void apply_theme();
  void apply_status(const osr::control::RecorderStatus& status);
  void apply_chip(const QString& text, const char* state);
  // Runs one Backend action from a button handler and logs a refusal instead of hiding it.
  void run_action(const char* what, const std::function<bool(std::string&)>& action);
  // UI thread only: append one line to its category and to the filtered view.
  void log_line(const QString& line);
  void apply_log_filter();
  void install_log_target();

  osr::control::Backend* backend_ = nullptr;
  osr::Config* config_ = nullptr;

  std::unique_ptr<QApplication> app_;
  std::unique_ptr<QMainWindow> window_;
  QLabel* state_chip_ = nullptr;
  QLabel* subtitle_ = nullptr;
  QLabel* camera_state_ = nullptr;
  bool transport_owned_ = false;   // the recorder drives the buttons; the poll leaves them alone
  QPushButton* start_preview_ = nullptr;
  QPushButton* start_take_ = nullptr;
  QPushButton* stop_take_ = nullptr;
  QToolButton* rail_live_ = nullptr;
  QToolButton* rail_configure_ = nullptr;
  QStackedWidget* pages_ = nullptr;
  QTabBar* log_tabs_ = nullptr;
  QStackedWidget* log_pages_ = nullptr;
  QLineEdit* log_filter_ = nullptr;
  QPlainTextEdit* log_views_[3] = {nullptr, nullptr, nullptr};
  std::unique_ptr<log_store> logs_;
  QTimer* poll_ = nullptr;
  class configure_panes* configure_ = nullptr;
};
