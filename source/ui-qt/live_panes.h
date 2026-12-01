// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

#pragma once

#include <QWidget>

namespace osr::control
{
class Backend;
}

// EXTENSION POINT. The Live page's contents: the camera tiles and the take card. The shell owns the
// page's frame, the header actions and the log strip; everything inside is this file's business.
// Constructed with the Stage 1 seam, owned by main. Placeholder for now - replace the body, keep the
// constructor.
class live_panes : public QWidget
{
 public:
  explicit live_panes(osr::control::Backend* backend, QWidget* parent = nullptr);

 private:
  osr::control::Backend* backend_ = nullptr;
};
