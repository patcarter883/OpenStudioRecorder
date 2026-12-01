// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

#pragma once

#include <QString>
#include <QWidget>
#include <functional>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QShowEvent;
class QSpinBox;
class QTableWidget;
class QToolButton;
class QVBoxLayout;

namespace osr
{
struct Config;
}

namespace osr::control
{
class Backend;
}

// The Configure page's contents: Session, Sources, Cameras and Preview. The shell owns the page's
// frame and the Live/Configure switch; everything inside is this file's business.
//
// The page edits osr::Config in place - it invents no config keys and keeps no shadow copy. Anything
// it writes is followed by the optional save callback, because persistence is the shell's (and
// main.cpp's) business, not a pane's.
//
// State rules (2026-11-29-recorder-ui-translation-walkthrough.md §2): everything is editable in
// `idle`; sources and camera controls stay editable in `preview`; nothing is editable in
// `recording`. The shell pushes the state in with set_session_state(); the pane never reaches back
// into the shell.
class configure_panes : public QWidget
{
 public:
  configure_panes(osr::control::Backend* backend, osr::Config* config, QWidget* parent = nullptr);

  // "idle" | "preview" | "recording" (anything else is treated as idle). Safe before show().
  void set_session_state(const QString& state);
  const QString& session_state() const { return state_; }

  // Rebuilds the whole page from osr::Config. The shell calls it when the recorder's camera set
  // changes (a source added, a session reloaded): the page keeps no copy, so there is nothing else
  // to update.
  void refresh_from_config();

  // The roster's selection, 0-based; -1 when there is none.
  int current_slot() const;
  void select_slot(int slot);

  // Called after every write into osr::Config. Unset means "nothing persists" - the page still
  // edits the live Config, it just does not claim the change was stored.
  void set_save_callback(std::function<void()> save);

  // Actions this pane does not own. Each is a no-op until the shell wires it, and the matching
  // button stays disabled and says so in its tooltip, so nothing looks live that is not.
  void set_add_source_callback(std::function<void()> add);            // "Add device source..."
  void set_jxs_discovery_callback(std::function<void()> discover);     // "JXS Cameras..."
  void set_audio_picker_callback(std::function<void(int slot)> pick);  // "Add audio track..."
  void set_camera_controls_callback(std::function<void(const QString& camera)> open);  // "Controls..."
  void set_match_cameras_callback(std::function<void()> match);        // "Match cameras"

 protected:
  void showEvent(QShowEvent* event) override;

 private:
  void build_session_card(QVBoxLayout* column);
  void build_sources_card(QVBoxLayout* column);
  void build_cameras_card(QVBoxLayout* column);
  void build_preview_card(QVBoxLayout* column);

  void apply_state();
  void update_action_availability();

  void refresh_derived();      // container, naming rule, codec hint, disk free
  void refresh_disk();
  void rebuild_roster();       // table + audio tracks + JXS camera list
  void rebuild_audio_tracks(); // the selected slot's audio devices
  void rebuild_jxs_cameras();  // the Cameras card's combo

  int slot_count() const;
  int selected_slot() const;
  int jxs_index_of_slot(int slot) const;  // -1 for a device slot
  void show_camera(int index);            // fill the Cameras card from jxs_cameras[index]
  void ensure_labels();
  void save();

  osr::control::Backend* backend_ = nullptr;
  osr::Config* config_ = nullptr;

  QString state_ = QStringLiteral("idle");

  std::function<void()> save_;
  std::function<void()> add_source_;
  std::function<void()> jxs_discovery_;
  std::function<void(int)> audio_picker_;
  std::function<void(const QString&)> camera_controls_;
  std::function<void()> match_cameras_;

  QWidget* session_card_ = nullptr;
  QWidget* sources_card_ = nullptr;
  QWidget* cameras_card_ = nullptr;
  QWidget* preview_card_ = nullptr;

  QLabel* lock_banner_ = nullptr;

  QLineEdit* root_edit_ = nullptr;
  QComboBox* codec_combo_ = nullptr;
  QComboBox* quality_combo_ = nullptr;
  QLabel* container_value_ = nullptr;
  QLabel* naming_value_ = nullptr;
  QLabel* disk_free_value_ = nullptr;
  QLabel* codec_hint_ = nullptr;
  QSpinBox* restart_attempts_ = nullptr;
  QSpinBox* backoff_min_ = nullptr;
  QSpinBox* backoff_max_ = nullptr;

  QToolButton* advanced_toggle_ = nullptr;
  QWidget* advanced_body_ = nullptr;
  QSpinBox* width_ = nullptr;
  QSpinBox* height_ = nullptr;
  QSpinBox* framerate_ = nullptr;
  QComboBox* audio_rate_ = nullptr;
  QSpinBox* audio_channels_ = nullptr;
  QSpinBox* preview_cols_ = nullptr;
  QSpinBox* preview_cols_adv_ = nullptr;
  QSpinBox* base_margin_ = nullptr;
  QSpinBox* capture_latency_ = nullptr;
  QSpinBox* preview_latency_ = nullptr;
  QSpinBox* encode_latency_ = nullptr;
  QSpinBox* max_buffer_ = nullptr;

  QTableWidget* roster_ = nullptr;
  QLabel* roster_note_ = nullptr;
  QPushButton* add_source_button_ = nullptr;
  QPushButton* jxs_button_ = nullptr;
  QPushButton* refresh_button_ = nullptr;
  QLabel* audio_title_ = nullptr;
  QTableWidget* audio_tracks_ = nullptr;
  QPushButton* add_track_button_ = nullptr;

  QComboBox* camera_combo_ = nullptr;
  QComboBox* camera_mode_ = nullptr;
  QComboBox* camera_transport_ = nullptr;
  QLabel* camera_group_ = nullptr;
  QCheckBox* camera_audio_ = nullptr;
  QCheckBox* camera_match_ = nullptr;
  QLabel* cameras_note_ = nullptr;
  QLabel* camera_gaps_ = nullptr;
  QPushButton* controls_button_ = nullptr;
  QPushButton* match_button_ = nullptr;
};
