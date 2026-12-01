// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

#include "ui-qt/qt_user_interface.h"

#include <QApplication>
#include <QCoreApplication>
#include <QFile>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMainWindow>
#include <QMetaObject>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollBar>
#include <QStackedWidget>
#include <QString>
#include <QStringList>
#include <QTextDocument>
#include <QStyle>
#include <QStyleFactory>
#include <QTabBar>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWidget>
#include <algorithm>
#include <string>

#include "ui-qt/configure_panes.h"
#include "ui-qt/live_panes.h"
#include "ui-qt/log_sink.h"

namespace
{
// The poll rate from the translation spec: fast enough that a session change raised by the HTTP API
// shows up while the operator is still looking, slow enough to be free. status() only reads atomics.
constexpr int kPollMs = 400;

// A strip that grows without bound is a memory leak with a scrollbar. Older lines are dropped; the
// process log file is the unbounded record.
constexpr int kLogCap = 4000;

enum log_category
{
  kSession = 0,
  kCameras = 1,
  kEncoder = 2,
  kCategoryCount = 3
};

// Provisional routing until the panes own their own streams: one category per line, first match.
// Camera-scoped lines name a camera; encoder-scoped ones name the encode chain.
auto category_for(const QString& line) -> int
{
  const QString lower = line.toLower();
  if (lower.contains(QStringLiteral("cam ")) || lower.contains(QStringLiteral("camera")))
  {
    return kCameras;
  }
  if (lower.contains(QStringLiteral("encoder")) || lower.contains(QStringLiteral("mux"))
      || lower.contains(QStringLiteral("avenc")) || lower.contains(QStringLiteral("pipeline")))
  {
    return kEncoder;
  }
  return kSession;
}
}  // namespace

// The strip's model: what each tab holds and what the filter currently hides.
struct qt_user_interface::log_store
{
  QStringList lines[kCategoryCount];
  QString filter;
};

qt_user_interface::qt_user_interface(osr::control::Backend* backend, osr::Config* config)
    : backend_(backend),
      config_(config),
      logs_(std::make_unique<log_store>())
{
  // One QApplication, owned here unless the host already made one (the smoke test may). A widget
  // cannot exist before it.
  if (QCoreApplication::instance() == nullptr)
  {
    static int argc = 1;
    static char arg0[] = "OpenStudioRecorder";
    static char* argv[] = {arg0, nullptr};
    app_ = std::make_unique<QApplication>(argc, argv);
  }

  // The console look is the QSS, not the platform theme: Fusion has no opinion about our palette.
  if (QStyle* fusion = QStyleFactory::create(QStringLiteral("Fusion")))
  {
    QApplication::setStyle(fusion);
  }

  build_shell();
  apply_theme();
  install_log_target();

  poll_ = new QTimer(window_.get());
  poll_->setInterval(kPollMs);
  QObject::connect(poll_, &QTimer::timeout, window_.get(), [this] { refresh_now(); });
  poll_->start();

  // Once, so the first paint is already in step rather than idle for a poll interval.
  refresh_now();
}

qt_user_interface::~qt_user_interface()
{
  // No queued line may land on a half-destroyed shell.
  osr::ui::set_log_target({});
  if (poll_ != nullptr)
  {
    poll_->stop();
  }
  window_.reset();
  app_.reset();
}

void qt_user_interface::build_shell()
{
  window_ = std::make_unique<QMainWindow>();
  window_->setObjectName(QStringLiteral("mainWindow"));
  window_->setWindowTitle(QStringLiteral("OpenStudioRecorder"));
  window_->resize(1440, 900);

  auto* central = new QWidget(window_.get());
  central->setObjectName(QStringLiteral("central"));
  auto* outer = new QVBoxLayout(central);
  outer->setContentsMargins(0, 0, 0, 0);
  outer->setSpacing(0);

  outer->addWidget(build_header());

  auto* body = new QWidget(central);
  body->setObjectName(QStringLiteral("body"));
  auto* body_row = new QHBoxLayout(body);
  body_row->setContentsMargins(0, 0, 0, 0);
  body_row->setSpacing(0);
  body_row->addWidget(build_rail());

  pages_ = new QStackedWidget(body);
  pages_->setObjectName(QStringLiteral("pages"));
  // The two extension points. Each is its own translation unit: the shell never edits their bodies.
  pages_->addWidget(new live_panes(backend_, pages_));
  configure_ = new configure_panes(backend_, config_, pages_);
  pages_->addWidget(configure_);
  pages_->setCurrentIndex(0);
  body_row->addWidget(pages_, 1);

  outer->addWidget(body, 1);
  outer->addWidget(build_log_strip());

  window_->setCentralWidget(central);
}

QWidget* qt_user_interface::build_header()
{
  auto* header = new QWidget(window_.get());
  header->setObjectName(QStringLiteral("header"));
  auto* row = new QHBoxLayout(header);
  row->setContentsMargins(16, 10, 16, 10);
  row->setSpacing(12);

  auto* title = new QLabel(QStringLiteral("OpenStudioRecorder"), header);
  title->setObjectName(QStringLiteral("title"));
  row->addWidget(title);

  subtitle_ = new QLabel(QStringLiteral("no session"), header);
  subtitle_->setObjectName(QStringLiteral("subtitle"));
  row->addWidget(subtitle_);

  // The selected camera's own state, as the recorder reports it. Never derived from a button.
  camera_state_ = new QLabel(QString(), header);
  camera_state_->setObjectName(QStringLiteral("cameraState"));
  row->addWidget(camera_state_);
  row->addStretch(1);

  // The one place the session state is stated. Its QSS is keyed on the `state` property, so a
  // colour change is four lines of cube, never a widget rebuild.
  state_chip_ = new QLabel(QStringLiteral("Idle"), header);
  state_chip_->setObjectName(QStringLiteral("stateChip"));
  state_chip_->setProperty("state", QStringLiteral("idle"));
  row->addWidget(state_chip_);

  start_preview_ = new QPushButton(QStringLiteral("Start preview"), header);
  start_preview_->setObjectName(QStringLiteral("startPreview"));
  start_preview_->setToolTip(QStringLiteral("Open a preview session without writing files."));
  row->addWidget(start_preview_);

  start_take_ = new QPushButton(QStringLiteral("Start take"), header);
  start_take_->setObjectName(QStringLiteral("startTake"));
  start_take_->setProperty("action", QStringLiteral("primary"));
  start_take_->setToolTip(QStringLiteral("Record every camera into the take root."));
  row->addWidget(start_take_);

  stop_take_ = new QPushButton(QStringLiteral("Stop take"), header);
  stop_take_->setObjectName(QStringLiteral("stopTake"));
  stop_take_->setProperty("action", QStringLiteral("stop"));
  stop_take_->setToolTip(QStringLiteral("Nothing is running."));
  stop_take_->setEnabled(false);
  row->addWidget(stop_take_);

  // Every action goes through the backend seam; the UI never touches a pipeline.
  QObject::connect(start_preview_, &QPushButton::clicked, window_.get(),
                   [this]
                   {
                     run_action("preview", [this](std::string& reason)
                                { return backend_->session_start(false, reason); });
                   });
  QObject::connect(start_take_, &QPushButton::clicked, window_.get(),
                   [this]
                   {
                     run_action("take", [this](std::string& reason)
                                { return backend_->session_start(true, reason); });
                   });
  QObject::connect(stop_take_, &QPushButton::clicked, window_.get(),
                   [this]
                   {
                     run_action("stop", [this](std::string& reason)
                                { return backend_->session_stop(reason); });
                   });

  return header;
}

QWidget* qt_user_interface::build_rail()
{
  auto* rail = new QWidget(window_.get());
  rail->setObjectName(QStringLiteral("rail"));
  rail->setFixedWidth(96);
  auto* column = new QVBoxLayout(rail);
  column->setContentsMargins(8, 12, 8, 12);
  column->setSpacing(6);

  auto* mark = new QLabel(QStringLiteral("OSR"), rail);
  mark->setObjectName(QStringLiteral("mark"));
  mark->setAlignment(Qt::AlignCenter);
  mark->setFixedSize(40, 40);
  column->addWidget(mark, 0, Qt::AlignHCenter);

  auto* sep = new QWidget(rail);
  sep->setObjectName(QStringLiteral("railSep"));
  sep->setFixedHeight(1);
  column->addWidget(sep);

  auto make_button = [rail](const char* text, const char* object_name)
  {
    auto* button = new QToolButton(rail);
    button->setObjectName(QString::fromUtf8(object_name));
    button->setText(QString::fromUtf8(text));
    button->setCheckable(true);
    button->setToolButtonStyle(Qt::ToolButtonTextOnly);
    // Fill the rail's width: a QToolButton is Fixed by default and would hug the left edge.
    button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    button->setFixedHeight(36);
    button->setCursor(Qt::PointingHandCursor);
    return button;
  };

  rail_live_ = make_button("Live", "railLive");
  rail_live_->setToolTip(QStringLiteral("Live: the camera tiles and the take."));
  rail_live_->setChecked(true);
  column->addWidget(rail_live_);

  rail_configure_ = make_button("Configure", "railConfigure");
  rail_configure_->setToolTip(QStringLiteral("Configure: session, sources and cameras."));
  column->addWidget(rail_configure_);

  // Exclusive pair, but not a QButtonGroup: two buttons and two pages do not need one, and a
  // QButtonGroup would swallow the checked state the page switch owns.
  QObject::connect(rail_live_, &QToolButton::clicked, window_.get(),
                   [this]
                   {
                     rail_live_->setChecked(true);
                     rail_configure_->setChecked(false);
                     pages_->setCurrentIndex(0);
                   });
  QObject::connect(rail_configure_, &QToolButton::clicked, window_.get(),
                   [this]
                   {
                     rail_live_->setChecked(false);
                     rail_configure_->setChecked(true);
                     pages_->setCurrentIndex(1);
                   });

  column->addStretch(1);
  return rail;
}

QWidget* qt_user_interface::build_log_strip()
{
  auto* strip = new QWidget(window_.get());
  strip->setObjectName(QStringLiteral("logStrip"));
  strip->setMinimumHeight(170);
  strip->setMaximumHeight(210);
  auto* column = new QVBoxLayout(strip);
  column->setContentsMargins(12, 4, 12, 10);
  column->setSpacing(4);

  auto* head = new QWidget(strip);
  auto* head_row = new QHBoxLayout(head);
  head_row->setContentsMargins(0, 0, 0, 0);
  head_row->setSpacing(8);

  log_tabs_ = new QTabBar(head);
  log_tabs_->setObjectName(QStringLiteral("logTabs"));
  log_tabs_->setDrawBase(false);
  log_tabs_->setExpanding(false);
  log_tabs_->addTab(QStringLiteral("Session"));
  log_tabs_->addTab(QStringLiteral("Cameras"));
  log_tabs_->addTab(QStringLiteral("Encoder"));
  head_row->addWidget(log_tabs_);
  head_row->addStretch(1);

  log_filter_ = new QLineEdit(head);
  log_filter_->setObjectName(QStringLiteral("logFilter"));
  log_filter_->setPlaceholderText(QStringLiteral("filter"));
  log_filter_->setClearButtonEnabled(true);
  log_filter_->setFixedWidth(200);
  head_row->addWidget(log_filter_);
  column->addWidget(head);

  log_pages_ = new QStackedWidget(strip);
  log_pages_->setObjectName(QStringLiteral("logPages"));
  const char* names[kCategoryCount] = {"logSession", "logCameras", "logEncoder"};
  for (int i = 0; i < kCategoryCount; ++i)
  {
    auto* view = new QPlainTextEdit(log_pages_);
    view->setObjectName(QString::fromUtf8(names[i]));
    view->setReadOnly(true);
    view->setUndoRedoEnabled(false);
    view->setLineWrapMode(QPlainTextEdit::NoWrap);
    view->document()->setMaximumBlockCount(kLogCap);
    log_views_[i] = view;
    log_pages_->addWidget(view);
  }
  column->addWidget(log_pages_, 1);

  QObject::connect(log_tabs_, &QTabBar::currentChanged, window_.get(),
                   [this](int index) { log_pages_->setCurrentIndex(index); });
  QObject::connect(log_filter_, &QLineEdit::textChanged, window_.get(),
                   [this](const QString&) { apply_log_filter(); });

  return strip;
}

void qt_user_interface::apply_theme()
{
  // Q_INIT_RESOURCE forces the linker to keep the generated resource object. Without it the theme
  // in a STATIC library is silently dropped: apply_theme() finds no :/theme.qss, applies nothing,
  // and the shell renders in Qt's light default while the panes (which carry inline stylesheets)
  // still look dark - an app split between two palettes with no error to explain it.
  Q_INIT_RESOURCE(osr_theme);

  QFile theme(QStringLiteral(":/theme.qss"));
  if (theme.open(QIODevice::ReadOnly | QIODevice::Text))
  {
    window_->setStyleSheet(QString::fromUtf8(theme.readAll()));
  }
  else
  {
    qWarning("qt-ui: :/theme.qss did not load - the shell will render unstyled");
  }
}

void qt_user_interface::show()
{
  if (window_ != nullptr)
  {
    window_->show();
  }
}

int qt_user_interface::run()
{
  // The loop belongs to whichever QApplication exists - this shell's own, or one the entry point
  // made with the real argv before the window was built.
  auto* app = qobject_cast<QApplication*>(QCoreApplication::instance());
  return app == nullptr ? 0 : app->exec();
}

QWidget* qt_user_interface::window() const
{
  return window_.get();
}

void qt_user_interface::post(std::function<void()> task)
{
  if (window_ == nullptr)
  {
    return;
  }
  QMetaObject::invokeMethod(window_.get(), [task = std::move(task)] { task(); },
                            Qt::QueuedConnection);
}

void qt_user_interface::append_log(const std::string& message)
{
  osr::ui::log_append(message);
}

void qt_user_interface::install_log_target()
{
  // The target the sink calls from ANY thread. It touches nothing but the event queue; the widget
  // write happens in log_line() on the UI thread.
  osr::ui::set_log_target(
      [this](const QString& line)
      {
        if (window_ == nullptr)
        {
          return;
        }
        QMetaObject::invokeMethod(window_.get(), [this, line] { log_line(line); },
                                  Qt::QueuedConnection);
      });
}

void qt_user_interface::log_line(const QString& raw)
{
  const QStringList parts = raw.split(QLatin1Char('\n'));
  for (const QString& part : parts)
  {
    QString line = part;
    if (line.endsWith(QLatin1Char('\r')))
    {
      line.chop(1);
    }
    if (line.trimmed().isEmpty())
    {
      continue;
    }
    const int category = category_for(line);
    logs_->lines[category].append(line);
    while (logs_->lines[category].size() > kLogCap)
    {
      logs_->lines[category].removeFirst();
    }
    if (!logs_->filter.isEmpty()
        && !line.contains(logs_->filter, Qt::CaseInsensitive))
    {
      continue;
    }
    log_views_[category]->appendPlainText(line);
  }
}

void qt_user_interface::apply_log_filter()
{
  logs_->filter = log_filter_->text().trimmed();
  for (int i = 0; i < kCategoryCount; ++i)
  {
    QStringList shown;
    if (logs_->filter.isEmpty())
    {
      shown = logs_->lines[i];
    }
    else
    {
      for (const QString& line : logs_->lines[i])
      {
        if (line.contains(logs_->filter, Qt::CaseInsensitive))
        {
          shown.append(line);
        }
      }
    }
    log_views_[i]->setPlainText(shown.join(QLatin1Char('\n')));
    log_views_[i]->verticalScrollBar()->setValue(log_views_[i]->verticalScrollBar()->maximum());
  }
}

void qt_user_interface::refresh_now()
{
  if (backend_ == nullptr)
  {
    return;
  }
  apply_status(backend_->status());
}

void qt_user_interface::apply_status(const osr::control::RecorderStatus& status)
{
  const QString session = QString::fromStdString(status.session);
  const bool recording = session == QStringLiteral("recording");
  const bool preview = session == QStringLiteral("preview");
  const bool idle = !recording && !preview;

  if (recording)
  {
    apply_chip(QStringLiteral("Recording"), "recording");
  }
  else if (preview)
  {
    apply_chip(QStringLiteral("Preview"), "preview");
  }
  else
  {
    apply_chip(QStringLiteral("Idle"), "idle");
  }

  const int cameras = static_cast<int>(status.cameras.size());
  const QString root = QString::fromStdString(status.root);
  const QString count = cameras == 1 ? QStringLiteral("1 camera")
                                     : QStringLiteral("%1 cameras").arg(cameras);
  subtitle_->setText(root.isEmpty() ? count : QStringLiteral("%1 · %2").arg(root, count));

  // Enablement comes from the status document, never from the click that asked for it - unless the
  // recorder itself has spoken (qt_recorder_ui): it knows about a transition in flight and this poll
  // does not. The chips above are still the status document's either way.
  if (!transport_owned_)
  {
    start_preview_->setEnabled(idle);
    start_preview_->setToolTip(
        idle ? QStringLiteral("Open a preview session without writing files.")
             : recording ? QStringLiteral("A take is recording.")
                         : QStringLiteral("A preview is already running."));

    start_take_->setEnabled(idle || preview);
    start_take_->setToolTip(recording ? QStringLiteral("A take is already recording.")
                                      : QStringLiteral("Record every camera into the take root."));

    stop_take_->setEnabled(!idle);
    stop_take_->setToolTip(!idle ? QStringLiteral("Stop the session; every camera finalises its file.")
                                 : QStringLiteral("Nothing is running."));
  }

  // The sketch's rule: the configuration is locked for the duration of a take.
  rail_configure_->setEnabled(!recording);
  rail_configure_->setToolTip(recording
                                  ? QStringLiteral("Stop the take to change the configuration.")
                                  : QStringLiteral("Configure: session, sources and cameras."));
  if (recording && pages_->currentIndex() == 1)
  {
    pages_->setCurrentIndex(0);
    rail_live_->setChecked(true);
    rail_configure_->setChecked(false);
  }
}

void qt_user_interface::apply_chip(const QString& text, const char* state)
{
  state_chip_->setText(text);
  state_chip_->setProperty("state", QString::fromUtf8(state));
  // A dynamic property only restyles when the widget is unpolished and polished again.
  state_chip_->style()->unpolish(state_chip_);
  state_chip_->style()->polish(state_chip_);
}

void qt_user_interface::apply_transport(const std::string& record_label, bool record_enabled,
                                        const std::string& preview_label, bool preview_enabled)
{
  transport_owned_ = true;
  // The recorder's labels are the FLTK panel's ("Start Preview" / "Stop Preview"). The console's own
  // verbs are lower case; the meaning is the recorder's.
  const bool previewing = preview_label.find("Stop") != std::string::npos;
  const bool recording = record_label.find("Stop") != std::string::npos;
  start_preview_->setText(previewing ? QStringLiteral("Stop preview")
                                     : QStringLiteral("Start preview"));
  start_preview_->setEnabled(preview_enabled);
  start_take_->setEnabled(record_enabled);
  start_take_->setText(QStringLiteral("Start take"));
  stop_take_->setEnabled(recording || previewing);
  start_take_->setToolTip(recording ? QStringLiteral("A take is already recording.")
                                    : QStringLiteral("Record every camera into the take root."));
  stop_take_->setToolTip(recording || previewing
                             ? QStringLiteral("Stop the session; every camera finalises its file.")
                             : QStringLiteral("Nothing is running."));
}

void qt_user_interface::set_camera_state(const std::string& text)
{
  camera_state_->setText(QString::fromStdString(text));
}

void qt_user_interface::refresh_configure()
{
  if (configure_ != nullptr)
  {
    configure_->refresh_from_config();
  }
}

int qt_user_interface::selected_source() const
{
  return configure_ != nullptr ? configure_->current_slot() : -1;
}

void qt_user_interface::select_source(int slot)
{
  if (configure_ != nullptr)
  {
    configure_->select_slot(slot);
  }
}

void qt_user_interface::run_action(const char* what,
                                   const std::function<bool(std::string&)>& action)
{
  if (backend_ == nullptr)
  {
    append_log(std::string(what) + ": no backend is wired into this build");
    return;
  }
  std::string reason;
  if (action(reason))
  {
    append_log(std::string(what) + ": accepted");
  }
  else
  {
    append_log(std::string(what) + " refused: " + reason);
  }
  // Stay in step after an action; the next poll would do it, but the operator gets the answer now.
  refresh_now();
}
