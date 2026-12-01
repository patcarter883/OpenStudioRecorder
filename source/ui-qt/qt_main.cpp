// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

// The Qt console's entry point - and nothing else.
//
// This binary IS the recorder: main.cpp (the pipelines, the camera threads, the take lifecycle, the
// control API) is linked into it, and osr::run_app() runs it in this process. The console supplies
// the window (qt_recorder_ui over the real shell) and the HTTP API's backend is the recorder's own,
// so the header's buttons start real takes and the status poll reports real cameras.
//
// The only unwired part is the JPEG XS camera manager and controls panes: they are the FLTK
// console's operator surface and the Qt Configure page offers its own framing of the same Config.
// Nothing here pretends otherwise.

#include <QApplication>
#include <QString>
#include <QWidget>

#include "main.h"           // osr::config: the session the Configure page edits
#include "recorder_core.h"  // osr::run_app / osr::control_backend
#include "ui-qt/qt_recorder_ui.h"
#include "ui-qt/qt_user_interface.h"

int main(int argc, char** argv)
{
  // One QApplication, made here so it sees the real argv; the shell joins the loop the OS already
  // has rather than owning a second one.
  QApplication app(argc, argv);
  QApplication::setApplicationName(QStringLiteral("OpenStudioRecorder"));
  QApplication::setApplicationDisplayName(QStringLiteral("OpenStudioRecorder"));

  // The recorder's own backend: the same object the control API serves, so the panes poll what is
  // really happening and the header's buttons call the real transitions.
  qt_user_interface shell(&osr::control_backend(), &osr::config);
  shell.window()->setWindowTitle(QStringLiteral("OpenStudioRecorder"));

  qt_recorder_ui window(shell);
  return osr::run_app(argc, argv, window);
}
