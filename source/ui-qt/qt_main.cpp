// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

// The Qt console's entry point.
//
// HONEST LIMIT: the recorder core (cameras, pipelines, the session) still lives inside main.cpp and
// is welded to FLTK, so this binary cannot drive it yet. Rather than fake a session, it carries a
// backend that says exactly that: an idle, camera-less status and a refusal with a reason for every
// action. The layout, theme, polling, log strip and both pane extension points are the real ones.

#include <QApplication>
#include <QString>
#include <QWidget>
#include <string>

#include "control_backend.h"
#include "ui-qt/qt_user_interface.h"

namespace
{
class unwired_backend final : public osr::control::Backend
{
 public:
  osr::control::RecorderStatus status() override
  {
    osr::control::RecorderStatus out;
    out.session = "idle";
    return out;
  }

  bool camera_start(std::size_t, std::string& reason) override
  {
    reason = kReason;
    return false;
  }
  bool camera_stop(std::size_t, std::string& reason) override
  {
    reason = kReason;
    return false;
  }
  bool camera_restart(std::size_t, std::string& reason) override
  {
    reason = kReason;
    return false;
  }
  bool session_start(bool, std::string& reason) override
  {
    reason = kReason;
    return false;
  }
  bool session_stop(std::string& reason) override
  {
    reason = kReason;
    return false;
  }
  bool config_reload(std::string& reason) override
  {
    reason = kReason;
    return false;
  }

 private:
  static constexpr const char* kReason =
      "the recorder core is not behind the Backend seam yet (main.cpp still owns it)";
};
}  // namespace

int main(int argc, char** argv)
{
  QApplication app(argc, argv);
  QApplication::setApplicationName(QStringLiteral("OpenStudioRecorder"));
  QApplication::setApplicationDisplayName(QStringLiteral("OpenStudioRecorder"));

  unwired_backend backend;
  qt_user_interface ui(&backend, nullptr);
  ui.window()->setWindowTitle(
      QStringLiteral("OpenStudioRecorder — UI shell (recorder core not wired)"));
  ui.show();
  logAppend("qt-ui: shell up; the recorder core is not wired into this build");
  return app.exec();
}
