// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

#include "ui-qt/live_panes.h"

#include <QLabel>
#include <QVBoxLayout>
#include "control_backend.h"

live_panes::live_panes(osr::control::Backend* backend, QWidget* parent)
    : QWidget(parent), backend_(backend)
{
  setObjectName(QStringLiteral("livePanes"));

  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(18, 16, 18, 16);
  layout->setSpacing(8);

  auto* caption = new QLabel(QStringLiteral("LIVE"), this);
  caption->setObjectName(QStringLiteral("sectionTitle"));
  layout->addWidget(caption);

  auto* title = new QLabel(QStringLiteral("Camera tiles and the take card"), this);
  title->setObjectName(QStringLiteral("placeholderTitle"));
  layout->addWidget(title);

  // The shell polls Backend::status() for the header; a tile that needs a faster or per-camera rate
  // reads it from the same seam. Nothing here touches a widget off the UI thread.
  auto* body = new QLabel(
      QStringLiteral("This pane is a compiling placeholder. It is constructed by the shell with the "
                     "control backend; the header above already shows the session state and the "
                     "camera count from the same status call."),
      this);
  body->setObjectName(QStringLiteral("placeholderBody"));
  body->setWordWrap(true);
  layout->addWidget(body);
  layout->addStretch(1);

  Q_UNUSED(backend_);
}
