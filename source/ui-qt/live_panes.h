// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

#pragma once

#include <QString>
#include <QWidget>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <vector>

class QGridLayout;
class QLabel;
class QVBoxLayout;

namespace osr::control
{
class Backend;
struct CameraSnapshot;
struct RecorderStatus;
}  // namespace osr::control

// EXTENSION POINT. The Live page: per-camera tiles, the take card, the alert strip and the
// recent-takes list. The shell owns the page's frame, the header actions and the log strip;
// everything inside is this file's business.
//
// This widget is PASSIVE: it owns no timer and starts no thread. The shell's existing status poll
// calls update_status(), and every widget write happens on the UI thread from there. Buttons call
// the Backend's camera verbs and surface a refusal as an alert line, never as a modal that could
// block a take.
class live_panes : public QWidget
{
 public:
  explicit live_panes(osr::control::Backend* backend, QWidget* parent = nullptr);
  ~live_panes() override;

  live_panes(const live_panes&) = delete;
  live_panes& operator=(const live_panes&) = delete;

  // The one entry point the shell calls from its 400 ms status poll (and once at start-up).
  // Rebuilds the tiles only when the camera count changes; otherwise it is label writes.
  void update_status(const osr::control::RecorderStatus& status);

 private:
  struct camera_tile;  // defined in the .cpp

  struct alert_line
  {
    QString tag;  // bad | warn | info
    QString text;
  };

  void build();
  void ensure_tiles(std::size_t count);
  void apply_tile(camera_tile& tile, const osr::control::CameraSnapshot& camera, std::size_t position,
                  bool first_update);
  void render_alerts();
  void refresh_recent_takes(const QString& root, bool force);
  void add_event(const QString& tag, const QString& text);
  void camera_action(std::size_t index, int verb);

  enum camera_verb
  {
    kStop = 0,
    kRestart = 1
  };

  osr::control::Backend* backend_ = nullptr;

  QGridLayout* grid_ = nullptr;
  QLabel* summary_ = nullptr;
  QWidget* alerts_host_ = nullptr;
  QVBoxLayout* alerts_layout_ = nullptr;
  QString alerts_signature_;
  std::vector<alert_line> failure_lines_;  // derived from the latest status

  QLabel* take_root_ = nullptr;
  QLabel* take_session_ = nullptr;
  QLabel* take_elapsed_ = nullptr;
  QLabel* take_format_ = nullptr;

  QVBoxLayout* recent_layout_ = nullptr;
  QString recent_signature_;
  QString scanned_root_;
  int updates_since_scan_ = 0;

  std::vector<std::unique_ptr<camera_tile>> tiles_;
  std::map<std::size_t, QString> prev_states_;
  std::map<std::size_t, std::int64_t> prev_drops_;
  std::map<std::size_t, QString> prev_files_;
  std::vector<alert_line> events_;  // newest last; capped
};
