// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

#include "ui-qt/qt_recorder_ui.h"

#include <QCoreApplication>
#include <QMetaObject>
#include <QString>
#include <QTimer>
#include <QWidget>
#include <utility>

#include "ui-qt/qt_user_interface.h"

qt_recorder_ui::qt_recorder_ui(qt_user_interface& shell)
    : shell_(shell)
{
}

void qt_recorder_ui::set_transport_state(const std::string& record_label, bool record_enabled,
                                         const std::string& preview_label, bool preview_enabled)
{
  shell_.apply_transport(record_label, record_enabled, preview_label, preview_enabled);
}

void qt_recorder_ui::set_filename(const std::string& /*text*/)
{
  // The console has no "label for the next source" field: a source's label is edited in the
  // Configure page's roster, where it belongs. Nothing to write.
}

std::string qt_recorder_ui::filename() const
{
  // And so there is no typed label to read back. Adding a source from the console is the Configure
  // page's job (it edits osr::Config directly); the Record button never needs this.
  return {};
}

void qt_recorder_ui::set_sources(const std::vector<std::string>& lines)
{
  sources_ = lines;
  // The Configure page renders the roster from osr::Config - the recorder's one copy - rather than
  // from a list of strings it would have to keep in step. Rebuilding it is the same statement.
  shell_.refresh_configure();
}

std::vector<std::string> qt_recorder_ui::sources() const
{
  return sources_;
}

int qt_recorder_ui::selected_source() const
{
  return shell_.selected_source();
}

void qt_recorder_ui::select_source(int index)
{
  selected_ = index;
  shell_.select_source(index);
}

void qt_recorder_ui::append_log(const std::string& line)
{
  {
    std::lock_guard<std::mutex> lock(log_mutex_);
    log_text_ += line;
    log_text_ += '\n';
  }
  // The shell queues onto the UI thread whatever thread this is.
  shell_.append_log(line);
}

std::string qt_recorder_ui::log_buffer() const
{
  std::lock_guard<std::mutex> lock(log_mutex_);
  return log_text_;
}

void qt_recorder_ui::set_camera_state(const std::string& text)
{
  camera_state_ = text;
  shell_.set_camera_state(text);
}

void qt_recorder_ui::set_devices(const std::vector<std::string>& video_names,
                                 const std::vector<std::string>& audio_names,
                                 const std::vector<std::string>& audio2_names)
{
  // No chooser: the Configure page's Sources card is where a source is chosen, and it edits
  // osr::Config's device lists directly. Kept so a later pane can show them without the recorder
  // growing a second copy.
  video_names_ = video_names;
  audio_names_ = audio_names;
  audio2_names_ = audio2_names;
}

void qt_recorder_ui::post(std::function<void()> task)
{
  shell_.post(std::move(task));
}

void qt_recorder_ui::schedule(double seconds, std::function<void()> task, bool repeating)
{
  auto fire = std::make_shared<std::function<void()>>();
  *fire = [this, task = std::move(task), seconds, repeating, fire]() mutable
  {
    if (task)
      task();
    if (repeating)
      schedule(seconds, task, true);
  };
  // A QTimer needs a live event loop and a QObject to die with; the shell's window is both.
  if (QWidget* window = shell_.window(); window != nullptr)
  {
    QTimer::singleShot(static_cast<int>(seconds * 1000.0), window, [fire] { (*fire)(); });
  }
}

void qt_recorder_ui::set_actions(Actions actions)
{
  actions_ = std::move(actions);
}

void qt_recorder_ui::show(int /*argc*/, char** /*argv*/)
{
  // The QApplication is the shell's (it made one if the host had not); Qt has already parsed argv.
  shell_.show();
}

int qt_recorder_ui::run()
{
  return shell_.run();
}

void qt_recorder_ui::quit()
{
  QCoreApplication::quit();
}
