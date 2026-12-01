// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

#pragma once

#include <QWidget>

namespace osr
{
struct Config;
}

namespace osr::control
{
class Backend;
}

// EXTENSION POINT. The Configure page's contents: Session, Sources, Cameras and Preview. The shell
// owns the page's frame and the Live/Configure switch; everything inside is this file's business.
// Constructed with the Stage 1 seam and the recorder's session state, both owned by main.
// Placeholder for now - replace the body, keep the constructor.
class configure_panes : public QWidget
{
 public:
  configure_panes(osr::control::Backend* backend, osr::Config* config, QWidget* parent = nullptr);

 private:
  osr::control::Backend* backend_ = nullptr;
  osr::Config* config_ = nullptr;
};
