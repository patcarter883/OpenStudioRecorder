// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

#pragma once

#include <functional>
#include <string>

class QString;

// The recorder's log sink, toolkit-neutral. main.cpp's logAppend() writes the process log file and
// then hands the line to FLTK (Fl::awake); the Qt build hands it here instead, and the shell routes
// it onto the UI thread and into the log strip.
namespace osr::ui
{

// `target` must be safe to call from any thread (the shell's is: it queues). Empty clears it.
using log_target = std::function<void(const QString&)>;
void set_log_target(log_target target);

// Any thread. Drops the line when no UI has installed a target yet.
void log_append(const std::string& message);

}  // namespace osr::ui
