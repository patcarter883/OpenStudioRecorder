// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

#pragma once

class Fl_Button;

// The FLTK build's JPEG XS panes. The .fl's two buttons are defined here (the generated
// UserInterface.h declares them); nothing else in the build calls into this file.
void btn_jxs_cameras_cb(Fl_Button*, void*);
void btn_jxs_controls_cb(Fl_Button*, void*);
