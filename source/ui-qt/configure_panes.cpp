// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

#include "ui-qt/configure_panes.h"

#include <QLabel>
#include <QVBoxLayout>
#include "control_backend.h"

configure_panes::configure_panes(osr::control::Backend* backend, osr::Config* config, QWidget* parent)
    : QWidget(parent), backend_(backend), config_(config)
{
  setObjectName(QStringLiteral("configurePanes"));

  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(18, 16, 18, 16);
  layout->setSpacing(8);

  auto* caption = new QLabel(QStringLiteral("CONFIGURE"), this);
  caption->setObjectName(QStringLiteral("sectionTitle"));
  layout->addWidget(caption);

  auto* title = new QLabel(QStringLiteral("Session, sources, cameras and preview"), this);
  title->setObjectName(QStringLiteral("placeholderTitle"));
  layout->addWidget(title);

  // Honest about its state: the shell is real, the contents are the next agent's work.
  auto* body = new QLabel(
      QStringLiteral("This pane is a compiling placeholder. It is constructed by the shell with the "
                     "control backend and the session configuration, and the shell already "
                     "disables the whole page while a take is recording."),
      this);
  body->setObjectName(QStringLiteral("placeholderBody"));
  body->setWordWrap(true);
  layout->addWidget(body);
  layout->addStretch(1);

  // No status calls yet: a placeholder must not make the backend do work on a timer it does not
  // need. The seam is held so the body can start using it without touching this file's frame.
  Q_UNUSED(backend_);
  Q_UNUSED(config_);
}
