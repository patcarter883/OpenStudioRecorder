// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

#include "ui-qt/configure_panes.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QShowEvent>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QTableWidget>
#include <QToolButton>
#include <QVBoxLayout>

#if !defined(_WIN32)
#include <dlfcn.h>
#include <sys/statvfs.h>
#endif

#include "control_backend.h"
#include "main.h"

namespace
{
// The codec list is identified by a stable id rather than by osr::Codec's ordinal, so the combo can
// put the entries in the order the sketch gives them. osr::Codec has all three (HTJ2K arrived with
// the JPEG 2000 Part 15 encoder merge), so every id has a real enumerator behind it.
constexpr int kDnxhr = 0;
constexpr int kHtj2k = 2;
constexpr int kProres = 1;

constexpr int codec_id_of(osr::Codec codec)
{
  switch (codec)
  {
    case osr::Codec::HTJ2K:
      return kHtj2k;
    case osr::Codec::ProRes:
      return kProres;
    case osr::Codec::DNxHR:
    default:
      return kDnxhr;
  }
}

constexpr osr::Codec codec_for_id(int id)
{
  switch (id)
  {
    case kHtj2k:
      return osr::Codec::HTJ2K;
    case kProres:
      return osr::Codec::ProRes;
    default:
      return osr::Codec::DNxHR;
  }
}

QString codec_name(int id)
{
  switch (id)
  {
    case kProres:
      return QStringLiteral("ProRes");
    case kHtj2k:
      return QStringLiteral("HTJ2K");
    default:
      return QStringLiteral("DNxHR");
  }
}

// The container follows the codec and is never chosen separately: mxfmux for DNxHR and HTJ2K,
// matroskamux for ProRes (main.cpp picks the muxer from the codec the same way).
QString container_for(int id) { return id == kProres ? QStringLiteral("MKV") : QStringLiteral("MXF"); }
QString extension_for(int id) { return id == kProres ? QStringLiteral(".mkv") : QStringLiteral(".mxf"); }

int quality_index(osr::Quality quality)
{
  switch (quality)
  {
    case osr::Quality::Low:
      return 0;
    case osr::Quality::Medium:
      return 1;
    case osr::Quality::High:
      return 2;
  }
  return 2;
}

osr::Quality quality_for_index(int index)
{
  switch (index)
  {
    case 0:
      return osr::Quality::Low;
    case 1:
      return osr::Quality::Medium;
    default:
      return osr::Quality::High;
  }
}

// A capture device's identity as the roster column wants it: the kernel node when the device
// advertises one, otherwise whatever name GStreamer gives it.
//
// The Qt target deliberately does not link GStreamer (CMakeLists: "headers only here"); main.cpp
// owns the device monitors. So the few calls needed to name a device are resolved from whatever the
// process already loaded, and when nothing did (a pane test with a synthesised config) the column
// says so instead of failing to link.
struct device_naming_api
{
  gchar* (*display_name)(gpointer device) = nullptr;
  gpointer (*properties)(gpointer device) = nullptr;
  const gchar* (*structure_string)(gpointer structure, const gchar* field) = nullptr;
  void (*structure_free)(gpointer structure) = nullptr;
  void (*free_string)(gpointer memory) = nullptr;
  bool resolved = false;
};

device_naming_api& device_naming()
{
  static device_naming_api api;
#if defined(__unix__) || defined(__APPLE__)
  if (!api.resolved)
  {
    api.resolved = true;
    api.display_name = reinterpret_cast<gchar* (*)(gpointer)>(
        dlsym(RTLD_DEFAULT, "gst_device_get_display_name"));
    api.properties = reinterpret_cast<gpointer (*)(gpointer)>(
        dlsym(RTLD_DEFAULT, "gst_device_get_properties"));
    api.structure_string = reinterpret_cast<const gchar* (*)(gpointer, const gchar*)>(
        dlsym(RTLD_DEFAULT, "gst_structure_get_string"));
    api.structure_free =
        reinterpret_cast<void (*)(gpointer)>(dlsym(RTLD_DEFAULT, "gst_structure_free"));
    api.free_string = reinterpret_cast<void (*)(gpointer)>(dlsym(RTLD_DEFAULT, "g_free"));
  }
#endif
  return api;
}

QString device_identity(GstDevice* device)
{
  if (device == nullptr)
  {
    return QStringLiteral("—");
  }
  device_naming_api& api = device_naming();
  if (api.display_name == nullptr)
  {
    return QStringLiteral("capture device (node not readable here)");
  }

  QString identity;
  if (api.properties != nullptr && api.structure_string != nullptr && api.structure_free != nullptr)
  {
    if (gpointer props = api.properties(device))
    {
      if (const gchar* path = api.structure_string(props, "device.path"))
      {
        identity = QString::fromUtf8(path);
      }
      api.structure_free(props);
    }
  }
  if (identity.isEmpty())
  {
    if (gchar* name = api.display_name(device))
    {
      identity = QString::fromUtf8(name);
      if (api.free_string != nullptr)
      {
        api.free_string(name);
      }
    }
  }
  return identity.isEmpty() ? QStringLiteral("—") : identity;
}

QString audio_device_name(GstDevice* device)
{
  if (device == nullptr)
  {
    return QStringLiteral("—");
  }
  device_naming_api& api = device_naming();
  if (api.display_name == nullptr)
  {
    return QStringLiteral("audio device");
  }
  gchar* name = api.display_name(device);
  const QString text = name != nullptr ? QString::fromUtf8(name) : QStringLiteral("—");
  if (name != nullptr && api.free_string != nullptr)
  {
    api.free_string(name);
  }
  return text;
}

int ms_of(GstClockTime time) { return static_cast<int>(GST_TIME_AS_MSECONDS(time)); }
GstClockTime clock_of_ms(int ms) { return static_cast<GstClockTime>(ms) * GST_MSECOND; }

QLabel* readout(const QString& text, const char* object_name = "readout")
{
  auto* label = new QLabel(text);
  label->setObjectName(QString::fromUtf8(object_name));
  label->setTextInteractionFlags(Qt::TextSelectableByMouse);
  return label;
}

// A labelled control: the sketch's 126 px label gutter followed by the control.
QWidget* field(const QString& text, QWidget* control)
{
  auto* row = new QWidget();
  auto* layout = new QHBoxLayout(row);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(10);
  auto* label = new QLabel(text, row);
  label->setObjectName(QStringLiteral("fieldLabel"));
  label->setFixedWidth(126);
  label->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
  layout->addWidget(label);
  layout->addWidget(control, 1);
  return row;
}

QWidget* pair(QWidget* left, QWidget* right)
{
  auto* row = new QWidget();
  auto* layout = new QHBoxLayout(row);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(14);
  layout->addWidget(left, 1);
  layout->addWidget(right, 1);
  return row;
}

// A card: title, an optional note in the header, then the caller's body layout.
QWidget* card(const QString& title, const QString& note, QVBoxLayout*& body)
{
  auto* frame = new QFrame();
  frame->setObjectName(QStringLiteral("card"));
  auto* column = new QVBoxLayout(frame);
  column->setContentsMargins(14, 12, 14, 14);
  column->setSpacing(9);

  auto* head = new QWidget(frame);
  auto* head_row = new QHBoxLayout(head);
  head_row->setContentsMargins(0, 0, 0, 0);
  head_row->setSpacing(10);
  auto* title_label = new QLabel(title, head);
  title_label->setObjectName(QStringLiteral("cardTitle"));
  head_row->addWidget(title_label);
  if (!note.isEmpty())
  {
    auto* note_label = new QLabel(note, head);
    note_label->setObjectName(QStringLiteral("cardNote"));
    head_row->addWidget(note_label);
  }
  head_row->addStretch(1);
  column->addWidget(head);

  body = new QVBoxLayout();
  body->setContentsMargins(0, 0, 0, 0);
  body->setSpacing(8);
  column->addLayout(body);
  return frame;
}

QSpinBox* spin(int low, int high, int value, const char* suffix = nullptr)
{
  auto* box = new QSpinBox();
  box->setRange(low, high);
  box->setValue(value);
  box->setKeyboardTracking(false);
  if (suffix != nullptr)
  {
    box->setSuffix(QString::fromUtf8(suffix));
  }
  return box;
}

QComboBox* combo(const QString& object_name)
{
  auto* box = new QComboBox();
  box->setObjectName(object_name);
  return box;
}

QLabel* hint(const QString& text, const char* object_name = "hint")
{
  auto* label = new QLabel(text);
  label->setObjectName(QString::fromUtf8(object_name));
  label->setWordWrap(true);
  return label;
}
}  // namespace

configure_panes::configure_panes(osr::control::Backend* backend, osr::Config* config, QWidget* parent)
    : QWidget(parent), backend_(backend), config_(config)
{
  setObjectName(QStringLiteral("configurePanes"));

  auto* outer = new QVBoxLayout(this);
  outer->setContentsMargins(18, 16, 18, 16);
  outer->setSpacing(10);

  auto* caption = new QLabel(QStringLiteral("CONFIGURE"), this);
  caption->setObjectName(QStringLiteral("sectionTitle"));
  outer->addWidget(caption);

  // The page states its own lock rule; the shell disables the rail while recording, but a direct
  // set_session_state() (a test, or a future in-page switch) must explain itself too.
  lock_banner_ = hint(QString(), "lockBanner");
  lock_banner_->setVisible(false);
  outer->addWidget(lock_banner_);

  auto* scroll = new QScrollArea(this);
  scroll->setObjectName(QStringLiteral("configureScroll"));
  scroll->setWidgetResizable(true);
  scroll->setFrameShape(QFrame::NoFrame);
  scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

  auto* content = new QWidget();
  content->setObjectName(QStringLiteral("configureContent"));
  auto* column = new QVBoxLayout(content);
  column->setContentsMargins(0, 0, 8, 0);
  column->setSpacing(12);

  build_session_card(column);
  build_sources_card(column);
  build_cameras_card(column);
  build_preview_card(column);
  column->addStretch(1);

  scroll->setWidget(content);
  outer->addWidget(scroll, 1);

  rebuild_roster();
  rebuild_audio_tracks();
  rebuild_jxs_cameras();
  refresh_derived();
  update_action_availability();
  apply_state();

  setStyleSheet(QStringLiteral(R"(
/* ---- configure_panes.cpp only: the page's own controls. The shell's theme.qss is shared with the
 * Live page and is deliberately untouched. Colours are the 004/005 palette. ---- */
QWidget#configurePanes, QWidget#configureContent { background: #0e1114; }
QScrollArea#configureScroll { background: #0e1114; border: 0; }
QFrame#card { background: #12161a; border: 1px solid #242a31; border-radius: 9px; }
QLabel#cardTitle { color: #78838d; font-size: 11px; letter-spacing: 1px; }
QLabel#cardNote { color: #5c666f; font-size: 11px; }
QLabel#fieldLabel { color: #8b959e; font-size: 12px; }
QLabel#readout, QLabel#cameraShapeValue {
    background: #0f1317; border: 1px solid #242a31; border-radius: 5px;
    color: #a8b2bb; font-family: "monospace"; font-size: 12px; padding: 5px 8px;
}
QLabel#hint { color: #78838d; font-size: 11.5px; }
QLabel#lockBanner {
    background: #2b2415; border: 1px solid #4a3c1c; border-radius: 6px;
    color: #e8c37a; font-size: 12px; padding: 6px 10px;
}
QLineEdit, QSpinBox, QComboBox {
    background: #0f1317; border: 1px solid #2f363e; border-radius: 5px;
    color: #dbe2e8; padding: 4px 7px; font-family: "monospace"; font-size: 12px;
}
QLineEdit:disabled, QSpinBox:disabled, QComboBox:disabled {
    background: #0c0f12; border-color: #242a31; color: #566169;
}
QLineEdit:focus, QSpinBox:focus, QComboBox:focus { border-color: #1c4a58; }
QComboBox::drop-down { border: 0; width: 16px; }
QComboBox QAbstractItemView {
    background: #12161a; border: 1px solid #2f363e; color: #dbe2e8;
    selection-background-color: #10262e; selection-color: #35c8f0;
}
QTableWidget {
    background: #0f1317; border: 1px solid #242a31; border-radius: 6px;
    color: #dbe2e8; gridline-color: #1b2026; font-size: 12px;
    selection-background-color: #10262e; selection-color: #35c8f0;
}
QHeaderView::section {
    background: #12161a; color: #78838d; border: 0; border-bottom: 1px solid #242a31;
    padding: 5px 8px; font-size: 10.5px; font-weight: 500;
}
QCheckBox { color: #dbe2e8; font-size: 12px; }
QCheckBox:disabled { color: #566169; }
QToolButton#advancedToggle {
    border: 0; border-top: 1px solid #242a31; color: #8b959e;
    text-align: left; padding: 7px 0; font-size: 12px;
}
QToolButton#advancedToggle:hover { color: #dbe2e8; }
)"));
}

// ---- Session ------------------------------------------------------------------------------

void configure_panes::build_session_card(QVBoxLayout* column)
{
  QVBoxLayout* body = nullptr;
  session_card_ = card(QStringLiteral("Session"),
                       QStringLiteral("one root drives every filename"), body);
  column->addWidget(session_card_);

  root_edit_ = new QLineEdit();
  root_edit_->setObjectName(QStringLiteral("takeRootEdit"));
  root_edit_->setPlaceholderText(QStringLiteral("/shows/EDA_2026/EDA_2026"));
  if (config_ != nullptr)
  {
    root_edit_->setText(QString::fromStdString(config_->root));
  }
  body->addWidget(field(QStringLiteral("Root"), root_edit_));

  codec_combo_ = combo(QStringLiteral("codecCombo"));
  codec_combo_->addItem(QStringLiteral("DNxHR"), kDnxhr);
  codec_combo_->addItem(QStringLiteral("HTJ2K"), kHtj2k);
  codec_combo_->addItem(QStringLiteral("ProRes"), kProres);

  quality_combo_ = combo(QStringLiteral("qualityCombo"));
  quality_combo_->addItem(QStringLiteral("Low"));
  quality_combo_->addItem(QStringLiteral("Medium"));
  quality_combo_->addItem(QStringLiteral("High"));

  if (config_ != nullptr)
  {
    const QSignalBlocker block_codec(codec_combo_);
    const QSignalBlocker block_quality(quality_combo_);
    codec_combo_->setCurrentIndex(codec_combo_->findData(codec_id_of(config_->codec)));
    quality_combo_->setCurrentIndex(quality_index(config_->quality));
  }
  body->addWidget(pair(field(QStringLiteral("Codec"), codec_combo_),
                       field(QStringLiteral("Quality"), quality_combo_)));

  codec_hint_ = hint(QString());
  codec_hint_->setObjectName(QStringLiteral("hint"));
  body->addWidget(codec_hint_);

  container_value_ = readout(QString());
  container_value_->setObjectName(QStringLiteral("containerValue"));
  naming_value_ = readout(QString());
  naming_value_->setObjectName(QStringLiteral("namingValue"));
  body->addWidget(pair(field(QStringLiteral("Container"), container_value_),
                       field(QStringLiteral("Naming"), naming_value_)));

  disk_free_value_ = readout(QString());
  disk_free_value_->setObjectName(QStringLiteral("diskFreeValue"));
  QWidget* guard = readout(
      QStringLiteral("ten minutes of every camera + 1 GB — measured at Start take"));
  guard->setObjectName(QStringLiteral("diskGuardValue"));
  body->addWidget(pair(field(QStringLiteral("Disk free"), disk_free_value_),
                       field(QStringLiteral("Disk guard"), guard)));

  auto* resilience = new QLabel(QStringLiteral("RESILIENCE — RESTART POLICY"));
  resilience->setObjectName(QStringLiteral("fieldLabel"));
  body->addWidget(resilience);

  restart_attempts_ = spin(0, 99, config_ != nullptr ? config_->restart_max_attempts : 6);
  restart_attempts_->setObjectName(QStringLiteral("restartMaxSpin"));
  restart_attempts_->setToolTip(
      QStringLiteral("Consecutive failures before this camera gives up for the take."));

  backoff_min_ =
      spin(0, 600, config_ != nullptr ? static_cast<int>(GST_TIME_AS_SECONDS(config_->restart_backoff_min)) : 1,
           " s");
  backoff_min_->setObjectName(QStringLiteral("restartBackoffMinSpin"));
  backoff_max_ =
      spin(0, 600, config_ != nullptr ? static_cast<int>(GST_TIME_AS_SECONDS(config_->restart_backoff_max)) : 30,
           " s");
  backoff_max_->setObjectName(QStringLiteral("restartBackoffMaxSpin"));

  body->addWidget(pair(field(QStringLiteral("Max attempts"), restart_attempts_),
                       field(QStringLiteral("Backoff"), pair(backoff_min_, backoff_max_))));

  // ---- Advanced ---------------------------------------------------------------------------
  advanced_toggle_ = new QToolButton();
  advanced_toggle_->setObjectName(QStringLiteral("advancedToggle"));
  advanced_toggle_->setText(
      QStringLiteral("Advanced — shape, audio, latencies, preview columns"));
  advanced_toggle_->setCheckable(true);
  advanced_toggle_->setChecked(false);
  advanced_toggle_->setArrowType(Qt::RightArrow);
  advanced_toggle_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
  advanced_toggle_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  advanced_toggle_->setCursor(Qt::PointingHandCursor);
  body->addWidget(advanced_toggle_);

  auto* adv_holder = new QWidget();
  auto* adv_layout = new QVBoxLayout(adv_holder);
  adv_layout->setContentsMargins(0, 0, 0, 0);
  adv_layout->setSpacing(8);
  advanced_body_ = adv_holder;
  advanced_body_->setVisible(false);
  body->addWidget(advanced_body_);

  width_ = spin(160, 8192, config_ != nullptr ? config_->v_width : 1920, " px");
  width_->setObjectName(QStringLiteral("widthSpin"));
  height_ = spin(90, 8192, config_ != nullptr ? config_->v_height : 1080, " px");
  height_->setObjectName(QStringLiteral("heightSpin"));
  adv_layout->addWidget(pair(field(QStringLiteral("Width"), width_),
                             field(QStringLiteral("Height"), height_)));

  framerate_ = spin(1, 240, config_ != nullptr ? config_->v_framerate : 30, " fps");
  framerate_->setObjectName(QStringLiteral("framerateSpin"));
  preview_cols_adv_ = spin(1, 8, config_ != nullptr ? config_->preview_cols : 2);
  preview_cols_adv_->setObjectName(QStringLiteral("previewColsAdvancedSpin"));
  adv_layout->addWidget(pair(field(QStringLiteral("Frame rate"), framerate_),
                             field(QStringLiteral("Preview columns"), preview_cols_adv_)));

  audio_rate_ = combo(QStringLiteral("audioRateCombo"));
  for (int rate : {44100, 48000, 96000})
  {
    audio_rate_->addItem(QStringLiteral("%1 Hz").arg(rate), rate);
  }
  if (config_ != nullptr)
  {
    const QSignalBlocker block(audio_rate_);
    const int index = audio_rate_->findData(config_->a_sample_rate);
    audio_rate_->setCurrentIndex(index >= 0 ? index : audio_rate_->findData(48000));
  }
  audio_channels_ = spin(1, 16, config_ != nullptr ? config_->a_channels : 2, " ch");
  audio_channels_->setObjectName(QStringLiteral("audioChannelsSpin"));
  adv_layout->addWidget(pair(field(QStringLiteral("Audio rate"), audio_rate_),
                             field(QStringLiteral("Channels"), audio_channels_)));

  base_margin_ = spin(0, 1000, config_ != nullptr ? ms_of(config_->base_safety_margin) : 5, " ms");
  base_margin_->setObjectName(QStringLiteral("baseMarginSpin"));
  capture_latency_ = spin(0, 5000, config_ != nullptr ? ms_of(config_->capture_latency) : 40, " ms");
  capture_latency_->setObjectName(QStringLiteral("captureLatencySpin"));
  adv_layout->addWidget(pair(field(QStringLiteral("Base margin"), base_margin_),
                             field(QStringLiteral("Capture latency"), capture_latency_)));

  preview_latency_ = spin(0, 5000, config_ != nullptr ? ms_of(config_->preview_latency) : 230, " ms");
  preview_latency_->setObjectName(QStringLiteral("previewLatencySpin"));
  encode_latency_ = spin(0, 10000, config_ != nullptr ? ms_of(config_->encode_latency) : 1000, " ms");
  encode_latency_->setObjectName(QStringLiteral("encodeLatencySpin"));
  adv_layout->addWidget(pair(field(QStringLiteral("Preview latency"), preview_latency_),
                             field(QStringLiteral("Encode latency"), encode_latency_)));

  max_buffer_ = spin(0, 10000, config_ != nullptr ? ms_of(config_->max_buffer_time) : 1000, " ms");
  max_buffer_->setObjectName(QStringLiteral("maxBufferSpin"));
  adv_layout->addWidget(field(QStringLiteral("Max buffer time"), max_buffer_));

  // ---- writes -----------------------------------------------------------------------------
  QObject::connect(advanced_toggle_, &QToolButton::toggled, this,
                   [this](bool open)
                   {
                     advanced_body_->setVisible(open);
                     advanced_toggle_->setArrowType(open ? Qt::DownArrow : Qt::RightArrow);
                   });

  QObject::connect(root_edit_, &QLineEdit::textEdited, this,
                   [this](const QString& text)
                   {
                     if (config_ != nullptr)
                     {
                       config_->root = text.toStdString();
                     }
                     refresh_derived();
                     save();
                   });

  QObject::connect(codec_combo_, &QComboBox::currentIndexChanged, this,
                   [this](int)
                   {
                     const int id = codec_combo_->currentData().toInt();
                     if (config_ != nullptr)
                     {
                       config_->codec = codec_for_id(id);
                     }
                     refresh_derived();
                     save();
                   });

  QObject::connect(quality_combo_, &QComboBox::currentIndexChanged, this,
                   [this](int index)
                   {
                     if (config_ != nullptr)
                     {
                       config_->quality = quality_for_index(index);
                     }
                     refresh_derived();
                     save();
                   });

  QObject::connect(restart_attempts_, &QSpinBox::valueChanged, this,
                   [this](int value)
                   {
                     if (config_ != nullptr)
                     {
                       config_->restart_max_attempts = value;
                     }
                     save();
                   });
  QObject::connect(backoff_min_, &QSpinBox::valueChanged, this,
                   [this](int value)
                   {
                     if (config_ != nullptr)
                     {
                       config_->restart_backoff_min =
                           static_cast<GstClockTime>(value) * GST_SECOND;
                     }
                     save();
                   });
  QObject::connect(backoff_max_, &QSpinBox::valueChanged, this,
                   [this](int value)
                   {
                     if (config_ != nullptr)
                     {
                       config_->restart_backoff_max =
                           static_cast<GstClockTime>(value) * GST_SECOND;
                     }
                     save();
                   });

  auto bind_shape = [this](QSpinBox* box, int osr::Config::*member)
  {
    QObject::connect(box, &QSpinBox::valueChanged, this,
                     [this, member](int value)
                     {
                       if (config_ != nullptr)
                       {
                         (*config_).*member = value;
                       }
                       save();
                     });
  };
  bind_shape(width_, &osr::Config::v_width);
  bind_shape(height_, &osr::Config::v_height);
  bind_shape(framerate_, &osr::Config::v_framerate);
  bind_shape(audio_channels_, &osr::Config::a_channels);

  QObject::connect(audio_rate_, &QComboBox::currentIndexChanged, this,
                   [this](int)
                   {
                     if (config_ != nullptr)
                     {
                       config_->a_sample_rate = audio_rate_->currentData().toInt();
                     }
                     save();
                   });

  // preview_cols is shown twice (Advanced and the Preview card): both edit the same field, so each
  // mirrors the other without re-entering its signal handler.
  auto set_preview_cols = [this](int value)
  {
    if (config_ != nullptr && config_->preview_cols != value)
    {
      config_->preview_cols = value;
      save();
    }
  };
  QObject::connect(preview_cols_adv_, &QSpinBox::valueChanged, this,
                   [this, set_preview_cols](int value)
                   {
                     const QSignalBlocker block(preview_cols_);
                     if (preview_cols_ != nullptr)
                     {
                       preview_cols_->setValue(value);
                     }
                     set_preview_cols(value);
                   });

  auto bind_time = [this](QSpinBox* box, GstClockTime osr::Config::*member)
  {
    QObject::connect(box, &QSpinBox::valueChanged, this,
                     [this, member](int value)
                     {
                       if (config_ != nullptr)
                       {
                         (*config_).*member = clock_of_ms(value);
                       }
                       save();
                     });
  };
  bind_time(base_margin_, &osr::Config::base_safety_margin);
  bind_time(capture_latency_, &osr::Config::capture_latency);
  bind_time(preview_latency_, &osr::Config::preview_latency);
  bind_time(encode_latency_, &osr::Config::encode_latency);
  bind_time(max_buffer_, &osr::Config::max_buffer_time);
}

// ---- Sources ------------------------------------------------------------------------------

void configure_panes::build_sources_card(QVBoxLayout* column)
{
  QVBoxLayout* body = nullptr;
  sources_card_ = card(QStringLiteral("Sources"),
                       QStringLiteral("labels drive filenames"), body);
  column->addWidget(sources_card_);

  roster_ = new QTableWidget(0, 5);
  roster_->setObjectName(QStringLiteral("rosterTable"));
  roster_->setHorizontalHeaderLabels({QStringLiteral("Label"), QStringLiteral("Kind"),
                                      QStringLiteral("Identity"), QStringLiteral("Audio tracks"),
                                      QString()});
  roster_->verticalHeader()->setVisible(false);
  roster_->verticalHeader()->setDefaultSectionSize(28);
  roster_->setSelectionBehavior(QAbstractItemView::SelectRows);
  roster_->setSelectionMode(QAbstractItemView::SingleSelection);
  roster_->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::SelectedClicked
                           | QAbstractItemView::EditKeyPressed);
  roster_->setShowGrid(false);
  // The roster is the one elastic thing in this card: it scrolls its own rows when the session grows,
  // so the card never has to grow past the window and the action row below it can never be pushed
  // under the fold (review finding: the three buttons were sliced by the card's bottom edge).
  roster_->setMinimumHeight(96);
  roster_->setMaximumHeight(140);
  roster_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
  roster_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Fixed);
  roster_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Fixed);
  roster_->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
  roster_->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Fixed);
  roster_->horizontalHeader()->setSectionResizeMode(4, QHeaderView::Fixed);
  roster_->setColumnWidth(0, 150);
  roster_->setColumnWidth(1, 100);
  roster_->setColumnWidth(3, 190);
  roster_->setColumnWidth(4, 92);
  body->addWidget(roster_);

  roster_note_ = hint(QString());
  body->addWidget(roster_note_);

  // The action row is its own layout row with its own margins, not a widget squeezed between two
  // tables: the card sizes to it, so a card edge can never cut a button in half.
  auto* actions = new QWidget();
  actions->setObjectName(QStringLiteral("sourceActions"));
  auto* action_row = new QHBoxLayout(actions);
  action_row->setContentsMargins(0, 4, 0, 4);
  action_row->setSpacing(8);

  add_source_button_ = new QPushButton(QStringLiteral("Add device source…"));
  add_source_button_->setObjectName(QStringLiteral("addSourceButton"));
  add_source_button_->setMinimumHeight(30);
  jxs_button_ = new QPushButton(QStringLiteral("JXS Cameras…"));
  jxs_button_->setObjectName(QStringLiteral("jxsDiscoverButton"));
  jxs_button_->setMinimumHeight(30);
  refresh_button_ = new QPushButton(QStringLiteral("Refresh"));
  refresh_button_->setObjectName(QStringLiteral("refreshButton"));
  refresh_button_->setMinimumHeight(30);
  refresh_button_->setToolTip(QStringLiteral("Re-read the session's sources from osr::Config."));
  action_row->addWidget(add_source_button_);
  action_row->addWidget(jxs_button_);
  action_row->addWidget(refresh_button_);
  action_row->addStretch(1);
  body->addWidget(actions);

  audio_title_ = new QLabel(QString());
  audio_title_->setObjectName(QStringLiteral("fieldLabel"));
  body->addWidget(audio_title_);

  audio_tracks_ = new QTableWidget(0, 2);
  audio_tracks_->setObjectName(QStringLiteral("audioTrackTable"));
  audio_tracks_->setHorizontalHeaderLabels({QStringLiteral("Audio track"), QString()});
  audio_tracks_->verticalHeader()->setVisible(false);
  audio_tracks_->verticalHeader()->setDefaultSectionSize(28);
  audio_tracks_->setSelectionMode(QAbstractItemView::NoSelection);
  audio_tracks_->setEditTriggers(QAbstractItemView::NoEditTriggers);
  audio_tracks_->setShowGrid(false);
  audio_tracks_->setMinimumHeight(64);
  audio_tracks_->setMaximumHeight(110);
  audio_tracks_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
  audio_tracks_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
  audio_tracks_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Fixed);
  audio_tracks_->setColumnWidth(1, 92);
  body->addWidget(audio_tracks_);

  add_track_button_ = new QPushButton(QStringLiteral("Add audio track…"));
  add_track_button_->setObjectName(QStringLiteral("addAudioTrackButton"));
  add_track_button_->setToolTip(QStringLiteral(
      "A source's tracks are its own audio devices; every one records to its own track in the file."));
  auto* track_row = new QWidget();
  auto* track_layout = new QHBoxLayout(track_row);
  track_layout->setContentsMargins(0, 0, 0, 0);
  track_layout->setSpacing(8);
  track_layout->addWidget(add_track_button_);
  track_layout->addStretch(1);
  body->addWidget(track_row);

  QObject::connect(refresh_button_, &QPushButton::clicked, this,
                   [this]
                   {
                     rebuild_roster();
                     rebuild_jxs_cameras();
                     refresh_derived();
                   });
  QObject::connect(add_source_button_, &QPushButton::clicked, this,
                   [this]
                   {
                     if (add_source_)
                     {
                       add_source_();
                     }
                   });
  QObject::connect(jxs_button_, &QPushButton::clicked, this,
                   [this]
                   {
                     if (jxs_discovery_)
                     {
                       jxs_discovery_();
                     }
                   });
  QObject::connect(add_track_button_, &QPushButton::clicked, this,
                   [this]
                   {
                     if (audio_picker_)
                     {
                       audio_picker_(selected_slot());
                     }
                   });
  QObject::connect(roster_, &QTableWidget::currentCellChanged, this,
                   [this](int, int, int, int) { rebuild_audio_tracks(); });
  QObject::connect(roster_, &QTableWidget::itemChanged, this,
                   [this](QTableWidgetItem* item)
                   {
                     if (item == nullptr || item->column() != 0 || config_ == nullptr)
                     {
                       return;
                     }
                     const int slot = item->row();
                     if (slot < 0 || slot >= slot_count())
                     {
                       return;
                     }
                     ensure_labels();
                     config_->labels[static_cast<std::size_t>(slot)] = item->text().toStdString();
                     save();
                   });
}

// ---- Cameras ------------------------------------------------------------------------------

void configure_panes::build_cameras_card(QVBoxLayout* column)
{
  QVBoxLayout* body = nullptr;
  cameras_card_ = card(QStringLiteral("Cameras"),
                       QStringLiteral("JXS only — stream shape and record mode"), body);
  column->addWidget(cameras_card_);

  camera_combo_ = combo(QStringLiteral("cameraCombo"));
  camera_mode_ = combo(QStringLiteral("cameraModeCombo"));
  camera_mode_->addItem(QStringLiteral("Encode (decode + re-encode)"),
                        static_cast<int>(osr::JxsRecordMode::Encode));
  camera_mode_->addItem(QStringLiteral("Passthrough (camera TS)"),
                        static_cast<int>(osr::JxsRecordMode::Passthrough));
  camera_mode_->addItem(QStringLiteral("To MKV (FFV1 lossless)"),
                        static_cast<int>(osr::JxsRecordMode::ToMkv));

  camera_transport_ = combo(QStringLiteral("cameraTransportCombo"));
  camera_transport_->addItem(QStringLiteral("Unicast"),
                             static_cast<int>(osr::JxsTransport::Unicast));
  camera_transport_->addItem(QStringLiteral("Multicast"),
                             static_cast<int>(osr::JxsTransport::Multicast));

  camera_group_ = readout(QString());
  camera_group_->setObjectName(QStringLiteral("cameraGroupValue"));

  body->addWidget(pair(field(QStringLiteral("Camera"), camera_combo_),
                       field(QStringLiteral("Record mode"), camera_mode_)));
  body->addWidget(pair(field(QStringLiteral("Transport"), camera_transport_),
                       field(QStringLiteral("Group"), camera_group_)));

  // Stream shape: resolution, fps and bits/pixel belong to the camera's own encoder and are read
  // back from it (its /api/controls form), so this build has nowhere to store them. The rule for an
  // unavailable value is an em dash plus a stated reason, never an invented default.
  auto shape_value = [this](const QString& reason)
  {
    auto* label = readout(QStringLiteral("—"));
    label->setObjectName(QStringLiteral("cameraShapeValue"));
    label->setToolTip(reason);
    return label;
  };
  QWidget* resolution = shape_value(QStringLiteral(
      "Not in osr::Config: the camera declares its own resolution (read from /api/controls)."));
  QWidget* rate = shape_value(QStringLiteral(
      "Not in osr::Config: the camera declares its own frame rate (read from /api/controls)."));
  QWidget* bits = shape_value(QStringLiteral(
      "Not in osr::Config: bits per pixel follows the camera's JPEG XS profile, not a stored field."));

  body->addWidget(pair(field(QStringLiteral("Resolution"), resolution),
                       field(QStringLiteral("Frame rate"), rate)));
  body->addWidget(pair(field(QStringLiteral("Bits / pixel"), bits),
                       field(QStringLiteral("Stream audio"), camera_audio_ = new QCheckBox(
                                                                  QStringLiteral("ST 302M track")))));
  camera_audio_->setObjectName(QStringLiteral("cameraAudioCheck"));

  camera_match_ = new QCheckBox(QStringLiteral("Match master on connect"));
  camera_match_->setObjectName(QStringLiteral("cameraMatchCheck"));
  camera_match_->setEnabled(false);
  camera_match_->setToolTip(QStringLiteral(
      "Not in osr::Config: matching is a one-shot camera action, not a stored setting — use "
      "\"Match cameras\"."));
  body->addWidget(field(QStringLiteral("Match"), camera_match_));

  // What this page cannot express, said out loud rather than dressed up as a setting.
  camera_gaps_ = hint(QStringLiteral(
      "Gaps: osr::Config stores no per-camera resolution, frame rate or bits/pixel (the camera owns "
      "them, so they read — until its /api/controls reports), and \"match master\" is an action, not "
      "a stored setting."));
  camera_gaps_->setObjectName(QStringLiteral("cameraGaps"));
  body->addWidget(camera_gaps_);

  auto* actions = new QWidget();
  auto* action_row = new QHBoxLayout(actions);
  action_row->setContentsMargins(0, 0, 0, 0);
  action_row->setSpacing(8);
  controls_button_ = new QPushButton(QStringLiteral("Controls…"));
  controls_button_->setObjectName(QStringLiteral("cameraControlsButton"));
  match_button_ = new QPushButton(QStringLiteral("Match cameras"));
  match_button_->setObjectName(QStringLiteral("matchCamerasButton"));
  action_row->addWidget(controls_button_);
  action_row->addWidget(match_button_);
  action_row->addStretch(1);
  body->addWidget(actions);

  cameras_note_ = hint(QStringLiteral(
      "The camera form is rendered from the camera's /api/controls, so it stays a dialog."));
  body->addWidget(cameras_note_);

  QObject::connect(camera_combo_, &QComboBox::currentIndexChanged, this,
                   [this](int index)
                   {
                     if (index >= 0)
                     {
                       show_camera(camera_combo_->itemData(index).toInt());
                     }
                   });
  QObject::connect(camera_mode_, &QComboBox::currentIndexChanged, this,
                   [this](int)
                   {
                     const int index = camera_combo_->currentIndex();
                     if (config_ == nullptr || index < 0)
                     {
                       return;
                     }
                     const int camera = camera_combo_->itemData(index).toInt();
                     if (camera < 0 || camera >= static_cast<int>(config_->jxs_cameras.size()))
                     {
                       return;
                     }
                     config_->jxs_cameras[static_cast<std::size_t>(camera)].mode =
                         static_cast<osr::JxsRecordMode>(camera_mode_->currentData().toInt());
                     save();
                   });
  QObject::connect(camera_transport_, &QComboBox::currentIndexChanged, this,
                   [this](int)
                   {
                     const int index = camera_combo_->currentIndex();
                     if (config_ == nullptr || index < 0)
                     {
                       return;
                     }
                     const int camera = camera_combo_->itemData(index).toInt();
                     if (camera < 0 || camera >= static_cast<int>(config_->jxs_cameras.size()))
                     {
                       return;
                     }
                     osr::JxsCamera& entry = config_->jxs_cameras[static_cast<std::size_t>(camera)];
                     entry.transport =
                         static_cast<osr::JxsTransport>(camera_transport_->currentData().toInt());
                     save();
                     show_camera(camera);  // the group readout follows the transport
                   });
  QObject::connect(camera_audio_, &QCheckBox::toggled, this,
                   [this](bool on)
                   {
                     const int index = camera_combo_->currentIndex();
                     if (config_ == nullptr || index < 0)
                     {
                       return;
                     }
                     const int camera = camera_combo_->itemData(index).toInt();
                     if (camera < 0 || camera >= static_cast<int>(config_->jxs_cameras.size()))
                     {
                       return;
                     }
                     config_->jxs_cameras[static_cast<std::size_t>(camera)].audio = on;
                     save();
                   });
  QObject::connect(controls_button_, &QPushButton::clicked, this,
                   [this]
                   {
                     if (!camera_controls_)
                     {
                       return;
                     }
                     const int index = camera_combo_->currentIndex();
                     if (index >= 0)
                     {
                       camera_controls_(camera_combo_->currentText());
                     }
                   });
  QObject::connect(match_button_, &QPushButton::clicked, this,
                   [this]
                   {
                     if (match_cameras_)
                     {
                       match_cameras_();
                     }
                   });
}

// ---- Preview ------------------------------------------------------------------------------

void configure_panes::build_preview_card(QVBoxLayout* column)
{
  QVBoxLayout* body = nullptr;
  preview_card_ = card(QStringLiteral("Preview"), QStringLiteral("a separate window, not a tile"),
                       body);
  column->addWidget(preview_card_);

  preview_cols_ = spin(1, 8, config_ != nullptr ? config_->preview_cols : 2);
  preview_cols_->setObjectName(QStringLiteral("previewColsSpin"));
  preview_cols_->setToolTip(QStringLiteral("How many preview tiles across the compositor."));
  body->addWidget(field(QStringLiteral("Columns"), preview_cols_));

  body->addWidget(hint(QStringLiteral(
      "Preview opens the GStreamer video window over a compositor of every camera. The picture is "
      "not a tile: this page only sets how it is laid out. Start preview is the header's action.")));

  QObject::connect(preview_cols_, &QSpinBox::valueChanged, this,
                   [this](int value)
                   {
                     if (config_ != nullptr && config_->preview_cols != value)
                     {
                       config_->preview_cols = value;
                       const QSignalBlocker block(preview_cols_adv_);
                       if (preview_cols_adv_ != nullptr)
                       {
                         preview_cols_adv_->setValue(value);
                       }
                       save();
                     }
                   });
}

// ---- state ---------------------------------------------------------------------------------

void configure_panes::set_session_state(const QString& state)
{
  state_ = state;
  apply_state();
}

void configure_panes::apply_state()
{
  const bool recording = state_ == QStringLiteral("recording");
  const bool preview = state_ == QStringLiteral("preview");

  // idle: everything. preview: sources and cameras only — that is what preview is for. recording:
  // nothing here at all (per-camera actions live on the Live page).
  const bool session_editable = !recording && !preview;
  const bool sources_editable = !recording;

  if (session_card_ != nullptr)
  {
    session_card_->setEnabled(session_editable);
  }
  if (preview_card_ != nullptr)
  {
    preview_card_->setEnabled(session_editable);
  }
  if (sources_card_ != nullptr)
  {
    sources_card_->setEnabled(sources_editable);
  }
  if (cameras_card_ != nullptr)
  {
    cameras_card_->setEnabled(sources_editable);
  }

  // Removing a source changes the source list itself, which a running preview would have to
  // re-negotiate; labels and audio tracks do not, so only removal is held back in preview.
  for (int row = 0; roster_ != nullptr && row < roster_->rowCount(); ++row)
  {
    if (QWidget* button = roster_->cellWidget(row, 4))
    {
      button->setEnabled(!recording && !preview);
    }
  }
  if (add_source_button_ != nullptr)
  {
    add_source_button_->setEnabled(!recording);
  }

  if (lock_banner_ != nullptr)
  {
    if (recording)
    {
      lock_banner_->setText(QStringLiteral(
          "Locked — a take is recording. Stop the take to change the configuration."));
      lock_banner_->setVisible(true);
    }
    else if (preview)
    {
      lock_banner_->setText(QStringLiteral(
          "Preview is running — sources and cameras stay editable; session settings are locked."));
      lock_banner_->setVisible(true);
    }
    else
    {
      lock_banner_->setVisible(false);
    }
  }

  update_action_availability();
}

void configure_panes::update_action_availability()
{
  // A button whose dialog the shell has not wired stays disabled and says why: no click that
  // silently does nothing.
  const bool recording = state_ == QStringLiteral("recording");

  if (add_source_button_ != nullptr && !recording)
  {
    add_source_button_->setEnabled(static_cast<bool>(add_source_));
    add_source_button_->setToolTip(
        add_source_ ? QStringLiteral("Pick a capture device and append it to the session.")
                    : QStringLiteral("The shell has not wired the device picker yet."));
  }
  if (jxs_button_ != nullptr)
  {
    jxs_button_->setEnabled(!recording && static_cast<bool>(jxs_discovery_));
    jxs_button_->setToolTip(
        jxs_discovery_ ? QStringLiteral("Discover, or type, a JPEG XS camera address.")
                       : QStringLiteral("The shell has not wired the JXS discovery dialog yet."));
  }
  if (add_track_button_ != nullptr)
  {
    add_track_button_->setEnabled(!recording && static_cast<bool>(audio_picker_));
    add_track_button_->setToolTip(
        audio_picker_ ? QStringLiteral("Add one of this machine's audio devices as a track.")
                      : QStringLiteral("The shell has not wired the audio device picker yet."));
  }
  if (controls_button_ != nullptr)
  {
    controls_button_->setEnabled(!recording && static_cast<bool>(camera_controls_));
    controls_button_->setToolTip(
        camera_controls_
            ? QStringLiteral("Open the camera's own control form (/api/controls).")
            : QStringLiteral("The shell has not wired the camera control dialog yet."));
  }
  if (match_button_ != nullptr)
  {
    match_button_->setEnabled(!recording && static_cast<bool>(match_cameras_));
    match_button_->setToolTip(
        match_cameras_ ? QStringLiteral("Make every JXS camera match the master's image settings.")
                       : QStringLiteral("The shell has not wired the match action yet."));
  }
}

void configure_panes::set_save_callback(std::function<void()> save)
{
  save_ = std::move(save);
}

void configure_panes::set_add_source_callback(std::function<void()> add)
{
  add_source_ = std::move(add);
  update_action_availability();
}

void configure_panes::set_jxs_discovery_callback(std::function<void()> discover)
{
  jxs_discovery_ = std::move(discover);
  update_action_availability();
}

void configure_panes::set_audio_picker_callback(std::function<void(int)> pick)
{
  audio_picker_ = std::move(pick);
  update_action_availability();
}

void configure_panes::set_camera_controls_callback(std::function<void(const QString&)> open)
{
  camera_controls_ = std::move(open);
  update_action_availability();
}

void configure_panes::set_match_cameras_callback(std::function<void()> match)
{
  match_cameras_ = std::move(match);
  update_action_availability();
}

void configure_panes::save()
{
  if (save_)
  {
    save_();
  }
}

// ---- derived text + roster -------------------------------------------------------------

void configure_panes::refresh_derived()
{
  const int codec =
      config_ != nullptr ? codec_id_of(config_->codec) : kDnxhr;
  const QString container = container_for(codec);
  const QString name = codec_name(codec);

  if (container_value_ != nullptr)
  {
    container_value_->setText(QStringLiteral("%1 — implied by %2").arg(container, name));
  }
  if (naming_value_ != nullptr)
  {
    naming_value_->setText(QStringLiteral("<root>-<label>-NNN%1 · never overwrites")
                               .arg(extension_for(codec)));
  }
  if (codec_hint_ != nullptr)
  {
    QString text;
    switch (codec)
    {
      case kHtj2k:
        // The merge's own numbers: at 1080p 4:2:2, High is reversible and runs at roughly
        // 460 Mbit/s, Medium (qstep 0.0156) at roughly 105, Low (0.0625) at roughly 35.
        text = QStringLiteral(
            "HTJ2K (JPEG 2000 Part 15) writes %1. Quality High is lossless (reversible, "
            "~460 Mbit/s at 1080p 4:2:2); Medium (~105 Mbit/s) and Low (~35 Mbit/s) quantise.")
                   .arg(container);
        break;
      case kProres:
        text = QStringLiteral("ProRes is variable rate, so its disk projection is an estimate. "
                              "Writes %1.")
                   .arg(container);
        break;
      default:
        text = QStringLiteral("DNxHR is a fixed-rate 10-bit 4:2:2 codec; High is HQ. Writes %1.")
                   .arg(container);
        break;
    }
    codec_hint_->setText(text);
  }
  refresh_disk();
}

void configure_panes::refresh_disk()
{
  if (disk_free_value_ == nullptr)
  {
    return;
  }
  if (config_ == nullptr || config_->root.empty())
  {
    disk_free_value_->setText(QStringLiteral("no root set"));
    return;
  }
  std::string dir = ".";
  const auto slash = config_->root.find_last_of("/\\");
  if (slash != std::string::npos && slash > 0)
  {
    dir = config_->root.substr(0, slash);
  }
#if !defined(_WIN32)
  struct statvfs vfs = {};
  if (statvfs(dir.c_str(), &vfs) == 0)
  {
    const double free_gb =
        static_cast<double>(vfs.f_bavail) * static_cast<double>(vfs.f_frsize) / 1e9;
    disk_free_value_->setText(
        QStringLiteral("%1 GB free — %2").arg(free_gb, 0, 'f', 1).arg(QString::fromStdString(dir)));
    return;
  }
  disk_free_value_->setText(QStringLiteral("free space unknown — %1").arg(QString::fromStdString(dir)));
#else
  disk_free_value_->setText(QString::fromStdString(dir));
#endif
}

void configure_panes::showEvent(QShowEvent* event)
{
  QWidget::showEvent(event);
  // The root may name a different filesystem by the time the page is opened again.
  refresh_disk();
}

void configure_panes::refresh_from_config()
{
  rebuild_roster();
  rebuild_audio_tracks();
  rebuild_jxs_cameras();
  refresh_derived();
}

int configure_panes::current_slot() const
{
  if (roster_ == nullptr || roster_->currentRow() < 0)
  {
    return -1;
  }
  return roster_->currentRow();
}

void configure_panes::select_slot(int slot)
{
  if (roster_ == nullptr)
  {
    return;
  }
  if (slot >= 0 && slot < roster_->rowCount())
  {
    roster_->setCurrentCell(slot, 0);
  }
}

int configure_panes::slot_count() const
{
  if (config_ == nullptr)
  {
    return 0;
  }
  return static_cast<int>(config_->video_sources.size() + config_->jxs_cameras.size());
}

int configure_panes::selected_slot() const
{
  if (roster_ == nullptr || roster_->currentRow() < 0)
  {
    return 0;
  }
  return roster_->currentRow();
}

int configure_panes::jxs_index_of_slot(int slot) const
{
  if (config_ == nullptr)
  {
    return -1;
  }
  const int devices = static_cast<int>(config_->video_sources.size());
  if (slot < devices || slot >= slot_count())
  {
    return -1;
  }
  return slot - devices;
}

void configure_panes::ensure_labels()
{
  if (config_ == nullptr)
  {
    return;
  }
  // NB: Xlib (which any main.h consumer may drag in) defines `slots` as a macro.
  const std::size_t wanted = static_cast<std::size_t>(slot_count());
  while (config_->labels.size() < wanted)
  {
    config_->labels.push_back("cam " + std::to_string(config_->labels.size() + 1));
  }
}

void configure_panes::rebuild_roster()
{
  if (roster_ == nullptr)
  {
    return;
  }
  const QSignalBlocker block(roster_);
  roster_->clearContents();
  roster_->setRowCount(slot_count());

  ensure_labels();

  for (int slot = 0; slot < slot_count(); ++slot)
  {
    const bool is_jxs = jxs_index_of_slot(slot) >= 0;
    auto* label_item = new QTableWidgetItem();
    label_item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsEditable);
    if (config_ != nullptr && slot < static_cast<int>(config_->labels.size()))
    {
      label_item->setText(QString::fromStdString(config_->labels[static_cast<std::size_t>(slot)]));
    }
    roster_->setItem(slot, 0, label_item);

    auto* kind_item = new QTableWidgetItem(is_jxs ? QStringLiteral("JXS camera")
                                                  : QStringLiteral("HDMI device"));
    kind_item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
    roster_->setItem(slot, 1, kind_item);

    QString identity = QStringLiteral("—");
    QString audio = QStringLiteral("0");
    if (config_ == nullptr)
    {
    }
    else if (is_jxs)
    {
      const osr::JxsCamera& camera =
          config_->jxs_cameras[static_cast<std::size_t>(jxs_index_of_slot(slot))];
      identity = QStringLiteral("%1:%2").arg(QString::fromStdString(camera.host)).arg(camera.port);
      if (camera.transport == osr::JxsTransport::Multicast && !camera.group.empty())
      {
        identity += QStringLiteral(" · grp %1").arg(QString::fromStdString(camera.group));
      }
      audio = camera.audio ? QStringLiteral("1 · camera (ST 302M)") : QStringLiteral("none");
    }
    else
    {
      identity = device_identity(config_->video_sources[static_cast<std::size_t>(slot)]);
      std::size_t tracks = 0;
      if (slot < static_cast<int>(config_->audio_sources.size()))
      {
        tracks = config_->audio_sources[static_cast<std::size_t>(slot)].size();
      }
      audio = tracks == 0 ? QStringLiteral("none")
                          : QStringLiteral("%1 · device track%2")
                                .arg(tracks)
                                .arg(tracks == 1 ? QString() : QStringLiteral("s"));
    }

    auto* identity_item = new QTableWidgetItem(identity);
    identity_item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
    roster_->setItem(slot, 2, identity_item);

    auto* audio_item = new QTableWidgetItem(audio);
    audio_item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
    roster_->setItem(slot, 3, audio_item);

    auto* remove = new QPushButton(QStringLiteral("Remove"));
    remove->setObjectName(QStringLiteral("removeSourceButton"));
    remove->setToolTip(QStringLiteral("Take this source out of the session (idle only)."));
    QObject::connect(remove, &QPushButton::clicked, this,
                     [this, slot]
                     {
                       if (config_ == nullptr || slot >= slot_count())
                       {
                         return;
                       }
                       const int jxs = jxs_index_of_slot(slot);
                       if (jxs >= 0)
                       {
                         config_->jxs_cameras.erase(config_->jxs_cameras.begin() + jxs);
                       }
                       else
                       {
                         const auto index = static_cast<std::size_t>(slot);
                         if (index < config_->video_sources.size())
                         {
                           config_->video_sources.erase(config_->video_sources.begin()
                                                        + static_cast<std::ptrdiff_t>(index));
                         }
                         if (index < config_->audio_sources.size())
                         {
                           config_->audio_sources.erase(config_->audio_sources.begin()
                                                        + static_cast<std::ptrdiff_t>(index));
                         }
                       }
                       if (static_cast<std::size_t>(slot) < config_->labels.size())
                       {
                         config_->labels.erase(config_->labels.begin() + slot);
                       }
                       save();
                       rebuild_roster();
                       rebuild_jxs_cameras();
                       rebuild_audio_tracks();
                     });
    roster_->setCellWidget(slot, 4, remove);
  }

  if (roster_->rowCount() > 0 && roster_->currentRow() < 0)
  {
    roster_->selectRow(0);
  }

  if (roster_note_ != nullptr)
  {
    const int count = slot_count();
    roster_note_->setText(
        count == 0
            ? QStringLiteral("No sources in the session. Add a device source, or discover a JXS "
                             "camera.")
            : QStringLiteral("%1 source%2 · a label becomes part of every filename, so it must "
                             "stay unique")
                  .arg(count)
                  .arg(count == 1 ? QString() : QStringLiteral("s")));
  }
  rebuild_audio_tracks();
}

void configure_panes::rebuild_audio_tracks()
{
  if (audio_tracks_ == nullptr)
  {
    return;
  }
  const QSignalBlocker block(audio_tracks_);
  audio_tracks_->clearContents();

  const int slot = selected_slot();
  const int jxs = jxs_index_of_slot(slot);

  if (audio_title_ != nullptr)
  {
    if (config_ == nullptr || slot >= slot_count())
    {
      audio_title_->setText(QStringLiteral("AUDIO TRACKS"));
    }
    else
    {
      const std::string& label =
          static_cast<std::size_t>(slot) < config_->labels.size()
              ? config_->labels[static_cast<std::size_t>(slot)]
              : std::string();
      audio_title_->setText(QStringLiteral("AUDIO TRACKS — %1")
                                .arg(QString::fromStdString(label).isEmpty()
                                         ? QStringLiteral("this source")
                                         : QString::fromStdString(label)));
    }
  }

  if (config_ == nullptr)
  {
    audio_tracks_->setRowCount(0);
    return;
  }

  if (jxs >= 0)
  {
    // A JXS camera carries one ST 302M track inside its own stream: there is no device list to edit.
    audio_tracks_->setRowCount(1);
    auto* name = new QTableWidgetItem(
        config_->jxs_cameras[static_cast<std::size_t>(jxs)].audio
            ? QStringLiteral("camera audio · ST 302M (from the camera's stream)")
            : QStringLiteral("camera audio disabled for this source"));
    name->setFlags(Qt::ItemIsEnabled);
    audio_tracks_->setItem(0, 0, name);
    auto* note = new QTableWidgetItem(QStringLiteral("—"));
    note->setFlags(Qt::ItemIsEnabled);
    audio_tracks_->setItem(0, 1, note);
    return;
  }

  std::vector<GstDevice*>* tracks = nullptr;
  if (slot < static_cast<int>(config_->audio_sources.size()))
  {
    tracks = &config_->audio_sources[static_cast<std::size_t>(slot)];
  }
  const int count = tracks != nullptr ? static_cast<int>(tracks->size()) : 0;
  audio_tracks_->setRowCount(count);
  for (int track = 0; track < count; ++track)
  {
    auto* name = new QTableWidgetItem(audio_device_name((*tracks)[static_cast<std::size_t>(track)]));
    name->setFlags(Qt::ItemIsEnabled);
    audio_tracks_->setItem(track, 0, name);

    auto* remove = new QPushButton(QStringLiteral("Remove"));
    remove->setObjectName(QStringLiteral("removeAudioTrackButton"));
    remove->setEnabled(state_ != QStringLiteral("recording"));
    QObject::connect(remove, &QPushButton::clicked, this,
                     [this, slot, track]
                     {
                       if (config_ == nullptr
                           || slot >= static_cast<int>(config_->audio_sources.size()))
                       {
                         return;
                       }
                       auto& list = config_->audio_sources[static_cast<std::size_t>(slot)];
                       if (track < static_cast<int>(list.size()))
                       {
                         list.erase(list.begin() + track);
                       }
                       save();
                       rebuild_roster();
                     });
    audio_tracks_->setCellWidget(track, 1, remove);
  }
  if (count == 0)
  {
    audio_tracks_->setRowCount(1);
    auto* empty = new QTableWidgetItem(QStringLiteral("no audio tracks — this source records no "
                                                      "audio"));
    empty->setFlags(Qt::ItemIsEnabled);
    audio_tracks_->setItem(0, 0, empty);
    auto* blank = new QTableWidgetItem(QString());
    blank->setFlags(Qt::ItemIsEnabled);
    audio_tracks_->setItem(0, 1, blank);
  }
}

void configure_panes::rebuild_jxs_cameras()
{
  if (camera_combo_ == nullptr)
  {
    return;
  }
  const QSignalBlocker block(camera_combo_);
  const int previous = camera_combo_->currentIndex() >= 0
                           ? camera_combo_->itemData(camera_combo_->currentIndex()).toInt()
                           : -1;
  camera_combo_->clear();

  const int count = config_ != nullptr ? static_cast<int>(config_->jxs_cameras.size()) : 0;
  for (int i = 0; i < count; ++i)
  {
    const osr::JxsCamera& camera = config_->jxs_cameras[static_cast<std::size_t>(i)];
    const QString name = QString::fromStdString(camera.name.empty() ? camera.host : camera.name);
    camera_combo_->addItem(QStringLiteral("%1 — %2:%3")
                               .arg(name, QString::fromStdString(camera.host))
                               .arg(camera.port),
                           i);
  }

  const bool has_cameras = count > 0;
  camera_combo_->setEnabled(has_cameras);
  camera_mode_->setEnabled(has_cameras);
  camera_transport_->setEnabled(has_cameras);
  camera_audio_->setEnabled(has_cameras);
  if (cameras_note_ != nullptr)
  {
    cameras_note_->setText(
        has_cameras
            ? QStringLiteral("The camera form is rendered from the camera's /api/controls, so it "
                             "stays a dialog. Shape fields are the camera's own.")
            : QStringLiteral("No JXS cameras in this session — the Cameras section applies only to "
                             "network cameras."));
  }

  if (!has_cameras)
  {
    if (camera_group_ != nullptr)
    {
      camera_group_->setText(QStringLiteral("—"));
    }
    return;
  }
  int target = previous;
  if (target < 0 || target >= count)
  {
    target = 0;
  }
  camera_combo_->setCurrentIndex(target);
  show_camera(target);
}

void configure_panes::show_camera(int index)
{
  if (config_ == nullptr || index < 0 || index >= static_cast<int>(config_->jxs_cameras.size()))
  {
    return;
  }
  const osr::JxsCamera& camera = config_->jxs_cameras[static_cast<std::size_t>(index)];
  const QSignalBlocker block_mode(camera_mode_);
  const QSignalBlocker block_transport(camera_transport_);
  const QSignalBlocker block_audio(camera_audio_);

  const int mode = camera_mode_->findData(static_cast<int>(camera.mode));
  camera_mode_->setCurrentIndex(mode >= 0 ? mode : 0);
  const int transport = camera_transport_->findData(static_cast<int>(camera.transport));
  camera_transport_->setCurrentIndex(transport >= 0 ? transport : 0);
  camera_audio_->setChecked(camera.audio);

  if (camera_group_ != nullptr)
  {
    if (camera.transport == osr::JxsTransport::Multicast)
    {
      camera_group_->setText(
          camera.group.empty()
              ? QStringLiteral("derived at start · index %1").arg(camera.group_index)
              : QStringLiteral("%1 · index %2")
                    .arg(QString::fromStdString(camera.group))
                    .arg(camera.group_index));
    }
    else
    {
      camera_group_->setText(
          QStringLiteral("unicast · port %1 (per camera)").arg(camera.port));
    }
  }
}

// ---- tests' entry points -------------------------------------------------------------------
