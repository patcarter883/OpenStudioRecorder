// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

// The Live dashboard: one tile per camera, a take card, an alert strip and the recent-takes list
// read from the per-clip sidecars. Passive by design - see live_panes.h.

#include "ui-qt/live_panes.h"

#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLayout>
#include <QPushButton>
#include <QScrollArea>
#include <QStringList>
#include <QStyle>
#include <QVBoxLayout>
#include <QVariant>
#include <algorithm>
#include <string>
#include <utility>

#include "control_backend.h"

namespace
{
// The page's own styles. Deliberately NOT appended to theme.qss: another agent owns that file,
// and this sheet only has to describe this page. Values match the 005 sketch's palette.
const char* const kLiveStyle = R"QSS(
/* live_panes: the Live dashboard. Scoped to this page; theme.qss is shared. */
QWidget#livePanes {
    background: #0e1114;
}
QWidget#livePanes QLabel,
QWidget#livePanes QWidget#liveAlerts,
QWidget#livePanes QWidget#liveTiles,
QWidget#livePanes QWidget#liveSide,
QWidget#livePanes QWidget#liveDash {
    background: transparent;
}
QWidget#livePanes QScrollArea#liveScroll,
QWidget#livePanes QWidget#liveContent {
    background: #0e1114;
    border: 0;
}
QFrame#liveCard {
    background: #12161a;
    border: 1px solid #242a31;
    border-radius: 9px;
}
QFrame#liveTile {
    background: #12161a;
    border: 1px solid #242a31;
    border-radius: 9px;
}
QFrame#liveTile[tileState="failed"] {
    background: #191112;
    border: 1px solid #5b2323;
}
QLabel#cardTitle {
    color: #78838d;
    font-size: 10.5px;
    font-weight: 600;
    letter-spacing: 0.9px;
}
QLabel#liveSummary {
    color: #dbe2e8;
    font-family: "monospace";
    font-size: 12.5px;
}
QLabel#tileName {
    font-size: 12.5px;
    font-weight: 600;
}
QLabel#tileKind {
    color: #6f7a84;
    font-size: 10.5px;
    letter-spacing: 0.5px;
}
QLabel#tileState {
    color: #3ddc84;
    font-size: 10.5px;
    letter-spacing: 0.5px;
}
QLabel#tileState[tileState="failed"] {
    color: #ff5d5d;
}
QLabel#tileState[tileState="starting"],
QLabel#tileState[tileState="stopping"] {
    color: #ffb020;
}
QLabel#tileState[tileState="idle"] {
    color: #78838d;
}
QLabel#tileMetric {
    color: #dbe2e8;
    font-family: "monospace";
    font-size: 15px;
}
QLabel#tileMetricName {
    color: #78838d;
    font-size: 9.5px;
    letter-spacing: 0.5px;
}
QLabel#tileFile {
    color: #8b959e;
    font-family: "monospace";
    font-size: 11px;
}
QLabel#tileError {
    color: #ff9b9b;
    font-size: 11.5px;
}
QLabel#kvKey {
    color: #8b959e;
    font-size: 12px;
}
QLabel#kvValue {
    color: #dbe2e8;
    font-family: "monospace";
    font-size: 12px;
}
QLabel#gapNote {
    color: #6f7a84;
    font-size: 11px;
}
QLabel#alertTag {
    border-radius: 4px;
    font-size: 10px;
    letter-spacing: 0.5px;
    padding: 1px 6px;
}
QLabel#alertTag[tag="bad"] {
    background: #3a1414;
    color: #ff9b9b;
}
QLabel#alertTag[tag="warn"] {
    background: #2b2415;
    color: #e8c37a;
}
QLabel#alertTag[tag="info"] {
    background: #12252b;
    color: #9fe8ff;
}
QLabel#alertText {
    color: #c8d1d9;
    font-size: 12px;
}
QLabel#alertText[tag="bad"] {
    color: #ffc9c9;
}
QLabel#alertEmpty {
    color: #6f7a84;
    font-size: 12px;
}
QWidget#livePanes QPushButton {
    padding: 3px 10px;
    font-size: 11.5px;
}
)QSS";

QString qs(const std::string& text)
{
  return QString::fromStdString(text);
}

QString lower(QString text)
{
  return text.toLower();
}

bool camera_failed(const osr::control::CameraSnapshot& camera)
{
  if (lower(qs(camera.state)) == QStringLiteral("failed"))
  {
    return true;
  }
  const QString error = lower(qs(camera.error));
  return error.contains(QStringLiteral("gave up")) || error.contains(QStringLiteral("gave-up"))
         || error.contains(QStringLiteral("gaveup"));
}

// The style key the tile carries. `failed` wins over whatever the state string says, because a
// camera that has given up must never render green.
QString state_key(const osr::control::CameraSnapshot& camera)
{
  if (camera_failed(camera))
  {
    return QStringLiteral("failed");
  }
  const QString state = lower(qs(camera.state));
  if (state == QStringLiteral("running") || state == QStringLiteral("starting")
      || state == QStringLiteral("stopping"))
  {
    return state;
  }
  return QStringLiteral("idle");
}

QString state_text(const osr::control::CameraSnapshot& camera)
{
  if (camera_failed(camera))
  {
    return lower(qs(camera.error)).contains(QStringLiteral("gave up"))
               ? QStringLiteral("gave up")
               : QStringLiteral("failed");
  }
  const QString state = lower(qs(camera.state));
  if (state.isEmpty())
  {
    return QStringLiteral("unknown");
  }
  if (state == QStringLiteral("running"))
  {
    return QStringLiteral("recording");
  }
  return state;
}

void repolish(QWidget* widget)
{
  widget->style()->unpolish(widget);
  widget->style()->polish(widget);
}

void set_state_property(QWidget* widget, const QString& state)
{
  if (widget->property("tileState").toString() != state)
  {
    widget->setProperty("tileState", state);
    repolish(widget);
  }
}

void clear_layout(QLayout* layout)
{
  while (QLayoutItem* item = layout->takeAt(0))
  {
    if (QWidget* widget = item->widget())
    {
      widget->hide();
      widget->deleteLater();
    }
    delete item;
  }
}

// Minimal JSON field reader for the sidecars: no dependency, no schema, tolerant of anything.
// Returns an empty string when the key is absent or the document is malformed at that point.
QString json_field(const QString& document, const QString& key)
{
  const QString needle = QStringLiteral("\"%1\"").arg(key);
  qsizetype at = document.indexOf(needle);
  if (at < 0)
  {
    return QString();
  }
  at = document.indexOf(QLatin1Char(':'), at + needle.size());
  if (at < 0)
  {
    return QString();
  }
  ++at;
  while (at < document.size() && document.at(at).isSpace())
  {
    ++at;
  }
  if (at >= document.size())
  {
    return QString();
  }
  if (document.at(at) == QLatin1Char('"'))
  {
    ++at;
    QString value;
    while (at < document.size())
    {
      const QChar ch = document.at(at);
      if (ch == QLatin1Char('\\') && at + 1 < document.size())
      {
        value.append(document.at(at + 1));
        at += 2;
        continue;
      }
      if (ch == QLatin1Char('"'))
      {
        break;
      }
      value.append(ch);
      ++at;
    }
    return value;
  }
  QString value;
  while (at < document.size())
  {
    const QChar ch = document.at(at);
    if (ch == QLatin1Char(',') || ch == QLatin1Char('}') || ch == QLatin1Char('\n')
        || ch == QLatin1Char('\r'))
    {
      break;
    }
    value.append(ch);
    ++at;
  }
  return value.trimmed();
}

QString read_head(const QString& path)
{
  QFile file(path);
  if (!file.open(QIODevice::ReadOnly))
  {
    return QString();
  }
  return QString::fromUtf8(file.read(8192));
}

QString basename(const QString& path)
{
  return QFileInfo(path).fileName();
}
}  // namespace

struct live_panes::camera_tile
{
  QFrame* box = nullptr;
  QLabel* name = nullptr;
  QLabel* kind = nullptr;
  QLabel* state = nullptr;
  QLabel* fps = nullptr;
  QLabel* drops = nullptr;
  QLabel* frames = nullptr;
  QLabel* file = nullptr;
  QLabel* error = nullptr;
  QPushButton* stop = nullptr;
  QPushButton* restart = nullptr;
  QPushButton* controls = nullptr;
  QPushButton* why = nullptr;
  std::size_t camera_index = 0;
};

live_panes::live_panes(osr::control::Backend* backend, QWidget* parent)
    : QWidget(parent), backend_(backend)
{
  setObjectName(QStringLiteral("livePanes"));
  setStyleSheet(QString::fromUtf8(kLiveStyle));
  build();
}

live_panes::~live_panes() = default;

void live_panes::build()
{
  auto* outer = new QVBoxLayout(this);
  outer->setContentsMargins(16, 12, 16, 12);
  outer->setSpacing(10);

  auto* head = new QHBoxLayout();
  head->setSpacing(10);
  auto* caption = new QLabel(QStringLiteral("LIVE"), this);
  caption->setObjectName(QStringLiteral("sectionTitle"));
  head->addWidget(caption);
  head->addStretch(1);
  summary_ = new QLabel(QStringLiteral("No cameras configured."), this);
  summary_->setObjectName(QStringLiteral("liveSummary"));
  summary_->setTextInteractionFlags(Qt::TextSelectableByMouse);
  head->addWidget(summary_);
  outer->addLayout(head);

  auto* scroll = new QScrollArea(this);
  scroll->setObjectName(QStringLiteral("liveScroll"));
  scroll->setFrameShape(QFrame::NoFrame);
  scroll->setWidgetResizable(true);
  scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);

  auto* content = new QWidget();
  content->setObjectName(QStringLiteral("liveContent"));
  auto* dash = new QVBoxLayout(content);
  dash->setContentsMargins(0, 0, 0, 0);
  dash->setSpacing(10);
  scroll->setWidget(content);

  // -- alerts: full width and above the tiles, so a given-up camera is visible without scrolling.
  auto* alerts_card = new QFrame(content);
  alerts_card->setObjectName(QStringLiteral("liveCard"));
  alerts_card->setFrameShape(QFrame::NoFrame);
  auto* alerts_box = new QVBoxLayout(alerts_card);
  alerts_box->setContentsMargins(12, 9, 12, 9);
  alerts_box->setSpacing(6);
  auto* alerts_title = new QLabel(QStringLiteral("ALERTS"), alerts_card);
  alerts_title->setObjectName(QStringLiteral("cardTitle"));
  alerts_box->addWidget(alerts_title);
  alerts_host_ = new QWidget(alerts_card);
  alerts_host_->setObjectName(QStringLiteral("liveAlerts"));
  alerts_layout_ = new QVBoxLayout(alerts_host_);
  alerts_layout_->setContentsMargins(0, 0, 0, 0);
  alerts_layout_->setSpacing(4);
  alerts_box->addWidget(alerts_host_);
  dash->addWidget(alerts_card);

  auto* body = new QHBoxLayout();
  body->setSpacing(10);
  auto* tiles_host = new QWidget(content);
  tiles_host->setObjectName(QStringLiteral("liveTiles"));
  grid_ = new QGridLayout(tiles_host);
  grid_->setContentsMargins(0, 0, 0, 0);
  grid_->setSpacing(10);
  grid_->setColumnStretch(0, 1);
  grid_->setColumnStretch(1, 1);
  body->addWidget(tiles_host, 3);

  auto* side = new QWidget(content);
  side->setObjectName(QStringLiteral("liveSide"));
  side->setMinimumWidth(300);
  side->setMaximumWidth(380);
  auto* side_box = new QVBoxLayout(side);
  side_box->setContentsMargins(0, 0, 0, 0);
  side_box->setSpacing(10);

  // -- take card
  auto* take_card = new QFrame(side);
  take_card->setObjectName(QStringLiteral("liveCard"));
  take_card->setFrameShape(QFrame::NoFrame);
  auto* take_box = new QVBoxLayout(take_card);
  take_box->setContentsMargins(12, 9, 12, 9);
  take_box->setSpacing(4);
  auto* take_title = new QLabel(QStringLiteral("TAKE"), take_card);
  take_title->setObjectName(QStringLiteral("cardTitle"));
  take_box->addWidget(take_title);

  auto add_row = [take_box, take_card](const QString& key, QLabel*& value) {
    auto* row = new QWidget(take_card);
    auto* row_box = new QHBoxLayout(row);
    row_box->setContentsMargins(0, 2, 0, 2);
    row_box->setSpacing(8);
    auto* key_label = new QLabel(key, row);
    key_label->setObjectName(QStringLiteral("kvKey"));
    key_label->setMinimumWidth(64);
    row_box->addWidget(key_label);
    row_box->addStretch(1);
    value = new QLabel(QStringLiteral("—"), row);
    value->setObjectName(QStringLiteral("kvValue"));
    value->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    value->setWordWrap(false);
    row_box->addWidget(value);
    take_box->addWidget(row);
  };
  add_row(QStringLiteral("Root"), take_root_);
  add_row(QStringLiteral("Session"), take_session_);
  add_row(QStringLiteral("Elapsed"), take_elapsed_);
  add_row(QStringLiteral("Format"), take_format_);
  take_root_->setObjectName(QStringLiteral("takeRoot"));
  take_root_->setWordWrap(true);
  take_root_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
  take_session_->setObjectName(QStringLiteral("takeSession"));
  take_elapsed_->setObjectName(QStringLiteral("takeElapsed"));
  take_format_->setObjectName(QStringLiteral("takeFormat"));
  take_root_->setTextInteractionFlags(Qt::TextSelectableByMouse);

  auto* gap = new QLabel(
      QStringLiteral("Elapsed and format are not on the control seam yet: RecorderStatus carries "
                     "the session and the take root only."),
      take_card);
  gap->setObjectName(QStringLiteral("gapNote"));
  gap->setWordWrap(true);
  take_box->addWidget(gap);
  side_box->addWidget(take_card);

  // -- recent takes
  auto* recent_card = new QFrame(side);
  recent_card->setObjectName(QStringLiteral("liveCard"));
  recent_card->setFrameShape(QFrame::NoFrame);
  auto* recent_box = new QVBoxLayout(recent_card);
  recent_box->setContentsMargins(12, 9, 12, 9);
  recent_box->setSpacing(4);
  auto* recent_title = new QLabel(QStringLiteral("RECENT TAKES"), recent_card);
  recent_title->setObjectName(QStringLiteral("cardTitle"));
  recent_box->addWidget(recent_title);
  auto* recent_host = new QWidget(recent_card);
  recent_host->setObjectName(QStringLiteral("recentTakes"));
  recent_layout_ = new QVBoxLayout(recent_host);
  recent_layout_->setContentsMargins(0, 0, 0, 0);
  recent_layout_->setSpacing(5);
  recent_box->addWidget(recent_host);
  side_box->addWidget(recent_card);
  side_box->addStretch(1);

  body->addWidget(side, 2);
  dash->addLayout(body);
  dash->addStretch(1);
  outer->addWidget(scroll, 1);
}

void live_panes::ensure_tiles(std::size_t count)
{
  if (tiles_.size() == count)
  {
    return;
  }

  tiles_.clear();
  while (QLayoutItem* item = grid_->takeAt(0))
  {
    delete item;
  }
  prev_states_.clear();
  prev_drops_.clear();
  prev_files_.clear();
  events_.clear();

  for (std::size_t i = 0; i < count; ++i)
  {
    auto tile = std::make_unique<camera_tile>();
    auto* box = new QFrame();
    box->setObjectName(QStringLiteral("liveTile"));
    box->setFrameShape(QFrame::NoFrame);
    tile->box = box;

    auto* box_layout = new QVBoxLayout(box);
    box_layout->setContentsMargins(10, 8, 10, 9);
    box_layout->setSpacing(6);

    auto* head_row = new QHBoxLayout();
    head_row->setSpacing(7);
    tile->name = new QLabel(QStringLiteral("—"), box);
    tile->name->setObjectName(QStringLiteral("tileName"));
    head_row->addWidget(tile->name);
    tile->kind = new QLabel(QStringLiteral("—"), box);
    tile->kind->setObjectName(QStringLiteral("tileKind"));
    head_row->addWidget(tile->kind);
    head_row->addStretch(1);
    tile->state = new QLabel(QStringLiteral("idle"), box);
    tile->state->setObjectName(QStringLiteral("tileState"));
    head_row->addWidget(tile->state);
    box_layout->addLayout(head_row);

    auto* metrics = new QHBoxLayout();
    metrics->setSpacing(16);
    auto add_metric = [box, metrics](QLabel*& value, const QString& name) {
      auto* block = new QWidget(box);
      auto* block_box = new QVBoxLayout(block);
      block_box->setContentsMargins(0, 0, 0, 0);
      block_box->setSpacing(0);
      value = new QLabel(QStringLiteral("—"), block);
      value->setObjectName(QStringLiteral("tileMetric"));
      block_box->addWidget(value);
      auto* name_label = new QLabel(name, block);
      name_label->setObjectName(QStringLiteral("tileMetricName"));
      block_box->addWidget(name_label);
      metrics->addWidget(block);
    };
    add_metric(tile->fps, QStringLiteral("FPS"));
    add_metric(tile->drops, QStringLiteral("DROPS"));
    add_metric(tile->frames, QStringLiteral("FRAMES"));
    metrics->addStretch(1);
    box_layout->addLayout(metrics);

    tile->file = new QLabel(QStringLiteral("no file yet"), box);
    tile->file->setObjectName(QStringLiteral("tileFile"));
    tile->file->setTextInteractionFlags(Qt::TextSelectableByMouse);
    box_layout->addWidget(tile->file);

    tile->error = new QLabel(QString(), box);
    tile->error->setObjectName(QStringLiteral("tileError"));
    tile->error->setWordWrap(true);
    tile->error->setVisible(false);
    box_layout->addWidget(tile->error);

    auto* foot = new QHBoxLayout();
    foot->setSpacing(6);
    tile->stop = new QPushButton(QStringLiteral("Stop"), box);
    tile->stop->setObjectName(QStringLiteral("tileStop"));
    tile->restart = new QPushButton(QStringLiteral("Restart"), box);
    tile->restart->setObjectName(QStringLiteral("tileRestart"));
    tile->controls = new QPushButton(QStringLiteral("Controls…"), box);
    tile->controls->setObjectName(QStringLiteral("tileControls"));
    tile->controls->setEnabled(false);
    tile->controls->setToolTip(
        QStringLiteral("Camera controls are not on the control seam yet (the device form behind "
                       "/api/controls has no Backend verb)."));
    tile->why = new QPushButton(QStringLiteral("Why?"), box);
    tile->why->setObjectName(QStringLiteral("tileWhy"));
    tile->why->setCheckable(true);
    tile->why->setToolTip(QStringLiteral("Show the last error recorded for this camera."));
    tile->why->setVisible(false);
    foot->addWidget(tile->stop);
    foot->addWidget(tile->restart);
    foot->addWidget(tile->controls);
    foot->addStretch(1);
    foot->addWidget(tile->why);
    box_layout->addLayout(foot);

    const QString suffix = QString::number(static_cast<qulonglong>(i));
    const QString prefix = QStringLiteral("tile");
    tile->box->setObjectName(QStringLiteral("liveTile"));
    tile->box->setProperty("tileIndex", QVariant::fromValue(static_cast<qulonglong>(i)));
    tile->name->setObjectName(prefix + QStringLiteral("Name_") + suffix);
    tile->kind->setObjectName(prefix + QStringLiteral("Kind_") + suffix);
    tile->state->setObjectName(prefix + QStringLiteral("State_") + suffix);
    tile->fps->setObjectName(prefix + QStringLiteral("Fps_") + suffix);
    tile->drops->setObjectName(prefix + QStringLiteral("Drops_") + suffix);
    tile->frames->setObjectName(prefix + QStringLiteral("Frames_") + suffix);
    tile->file->setObjectName(prefix + QStringLiteral("File_") + suffix);
    tile->error->setObjectName(prefix + QStringLiteral("Error_") + suffix);
    tile->stop->setObjectName(prefix + QStringLiteral("Stop_") + suffix);
    tile->restart->setObjectName(prefix + QStringLiteral("Restart_") + suffix);
    tile->controls->setObjectName(prefix + QStringLiteral("Controls_") + suffix);
    tile->why->setObjectName(prefix + QStringLiteral("Why_") + suffix);

    camera_tile* raw = tile.get();
    QObject::connect(tile->stop, &QPushButton::clicked, this,
                     [this, raw]() { camera_action(raw->camera_index, kStop); });
    QObject::connect(tile->restart, &QPushButton::clicked, this,
                     [this, raw]() { camera_action(raw->camera_index, kRestart); });
    QObject::connect(tile->why, &QPushButton::toggled, this, [raw](bool shown) {
      if (raw->error != nullptr)
      {
        raw->error->setVisible(shown);
      }
    });

    grid_->addWidget(box, static_cast<int>(i / 2), static_cast<int>(i % 2));
    tiles_.push_back(std::move(tile));
  }
}

void live_panes::apply_tile(camera_tile& tile, const osr::control::CameraSnapshot& camera,
                            std::size_t position, bool /*first_update*/)
{
  Q_UNUSED(position);
  const QString key = state_key(camera);
  const bool failed = key == QStringLiteral("failed");

  set_state_property(tile.box, key);
  set_state_property(tile.state, key);

  tile.camera_index = camera.index;
  tile.name->setText(camera.label.empty() ? QStringLiteral("camera %1").arg(camera.index)
                                         : qs(camera.label));
  // CameraSnapshot has no kind/transport field yet; the sketch's "HDMI / JXS · multicast" is not
  // available from this seam, so the tile says so rather than guessing.
  tile.kind->setText(QStringLiteral("—"));
  tile.kind->setToolTip(
      QStringLiteral("Kind and transport are not reported by CameraSnapshot (label, state, fps, "
                     "drops, frames, file, error only)."));

  tile.state->setText(state_text(camera));
  tile.fps->setText(camera.fps > 0.0 ? QString::number(camera.fps, 'f', 2) : QStringLiteral("—"));
  tile.drops->setText(QString::number(static_cast<qlonglong>(camera.drops)));
  tile.frames->setText(QString::number(static_cast<qulonglong>(camera.frames)));

  const QString file = qs(camera.file);
  if (file.isEmpty())
  {
    tile.file->setText(failed ? QStringLiteral("no segment is being written")
                              : QStringLiteral("no file yet"));
    tile.file->setToolTip(QString());
  }
  else
  {
    tile.file->setText(basename(file));
    tile.file->setToolTip(file);
  }

  // Stop is only offered while something could still be written; a failed camera keeps Restart.
  tile.stop->setVisible(!failed);
  tile.stop->setEnabled(key == QStringLiteral("running") || key == QStringLiteral("starting"));
  tile.restart->setEnabled(true);

  tile.why->setVisible(failed);
  const QString error = qs(camera.error);
  if (failed)
  {
    tile.error->setText(error.isEmpty() ? QStringLiteral("No error text was recorded for this "
                                                         "camera.")
                                        : error);
    const bool show = tile.why->isChecked();
    tile.error->setVisible(show);
  }
  else
  {
    tile.error->setVisible(false);
  }
}

void live_panes::add_event(const QString& tag, const QString& text)
{
  if (!events_.empty() && events_.back().text == text)
  {
    return;
  }
  events_.push_back({tag, text});
  constexpr std::size_t kMaxEvents = 6;
  if (events_.size() > kMaxEvents)
  {
    events_.erase(events_.begin());
  }
}

void live_panes::update_status(const osr::control::RecorderStatus& status)
{
  const std::size_t count = status.cameras.size();
  ensure_tiles(count);

  int running = 0;
  int failed_count = 0;
  int starting = 0;
  int stopping = 0;
  int idle = 0;
  std::vector<alert_line> derived;

  for (std::size_t i = 0; i < count; ++i)
  {
    const osr::control::CameraSnapshot& camera = status.cameras[i];
    camera_tile& tile = *tiles_[i];
    apply_tile(tile, camera, i, false);

    const QString key = state_key(camera);
    const QString label =
        camera.label.empty() ? QStringLiteral("camera %1").arg(camera.index) : qs(camera.label);

    if (key == QStringLiteral("failed"))
    {
      ++failed_count;
      const QString error = qs(camera.error);
      // The recorder's own error text usually already names the camera; do not say it twice.
      QString text;
      if (error.isEmpty())
      {
        text = QStringLiteral("%1: %2 — no error text recorded").arg(label, state_text(camera));
      }
      else if (error.contains(label, Qt::CaseInsensitive))
      {
        text = error;
      }
      else
      {
        text = QStringLiteral("%1: %2 — %3").arg(label, state_text(camera), error);
      }
      derived.push_back({QStringLiteral("bad"), text});
    }
    else if (key == QStringLiteral("running"))
    {
      ++running;
    }
    else if (key == QStringLiteral("starting"))
    {
      ++starting;
    }
    else if (key == QStringLiteral("stopping"))
    {
      ++stopping;
    }
    else
    {
      ++idle;
    }

    auto state_it = prev_states_.find(camera.index);
    const bool seen = state_it != prev_states_.end();
    if (seen)
    {
      if (key == QStringLiteral("starting") && state_it->second != QStringLiteral("starting"))
      {
        add_event(QStringLiteral("info"),
                  QStringLiteral("%1: restarting (was %2)").arg(label, state_it->second));
      }

      auto file_it = prev_files_.find(camera.index);
      const QString file = qs(camera.file);
      if (file_it != prev_files_.end() && !file.isEmpty() && file != file_it->second)
      {
        add_event(QStringLiteral("info"),
                  QStringLiteral("%1: now writing %2").arg(label, basename(file)));
      }

      auto drop_it = prev_drops_.find(camera.index);
      if (drop_it != prev_drops_.end() && camera.drops > drop_it->second)
      {
        add_event(QStringLiteral("warn"),
                  QStringLiteral("%1: drop estimate rose to %2 (+%3)")
                      .arg(label)
                      .arg(static_cast<qlonglong>(camera.drops))
                      .arg(static_cast<qlonglong>(camera.drops - drop_it->second)));
      }
    }

    prev_states_[camera.index] = key;
    prev_drops_[camera.index] = camera.drops;
    prev_files_[camera.index] = qs(camera.file);
  }

  if (count == 0)
  {
    summary_->setText(QStringLiteral("No cameras configured."));
  }
  else
  {
    QString text = QStringLiteral("%1 of %2 cameras recording").arg(running).arg(count);
    if (failed_count > 0)
    {
      text += QStringLiteral(" · %1 failed").arg(failed_count);
    }
    if (starting > 0)
    {
      text += QStringLiteral(" · %1 restarting").arg(starting);
    }
    if (stopping > 0)
    {
      text += QStringLiteral(" · %1 stopping").arg(stopping);
    }
    if (idle > 0)
    {
      text += QStringLiteral(" · %1 idle").arg(idle);
    }
    summary_->setText(text);
  }

  take_root_->setText(status.root.empty() ? QStringLiteral("— (take root not set)")
                                          : qs(status.root));
  take_root_->setToolTip(qs(status.root));
  take_session_->setText(status.session.empty() ? QStringLiteral("unknown") : qs(status.session));
  take_elapsed_->setText(QStringLiteral("— (not exposed)"));
  take_format_->setText(QStringLiteral("— (not exposed)"));

  failure_lines_ = derived;
  render_alerts();
  refresh_recent_takes(qs(status.root), false);
}

void live_panes::render_alerts()
{
  QString signature;
  for (const alert_line& line : failure_lines_)
  {
    signature += line.tag + QLatin1Char('\x1f') + line.text + QLatin1Char('\n');
  }
  for (const alert_line& line : events_)
  {
    signature += line.tag + QLatin1Char('\x1f') + line.text + QLatin1Char('\n');
  }

  if (signature == alerts_signature_)
  {
    return;
  }
  alerts_signature_ = signature;

  while (QLayoutItem* item = alerts_layout_->takeAt(0))
  {
    if (QWidget* widget = item->widget())
    {
      widget->hide();
      widget->deleteLater();
    }
    delete item;
  }

  if (signature.isEmpty())
  {
    auto* empty = new QLabel(QStringLiteral("No alerts."), alerts_host_);
    empty->setObjectName(QStringLiteral("alertEmpty"));
    alerts_layout_->addWidget(empty);
    return;
  }

  auto add_line = [this](const alert_line& line) {
    auto* row = new QWidget(alerts_host_);
    auto* row_box = new QHBoxLayout(row);
    row_box->setContentsMargins(0, 0, 0, 0);
    row_box->setSpacing(8);
    auto* tag = new QLabel(line.tag == QStringLiteral("bad")    ? QStringLiteral("BLOCKED")
                           : line.tag == QStringLiteral("warn") ? QStringLiteral("WARN")
                                                                : QStringLiteral("NOTICE"),
                           row);
    tag->setObjectName(QStringLiteral("alertTag"));
    tag->setProperty("tag", line.tag);
    tag->setAlignment(Qt::AlignTop | Qt::AlignHCenter);
    row_box->addWidget(tag, 0, Qt::AlignTop);
    auto* text = new QLabel(line.text, row);
    text->setObjectName(QStringLiteral("alertText"));
    text->setProperty("tag", line.tag);
    text->setWordWrap(true);
    text->setTextInteractionFlags(Qt::TextSelectableByMouse);
    row_box->addWidget(text, 1);
    alerts_layout_->addWidget(row);
  };

  for (const alert_line& line : failure_lines_)
  {
    add_line(line);
  }
  for (const alert_line& line : events_)
  {
    add_line(line);
  }
}

void live_panes::refresh_recent_takes(const QString& root, bool force)
{
  const bool root_changed = root != scanned_root_;
  if (!force && !root_changed)
  {
    if (++updates_since_scan_ < 20)
    {
      return;
    }
  }
  updates_since_scan_ = 0;
  scanned_root_ = root;

  struct entry
  {
    QString path;
    QDateTime modified;
  };
  std::vector<entry> files;

  if (!root.isEmpty())
  {
    QDirIterator it(root, QStringList{QStringLiteral("*.json")}, QDir::Files | QDir::Readable,
                    QDirIterator::Subdirectories);
    int visited = 0;
    while (it.hasNext() && visited < 400)
    {
      const QString path = it.next();
      ++visited;
      files.push_back({path, it.fileInfo().lastModified()});
    }
  }

  std::sort(files.begin(), files.end(), [](const entry& a, const entry& b) {
    return a.modified > b.modified;
  });
  if (files.size() > 4)
  {
    files.resize(4);
  }

  struct row
  {
    QString name;
    QString detail;
  };
  std::vector<row> rows;

  if (root.isEmpty())
  {
    rows.push_back({QStringLiteral("No take root"), QStringLiteral("RecorderStatus::root is empty.")});
  }
  else if (files.empty())
  {
    rows.push_back({QStringLiteral("No sidecars yet"),
                    QStringLiteral("Nothing under %1 so far.").arg(root)});
  }
  else
  {
    for (const entry& file : files)
    {
      const QString document = read_head(file.path);
      const QString clip = json_field(document, QStringLiteral("clip"));
      const QString start = json_field(document, QStringLiteral("utc_start"));
      const QString frames = json_field(document, QStringLiteral("frames_written"));
      const QString drops = json_field(document, QStringLiteral("drop_estimate"));
      const QString status_text = json_field(document, QStringLiteral("status"));
      const bool gave_up = json_field(document, QStringLiteral("gave_up")) == QStringLiteral("true");
      const bool degraded =
          json_field(document, QStringLiteral("degraded")) == QStringLiteral("true");

      if (clip.isEmpty() && start.isEmpty() && frames.isEmpty())
      {
        rows.push_back({basename(file.path),
                        QStringLiteral("unreadable sidecar (no clip/utc_start/frames fields)")});
        continue;
      }

      QString name = clip.isEmpty() ? basename(file.path) : basename(clip);
      QStringList detail;
      detail << (start.isEmpty() ? QStringLiteral("start —") : start);
      detail << (frames.isEmpty() ? QStringLiteral("frames —")
                                  : QStringLiteral("%1 frames").arg(frames));
      detail << (drops.isEmpty() ? QStringLiteral("drops —") : QStringLiteral("%1 drops").arg(drops));
      if (gave_up)
      {
        detail << QStringLiteral("GAVE UP");
      }
      else if (degraded)
      {
        detail << QStringLiteral("degraded");
      }
      else if (!status_text.isEmpty())
      {
        detail << status_text;
      }
      rows.push_back({name, detail.join(QStringLiteral(" · "))});
    }
  }

  QString signature;
  for (const row& r : rows)
  {
    signature += r.name + QLatin1Char('\x1f') + r.detail + QLatin1Char('\n');
  }
  if (signature == recent_signature_)
  {
    return;
  }
  recent_signature_ = signature;

  clear_layout(recent_layout_);
  for (const row& r : rows)
  {
    auto* name = new QLabel(r.name, nullptr);
    name->setObjectName(QStringLiteral("kvValue"));
    name->setTextInteractionFlags(Qt::TextSelectableByMouse);
    recent_layout_->addWidget(name);
    auto* detail = new QLabel(r.detail, nullptr);
    detail->setObjectName(QStringLiteral("gapNote"));
    detail->setWordWrap(true);
    recent_layout_->addWidget(detail);
  }
}

void live_panes::camera_action(std::size_t index, int verb)
{
  if (backend_ == nullptr)
  {
    add_event(QStringLiteral("warn"),
              QStringLiteral("action refused: no control backend is attached"));
    render_alerts();
    return;
  }

  std::string reason;
  bool accepted = false;
  const char* what = "action";
  if (verb == kStop)
  {
    what = "stop";
    accepted = backend_->camera_stop(index, reason);
  }
  else if (verb == kRestart)
  {
    what = "restart";
    accepted = backend_->camera_restart(index, reason);
  }

  if (!accepted)
  {
    add_event(QStringLiteral("warn"),
              QStringLiteral("camera %1 %2 refused: %3")
                  .arg(index)
                  .arg(QString::fromUtf8(what), reason.empty() ? QStringLiteral("no reason given")
                                                               : qs(reason)));
    render_alerts();
  }
}
