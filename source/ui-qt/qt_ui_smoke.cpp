// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

// The shell with no display: builds the window, feeds it a synthetic RecorderStatus and asserts what
// the operator would see. CTest supplies QT_QPA_PLATFORM=offscreen; the binary sets it too so a hand
// run on a headless box does not need the wrapper.

#include <QApplication>
#include <QComboBox>
#include <QCoreApplication>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QStandardItemModel>
#include <QString>
#include <QToolButton>
#include <QVariant>
#include <QWidget>
#include <cstdio>
#include <string>

#include "control_backend.h"
#include "ui-qt/qt_user_interface.h"

namespace
{
int failures = 0;

void check(bool ok, const char* what)
{
  if (!ok)
  {
    std::fprintf(stderr, "qt_ui_smoke: FAIL %s\n", what);
    ++failures;
  }
}

osr::control::CameraSnapshot camera(std::size_t index, std::string label, std::string state,
                                    double fps, std::uint64_t frames, std::string file,
                                    std::string error)
{
  osr::control::CameraSnapshot cam;
  cam.index = index;
  cam.label = std::move(label);
  cam.state = std::move(state);
  cam.fps = fps;
  cam.frames = frames;
  cam.file = std::move(file);
  cam.error = std::move(error);
  return cam;
}

// The seam, in miniature: a status the test writes and the three session verbs it counts.
struct fake_backend final : public osr::control::Backend
{
  osr::control::RecorderStatus snapshot;
  int preview_starts = 0;
  int take_starts = 0;
  int stops = 0;
  bool refuse = false;

  osr::control::RecorderStatus status() override
  {
    return snapshot;
  }

  bool camera_start(std::size_t, std::string& reason) override
  {
    reason = "no camera in the smoke test";
    return false;
  }
  bool camera_stop(std::size_t, std::string& reason) override
  {
    reason = "no camera in the smoke test";
    return false;
  }
  bool camera_restart(std::size_t, std::string& reason) override
  {
    reason = "no camera in the smoke test";
    return false;
  }
  bool session_start(bool record, std::string& reason) override
  {
    if (refuse)
    {
      reason = "refused for the smoke test";
      return false;
    }
    if (record)
    {
      ++take_starts;
    }
    else
    {
      ++preview_starts;
    }
    return true;
  }
  bool session_stop(std::string& reason) override
  {
    (void)reason;
    ++stops;
    return true;
  }
  bool config_reload(std::string& reason) override
  {
    reason = "not exercised here";
    return false;
  }
};

template<typename T>
T* control(QWidget* top, const char* name)
{
  return top == nullptr ? nullptr : top->findChild<T*>(QString::fromUtf8(name));
}
}  // namespace

int main()
{
  if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
  {
    qputenv("QT_QPA_PLATFORM", "offscreen");
  }

  fake_backend backend;
  backend.snapshot.session = "recording";
  backend.snapshot.root = "/srv/takes/EDA_2026";
  // One healthy camera and one that gave up: the two states the Live page must distinguish.
  backend.snapshot.cameras.push_back(
      camera(0, "nikon", "running", 59.9, 12604, "/srv/takes/EDA_2026/EDA_2026-nikon-001.mxf", ""));
  backend.snapshot.cameras.push_back(camera(
      1, "raspindi-1", "failed", 0.0, 4120, "", "raspindi-1: gave up after 6 attempts"));

  qt_user_interface ui(&backend, nullptr);
  ui.show();
  ui.refresh_now();
  QCoreApplication::processEvents();

  QWidget* top = ui.window();
  check(top != nullptr, "the shell has no top-level window");

  auto* chip = control<QLabel>(top, "stateChip");
  auto* subtitle = control<QLabel>(top, "subtitle");
  check(chip != nullptr, "the header has no state chip");
  check(chip != nullptr && chip->text() == QStringLiteral("Recording"),
        "the state chip did not follow a recording session");
  check(chip != nullptr && chip->property("state").toString() == QStringLiteral("recording"),
        "the state chip did not carry its recording style");

  check(subtitle != nullptr && subtitle->text().contains(QStringLiteral("2 cameras")),
        "the header did not count the cameras");
  check(subtitle != nullptr && subtitle->text().contains(QStringLiteral("/srv/takes/EDA_2026")),
        "the header did not show the take root");

  auto* start_preview = control<QPushButton>(top, "startPreview");
  auto* start_take = control<QPushButton>(top, "startTake");
  auto* stop_take = control<QPushButton>(top, "stopTake");
  check(start_preview != nullptr && start_take != nullptr && stop_take != nullptr,
        "the header is missing one of its three actions");
  check(stop_take != nullptr && stop_take->isEnabled(),
        "Stop take was not offered while recording");
  check(start_take != nullptr && !start_take->isEnabled(),
        "Start take was offered while recording");
  check(start_preview != nullptr && !start_preview->isEnabled(),
        "Start preview was offered while recording");

  auto* rail_configure = control<QToolButton>(top, "railConfigure");
  auto* rail_live = control<QToolButton>(top, "railLive");
  check(rail_configure != nullptr && rail_live != nullptr, "the rail is missing a view button");
  check(rail_configure != nullptr && !rail_configure->isEnabled(),
        "Configure stayed open while a take was recording");
  check(rail_configure != nullptr && !rail_configure->toolTip().isEmpty(),
        "a disabled Configure did not say why");

  // The two extension points are real widgets, constructed by the shell.
  check(control<QWidget>(top, "livePanes") != nullptr,
        "the Live page did not construct live_panes");
  check(control<QWidget>(top, "configurePanes") != nullptr,
        "the Configure page did not construct configure_panes");

  // The theme is a resource: if rcc dropped it the window would be unstyled and so would this check.
  check(!top->styleSheet().isEmpty(), "the console theme was not applied");

  auto* codec = control<QComboBox>(top, "codecCombo");
  check(codec != nullptr, "the Configure page has no codec combo");
  if (codec != nullptr)
  {
    const int htj2k = codec->findText(QStringLiteral("HTJ2K"));
    check(htj2k >= 0, "HTJ2K is missing from the codec list");
    const auto* model = qobject_cast<const QStandardItemModel*>(codec->model());
    check(model != nullptr && model->item(htj2k) != nullptr
              && (model->item(htj2k)->flags() & Qt::ItemIsEnabled),
          "HTJ2K is offered but disabled, though osr::Codec has it");
    check(codec->findText(QStringLiteral("DNxHR")) >= 0
              && codec->findText(QStringLiteral("ProRes")) >= 0,
          "DNxHR or ProRes went missing from the codec list");
  }

  // -- the log strip -----------------------------------------------------
  auto* log_session = control<QPlainTextEdit>(top, "logSession");
  auto* log_cameras = control<QPlainTextEdit>(top, "logCameras");
  auto* log_encoder = control<QPlainTextEdit>(top, "logEncoder");
  auto* filter = control<QLineEdit>(top, "logFilter");
  check(log_session != nullptr && log_cameras != nullptr && log_encoder != nullptr,
        "the log strip is missing one of its three views");
  check(filter != nullptr, "the log strip has no filter box");

  // Any thread may log; this call queues, as a worker's would.
  ui.append_log("CAM 2: gave up after 6 attempts");
  ui.append_log("session: take opened");
  QCoreApplication::processEvents();
  check(log_cameras != nullptr
            && log_cameras->toPlainText().contains(QStringLiteral("gave up after 6 attempts")),
        "the log strip did not accept a camera line");
  check(log_session != nullptr
            && log_session->toPlainText().contains(QStringLiteral("take opened")),
        "the log strip did not accept a session line");

  // The strip is painted in the console palette and the line is really drawn: a styled-but-blank
  // pane was the reported defect, and offscreen still renders real pixels.
  if (log_session != nullptr)
  {
    const QImage shot = log_session->grab().toImage();
    const auto luminance = [](QRgb px)
    { return (qRed(px) * 299 + qGreen(px) * 587 + qBlue(px) * 114) / 1000; };
    const int background = luminance(shot.pixel(shot.width() - 6, shot.height() / 2));
    check(background < 60, "the log pane is not painted in the dark console palette");
    int lit = 0;
    for (int y = 0; y < shot.height(); ++y)
    {
      for (int x = 0; x < qMin(shot.width(), 260); ++x)
      {
        lit += luminance(shot.pixel(x, y)) > 110 ? 1 : 0;
      }
    }
    check(lit > 40, "the log pane shows no text after a known line was appended");
  }

  if (filter != nullptr)
  {
    filter->setText(QStringLiteral("nothing-matches-this"));
    QCoreApplication::processEvents();
    check(log_cameras != nullptr && log_cameras->toPlainText().isEmpty(),
          "the filter did not hide a non-matching line");
    filter->clear();
    QCoreApplication::processEvents();
    check(log_cameras != nullptr
              && log_cameras->toPlainText().contains(QStringLiteral("gave up")),
          "clearing the filter did not restore the line");
  }

  // -- idle, one camera ------------------------------------------------
  backend.snapshot.session = "idle";
  backend.snapshot.cameras.resize(1);
  ui.refresh_now();
  QCoreApplication::processEvents();
  check(chip != nullptr && chip->text() == QStringLiteral("Idle"),
        "the state chip did not follow an idle session");
  check(chip != nullptr && chip->property("state").toString() == QStringLiteral("idle"),
        "the state chip did not carry its idle style");
  check(subtitle != nullptr && subtitle->text().contains(QStringLiteral("1 camera")),
        "the header did not say 1 camera for a single camera");
  check(subtitle != nullptr && !subtitle->text().contains(QStringLiteral("1 cameras")),
        "the header pluralised a single camera");
  check(rail_configure != nullptr && rail_configure->isEnabled(),
        "Configure stayed closed with no take running");
  check(stop_take != nullptr && !stop_take->isEnabled(), "Stop take was offered while idle");

  // -- a click is one backend call, and the status still decides --------
  if (start_take != nullptr)
  {
    start_take->click();
  }
  QCoreApplication::processEvents();
  check(backend.take_starts == 1, "one Start take click did not call session_start(record) once");
  check(backend.preview_starts == 0, "Start take also asked for a preview");
  check(start_take != nullptr && start_take->isEnabled() && stop_take != nullptr
            && !stop_take->isEnabled(),
        "a click moved the header off the status document");

  // -- a refusal is logged, not swallowed ------------------------------
  backend.refuse = true;
  if (start_preview != nullptr)
  {
    start_preview->click();
  }
  QCoreApplication::processEvents();
  check(backend.preview_starts == 0, "a refused preview still counted as started");
  check(log_session != nullptr
            && log_session->toPlainText().contains(QStringLiteral("refused for the smoke test")),
        "a refused action did not say why in the log strip");
  backend.refuse = false;

  if (failures != 0)
  {
    std::fprintf(stderr, "qt_ui_smoke: %d check(s) failed\n", failures);
    return 1;
  }
  std::printf(
      "qt_ui_smoke: PASS - state chip, camera count, header actions, rail, log strip, panes\n");
  return 0;
}
