// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

// The shipped FLTK window, behind osr::RecorderUi. Everything toolkit-specific the recorder needs
// lives here: the generated UserInterface, the extra chooser and buttons added in code, the .fl's
// own callbacks, and the marshalling onto FLTK's loop.
//
// Nothing in this file decides anything about a take. It shows what main.cpp says and reports what
// the operator clicked; the recorder owns the rest.

#include "fltk_recorder_ui.h"

#include <FL/Fl.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Choice.H>
#include <FL/Fl_Text_Buffer.H>
#include <FL/Fl_Window.H>

#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "UserInterface.h"
#include "main.h"         // osr::config: the codec/quality menus write it, exactly as before
#include "recorder_core.h"
#include "fltk_jxs_panes.h"

namespace
{
fltk_recorder_ui* g_instance = nullptr;
}

struct fltk_recorder_ui::State
{
  osr::RecorderUi::Actions actions;
  Fl_Choice* audio2 = nullptr;
  Fl_Text_Buffer* log_buffer = nullptr;
  std::vector<std::string> video_names;
  std::vector<std::string> audio_names;
  std::vector<std::string> audio2_names;
  std::vector<std::string> sources;
  int selected = -1;
  std::string log_text;
};

namespace
{

// --- marshalling -------------------------------------------------------------------------------
// FLTK 1.3 has no thread-safe widget writes: a worker hands a task to Fl::awake() and the callback
// runs it on the UI thread.
void run_task_cb(void* data)
{
  std::unique_ptr<std::function<void()>> task(static_cast<std::function<void()>*>(data));
  if (task != nullptr && *task)
    (*task)();
}

struct TimerJob
{
  double seconds = 0.0;
  std::function<void()> task;
  bool repeating = false;
};

void fire_timer_cb(void* data)
{
  std::unique_ptr<TimerJob> job(static_cast<TimerJob*>(data));
  if (job == nullptr)
    return;
  if (job->task)
    job->task();
  if (job->repeating)
  {
    auto* again = new TimerJob{job->seconds, job->task, true};
    Fl::add_timeout(again->seconds, fire_timer_cb, again);
  }
}

void arm_timer_cb(void* data)
{
  std::unique_ptr<TimerJob> job(static_cast<TimerJob*>(data));
  if (job == nullptr)
    return;
  Fl::add_timeout(job->seconds, fire_timer_cb, new TimerJob{job->seconds, job->task, job->repeating});
}

// The device choosers carry an INDEX, never a GstDevice*: main.cpp resolves it against the list it
// published.
void video_pick_cb(Fl_Widget*, void* data)
{
  if (const auto* self = fltk_recorder_ui::instance(); self != nullptr && self->actions().device_selected)
    self->actions().device_selected(osr::DeviceSlot::Video,
                                    static_cast<int>(reinterpret_cast<intptr_t>(data)));
}

void audio_pick_cb(Fl_Widget*, void* data)
{
  if (const auto* self = fltk_recorder_ui::instance(); self != nullptr && self->actions().device_selected)
    self->actions().device_selected(osr::DeviceSlot::Audio,
                                    static_cast<int>(reinterpret_cast<intptr_t>(data)));
}

void audio2_pick_cb(Fl_Widget*, void* data)
{
  if (const auto* self = fltk_recorder_ui::instance(); self != nullptr && self->actions().device_selected)
    self->actions().device_selected(osr::DeviceSlot::Audio2,
                                    static_cast<int>(reinterpret_cast<intptr_t>(data)));
}

void call(const std::function<void()>& action)
{
  if (action)
    action();
}

void add_audio_cb(Fl_Widget*, void*)
{
  if (const auto* self = fltk_recorder_ui::instance(); self != nullptr)
    call(self->actions().add_audio_track);
}

void drop_audio_cb(Fl_Widget*, void*)
{
  if (const auto* self = fltk_recorder_ui::instance(); self != nullptr)
    call(self->actions().drop_audio_track);
}

}  // namespace

fltk_recorder_ui::fltk_recorder_ui()
    : state_(new State)
{
  g_instance = this;
}

fltk_recorder_ui::~fltk_recorder_ui()
{
  if (g_instance == this)
    g_instance = nullptr;
  delete state_;
}

fltk_recorder_ui* fltk_recorder_ui::instance()
{
  return g_instance;
}

const osr::RecorderUi::Actions& fltk_recorder_ui::actions() const
{
  return state_->actions;
}

void fltk_recorder_ui::set_actions(Actions actions)
{
  state_->actions = std::move(actions);
}

// --- the surface main.cpp drives ----------------------------------------------------------------

void fltk_recorder_ui::set_transport_state(const std::string& record_label, bool record_enabled,
                                           const std::string& preview_label, bool preview_enabled)
{
  if (shell_ == nullptr)
    return;
  shell_->btn_record->label(record_label.c_str());
  if (record_enabled)
    shell_->btn_record->activate();
  else
    shell_->btn_record->deactivate();
  shell_->btn_preview->label(preview_label.c_str());
  if (preview_enabled)
    shell_->btn_preview->activate();
  else
    shell_->btn_preview->deactivate();
}

void fltk_recorder_ui::set_filename(const std::string& text)
{
  if (shell_ != nullptr)
    shell_->filename_input->value(text.c_str());
}

std::string fltk_recorder_ui::filename() const
{
  if (shell_ == nullptr)
    return {};
  const char* value = shell_->filename_input->value();
  return value != nullptr ? value : "";
}

void fltk_recorder_ui::set_sources(const std::vector<std::string>& lines)
{
  state_->sources = lines;
  if (shell_ == nullptr)
    return;
  // Rebuilt from scratch: appending to a populated browser is how the list grew a second copy of
  // every source on each refresh.
  shell_->browser_source_list->clear();
  for (const std::string& line : lines)
    shell_->browser_source_list->add(line.c_str());
}

std::vector<std::string> fltk_recorder_ui::sources() const
{
  return state_->sources;
}

int fltk_recorder_ui::selected_source() const
{
  if (shell_ == nullptr)
    return state_->selected;
  const int row = shell_->browser_source_list->value();
  return row > 0 ? row - 1 : -1;  // FLTK counts items from 1
}

void fltk_recorder_ui::select_source(int index)
{
  state_->selected = index;
  if (shell_ == nullptr)
    return;
  const int n = shell_->browser_source_list->size();
  if (index >= 0 && index + 1 <= n)
    shell_->browser_source_list->select(index + 1);
}

void fltk_recorder_ui::append_log(const std::string& line)
{
  // The widget is the UI thread's; the call may come from a camera thread. The task owns its copy.
  post([this, line]
       {
         if (shell_ != nullptr)
         {
           shell_->logDisplay->insert(line.c_str());
           shell_->logDisplay->insert("\n");
         }
         state_->log_text += line;
         state_->log_text += '\n';
       });
}

std::string fltk_recorder_ui::log_buffer() const
{
  // The mirror is written only on the UI thread, and read from there too (the take's label and the
  // session code run there). A copy keeps the reader safe from a concurrent append.
  return state_->log_text;
}

void fltk_recorder_ui::set_camera_state(const std::string& text)
{
  if (shell_ != nullptr)
    shell_->cam_state_out->value(text.c_str());
}

void fltk_recorder_ui::set_devices(const std::vector<std::string>& video_names,
                                   const std::vector<std::string>& audio_names,
                                   const std::vector<std::string>& audio2_names)
{
  state_->video_names = video_names;
  state_->audio_names = audio_names;
  state_->audio2_names = audio2_names;
  if (shell_ == nullptr)
    return;

  shell_->video_source_select->clear();
  for (size_t i = 0; i < video_names.size(); ++i)
    shell_->video_source_select->add(video_names[i].c_str(), 0, (Fl_Callback*)video_pick_cb,
                                     reinterpret_cast<void*>(static_cast<intptr_t>(i)), 0);
  if (!video_names.empty())
    shell_->video_source_select->value(1);  // FLTK counts items from 1

  shell_->audio_source_select->clear();
  for (size_t i = 0; i < audio_names.size(); ++i)
    shell_->audio_source_select->add(audio_names[i].c_str(), 0, (Fl_Callback*)audio_pick_cb,
                                     reinterpret_cast<void*>(static_cast<intptr_t>(i)), 0);
  if (!audio_names.empty())
    shell_->audio_source_select->value(1);

  if (state_->audio2 != nullptr)
  {
    state_->audio2->clear();
    for (size_t i = 0; i < audio2_names.size(); ++i)
      state_->audio2->add(audio2_names[i].c_str(), 0, (Fl_Callback*)audio2_pick_cb,
                          reinterpret_cast<void*>(static_cast<intptr_t>(i)), 0);
    state_->audio2->value(1);  // "(none)"
  }
}

void fltk_recorder_ui::post(std::function<void()> task)
{
  Fl::awake(&run_task_cb, new std::function<void()>(std::move(task)));
}

void fltk_recorder_ui::schedule(double seconds, std::function<void()> task, bool repeating)
{
  // Arming a timer is UI-thread work, and a caller may be a worker; queue the arming.
  Fl::awake(&arm_timer_cb, new TimerJob{seconds, std::move(task), repeating});
}

// --- lifecycle ----------------------------------------------------------------------------------

void fltk_recorder_ui::show(int argc, char** argv)
{
  // FLTK's own lock is what makes Fl::awake() from a worker safe; it must be taken before any
  // thread exists that will call it.
  Fl::lock();

  shell_ = new UserInterface;
  state_->log_buffer = new Fl_Text_Buffer;
  shell_->logDisplay->buffer(state_->log_buffer);

  // The optional second audio device of a new source, and the two buttons that add/drop it. Built
  // in code because the .fl cannot be regenerated here (no fluid on the build hosts).
  state_->audio2 = new Fl_Choice(119, 265, 225, 20, "Audio 2");
  state_->audio2->down_box(FL_BORDER_BOX);
  shell_->main_window->add(state_->audio2);

  auto* add = new Fl_Button(119, 290, 105, 20, "Add Audio");
  add->callback(add_audio_cb, nullptr);
  shell_->main_window->add(add);

  auto* drop = new Fl_Button(240, 290, 105, 20, "Drop Audio");
  drop->callback(drop_audio_cb, nullptr);
  shell_->main_window->add(drop);

  shell_->show(argc, argv);
}

int fltk_recorder_ui::run()
{
  return Fl::run();
}

void fltk_recorder_ui::quit()
{
  // FLTK 1.3 has no Fl::quit(): run() returns once no window is shown.
  for (Fl_Window* w = Fl::first_window(); w != nullptr;)
  {
    Fl_Window* next = Fl::next_window(w);
    w->hide();
    w = next;
  }
}

// ---- the .fl's own callbacks -------------------------------------------------------------------
//
// Declared in UserInterface.h and named by the generated UserInterface.cxx. Each one is the widget's
// vocabulary, nothing more: it forwards to the action main.cpp installed.

void refresh_sources_cb(Fl_Button*, void*)
{
  if (const auto* self = fltk_recorder_ui::instance(); self != nullptr)
    call(self->actions().refresh_sources);
}

void add_source_cb(Fl_Button*, void*)
{
  if (const auto* self = fltk_recorder_ui::instance(); self != nullptr)
    call(self->actions().add_source);
}

void remove_source_cb(Fl_Button*, void*)
{
  if (const auto* self = fltk_recorder_ui::instance(); self != nullptr)
    call(self->actions().remove_source);
}

void btn_preview_cb(Fl_Button*, void*)
{
  if (const auto* self = fltk_recorder_ui::instance(); self != nullptr)
    call(self->actions().preview);
}

void btn_record_cb(Fl_Button*, void*)
{
  if (const auto* self = fltk_recorder_ui::instance(); self != nullptr)
    call(self->actions().record);
}

void btn_stop_cb(Fl_Button*, void*)
{
  if (const auto* self = fltk_recorder_ui::instance(); self != nullptr)
    call(self->actions().stop);
}

void cam_start_cb(Fl_Button*, void*)
{
  if (const auto* self = fltk_recorder_ui::instance(); self != nullptr)
    if (self->actions().camera)
      self->actions().camera(0);
}

void cam_stop_cb(Fl_Button*, void*)
{
  if (const auto* self = fltk_recorder_ui::instance(); self != nullptr)
    if (self->actions().camera)
      self->actions().camera(1);
}

void cam_restart_cb(Fl_Button*, void*)
{
  if (const auto* self = fltk_recorder_ui::instance(); self != nullptr)
    if (self->actions().camera)
      self->actions().camera(2);
}

void cb_codec_select(Fl_Menu_*, void* v)
{
  // Convert the callback user_data pointer to an integer-sized type, then to the enum.
  osr::config.codec = static_cast<osr::Codec>(reinterpret_cast<std::intptr_t>(v));
}

void cb_quality_select(Fl_Menu_*, void* v)
{
  // Convert the callback user_data pointer to an integer-sized type, then to the enum.
  osr::config.quality = static_cast<osr::Quality>(reinterpret_cast<std::intptr_t>(v));
}
