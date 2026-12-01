// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

// The shipped FLTK build's entry point. It does nothing but hand the recorder its window and run the
// one application: the recorder, its pipelines and its take lifecycle are main.cpp's, and the Qt
// console builds the very same main.cpp against its own window.

#include "fltk_recorder_ui.h"
#include "recorder_core.h"

int main(int argc, char** argv)
{
  fltk_recorder_ui window;
  return osr::run_app(argc, argv, window);
}
