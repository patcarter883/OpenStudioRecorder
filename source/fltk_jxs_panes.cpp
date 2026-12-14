// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

// The shipped FLTK build's two JPEG XS panes: the camera manager and a camera's controls pane.
//
// They are FLTK for the same reason the rest of the .fl is - they are this console's operator
// surface - and they live outside main.cpp so the recorder itself can be compiled into a front end
// that has never heard of FLTK. Everything they decide *about a camera* is main.cpp's
// (osr::add_jxs_camera, osr::start_match_walk, osr::jxs_controls_url); everything here is widgets.

#include <FL/Fl.H>
#include <FL/Fl_Box.H>
#include <FL/Fl_Browser.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Check_Button.H>
#include <FL/Fl_Choice.H>
#include <FL/Fl_Input.H>
#include <FL/Fl_Slider.H>
#include <FL/Fl_Value_Slider.H>
#include <FL/Fl_Window.H>

#include <pthread.h>

#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#include <fmt/core.h>

#include "fltk_jxs_panes.h"

#include "jxs_controls.h"   // the vendored control client: fetch/post/canon/stream configuration
#include "jxs_discovery.h"  // the vendored DNS-SD browse
#include "main.h"           // osr::Config / osr::JxsCamera
#include "recorder_core.h"  // add_jxs_camera, start_match_walk, the slot queries
#include "recorder_ui.h"

namespace
{
// The match walk's own widgets. They are the pane's, so they die with it; the walk itself is the
// recorder's and reports through osr::start_match_walk's callback.
std::atomic_bool g_match_running{false};
std::size_t g_match_slave_slot = 0;
Fl_Choice* g_match_master_choice = nullptr;
Fl_Check_Button* g_match_absolute = nullptr;
Fl_Box* g_match_status = nullptr;
Fl_Button* g_match_button = nullptr;
// The controls pane's own window, so a second open replaces the first instead of stacking.
Fl_Window* g_jxs_controls_win = nullptr;
}  // namespace

// window lifetime is the window's own: these are small, opened on demand and reused.
struct JxsCamUi
{
  Fl_Window* win = nullptr;
  Fl_Browser* found = nullptr;
  Fl_Input* host = nullptr;
  Fl_Input* api = nullptr;
  Fl_Input* name = nullptr;
  // Multicast: the transport selector plus the group block/index. The group is
  // ONE fixed port for every camera, so there is no per-camera port field here.
  Fl_Choice* transport = nullptr;
  Fl_Input* group_base = nullptr;
  Fl_Input* group_index = nullptr;
  std::atomic_bool scanning{false};
  jxs_discovered_camera_t results[JXS_DISC_MAX_CAMERAS];
  int n_results = 0;
};
static JxsCamUi* g_jxs_ui = nullptr;


static void jxs_scan_results_cb(void*);

// Run the browse off the UI thread: jxs_discovery_scan() blocks for its window, and a
// frozen UI is not an acceptable way to look for cameras.
static void* jxs_scan_thread(void*)
{
  JxsCamUi* ui = g_jxs_ui;
  ui->n_results = jxs_discovery_scan(ui->results, JXS_DISC_MAX_CAMERAS, 1500);
  ui->scanning.store(false);
  Fl::awake(jxs_scan_results_cb, ui);
  return nullptr;
}

static void jxs_scan_results_cb(void* data)
{
  JxsCamUi* ui = static_cast<JxsCamUi*>(data);
  ui->found->clear();
  for (int k = 0; k < ui->n_results; ++k) {
    const jxs_discovered_camera_t& c = ui->results[k];
    if (c.address[0] == '\0')
      continue;  // an advertisement with no A record is not usable
    ui->found->add(fmt::format("{} | {} | api {} | {} {}", 
                               c.name[0] ? c.name : c.instance, c.address,
                               c.api_port, c.codec, c.resolution).c_str());
  }
  if (ui->n_results == 0)
    ui->found->add("(no cameras answered - type an address below)");
  logAppend(fmt::format("JXS discovery: {} camera(s)", ui->n_results));
}

static void jxs_found_pick_cb(Fl_Widget* w, void*)
{
  Fl_Browser* b = static_cast<Fl_Browser*>(w);
  const int v = b->value() - 1;
  if (!g_jxs_ui || v < 0 || v >= g_jxs_ui->n_results)
    return;
  const jxs_discovered_camera_t& c = g_jxs_ui->results[v];
  // The A-record address, never a re-resolved .local name: the name can answer with an
  // unreachable global IPv6 first.
  g_jxs_ui->host->value(c.address);
  g_jxs_ui->api->value(c.api_port);
  g_jxs_ui->name->value(c.name[0] ? c.name : c.instance);
}

static void jxs_scan_clicked_cb(Fl_Button*, void*)
{
  if (!g_jxs_ui || g_jxs_ui->scanning.load())
    return;
  g_jxs_ui->scanning.store(true);
  g_jxs_ui->found->clear();
  g_jxs_ui->found->add("scanning _obr-cam._udp ...");
  pthread_t t;
  pthread_create(&t, nullptr, jxs_scan_thread, nullptr);
  pthread_detach(t);
}
static void jxs_add_camera_cb(Fl_Button*, void*)
{
  if (!g_jxs_ui)
    return;
  // Gather what the operator typed, then hand the camera to the recorder. What a camera IS - its
  // port, its group, whether its stream carries audio, how it is steered here - is main.cpp's.
  osr::JxsCameraSpec spec;
  spec.host = g_jxs_ui->host->value() ? g_jxs_ui->host->value() : "";
  spec.api_port = g_jxs_ui->api->value() ? g_jxs_ui->api->value() : "";
  spec.name = g_jxs_ui->name->value() ? g_jxs_ui->name->value() : "";
  spec.transport = (g_jxs_ui->transport && g_jxs_ui->transport->value() == 1)
                       ? osr::JxsTransport::Multicast
                       : osr::JxsTransport::Unicast;
  spec.group_base = g_jxs_ui->group_base && g_jxs_ui->group_base->value()
                        ? g_jxs_ui->group_base->value()
                        : "";
  spec.group_index = g_jxs_ui->group_index && g_jxs_ui->group_index->value()
                         ? g_jxs_ui->group_index->value()
                         : "";
  for (int r = 0; r < g_jxs_ui->n_results; ++r)
  {
    const jxs_discovered_camera_t& c = g_jxs_ui->results[r];
    if (!c.address[0])
      continue;  // an advertisement with no A record is not usable
    spec.discovered.push_back(osr::JxsDiscovered{c.instance, c.address, c.api_port});
  }
  osr::add_jxs_camera(spec);
}

void btn_jxs_cameras_cb(Fl_Button*, void*)
{
  if (!g_jxs_ui) {
    g_jxs_ui = new JxsCamUi;
    g_jxs_ui->win = new Fl_Window(560, 335, "JPEG XS cameras");
    new Fl_Box(15, 10, 530, 20, "Find cameras on the LAN, or type an address");
    g_jxs_ui->found = new Fl_Browser(15, 35, 530, 130);
    g_jxs_ui->found->type(FL_HOLD_BROWSER);
    g_jxs_ui->found->callback(jxs_found_pick_cb);
    Fl_Button* scan = new Fl_Button(15, 175, 120, 25, "Scan");
    scan->callback((Fl_Callback*)jxs_scan_clicked_cb);
    new Fl_Box(150, 175, 395, 25, "(discovery is a convenience - typing works without it)");
    g_jxs_ui->host = new Fl_Input(95, 210, 200, 25, "Address");
    g_jxs_ui->api = new Fl_Input(370, 210, 100, 25, "API port");
    g_jxs_ui->name = new Fl_Input(95, 245, 200, 25, "Label");
    // Transport: unicast (one port per camera, the classic path) or multicast
    // (ONE fixed port for every camera, separated by GROUP). See docs/multicast-mode.md.
    g_jxs_ui->transport = new Fl_Choice(95, 275, 200, 25, "Transport");
    g_jxs_ui->transport->add("Unicast|Multicast");
    g_jxs_ui->transport->value(0);
    g_jxs_ui->group_base = new Fl_Input(95, 305, 110, 25, "Group base");
    g_jxs_ui->group_base->value(JC_GROUP_BASE_DEFAULT);
    g_jxs_ui->group_index = new Fl_Input(300, 305, 60, 25, "index");
    g_jxs_ui->group_index->tooltip(
        "Multicast only. Blank = auto-assign the lowest free index from the LAN.");
    Fl_Button* add = new Fl_Button(370, 245, 100, 25, "Add camera");
    add->callback((Fl_Callback*)jxs_add_camera_cb);
    g_jxs_ui->win->end();
  }
  g_jxs_ui->win->show();
}

// ---- the controls pane -----------------------------------------------------
// The widget mapping is the descriptor's own classification (jc_widget_t), which the
// OBS plugin imports for the same purpose: Bool -> checkbox, Integer32 with an enum ->
// dropdown, bounded Integer32 -> slider, Float -> value slider, arrays -> token text.
// A control the camera reports as restart_required is shown disabled: it is read-only
// on the wire, so offering it would be a lie.
struct JxsCtrlWidget
{
  jc_widget_t kind;
  Fl_Widget* w;
  char name[JC_NAME_MAX];
};
static std::vector<JxsCtrlWidget> g_jxs_ctrl_widgets;

static char g_jxs_ctrl_url[JC_TEXT_MAX] = {0};
static Fl_Input* g_jxs_dest_input = nullptr;
static Fl_Input* g_jxs_dest_port = nullptr;

/* Stream shape: camera-side, restart-required, sent with the destination.
 * Index 0 of every table is "camera default" -> the node leaves the field
 * untouched. The label arrays are static because Fl_Choice stores the pointer,
 * not a copy. */
static Fl_Choice* g_jxs_stream_res = nullptr;
static Fl_Choice* g_jxs_stream_fps = nullptr;
static Fl_Choice* g_jxs_stream_bpp = nullptr;
static Fl_Choice* g_jxs_stream_audio = nullptr;
static const char* const kJxsAudioLabels[] = {"leave unchanged", "enabled", "disabled"};
static const int kJxsAudioValues[] = {-1, 1, 0};

static void jxs_controls_apply_cb(Fl_Button*, void*)
{
  if (g_jxs_ctrl_url[0] == '\0')
    return;
  std::string body = "{";
  bool first = true;
  for (const JxsCtrlWidget& row : g_jxs_ctrl_widgets) {
    // A restart_required control is read-only on the wire and is shown deactivated;
    // deactivated widgets are never POSTed.
    if (!row.w || !row.w->active())
      continue;
    std::string val;
    if (row.kind == JC_W_BOOL) {
      val = static_cast<Fl_Check_Button*>(row.w)->value() ? "true" : "false";
    } else if (row.kind == JC_W_ENUM) {
      Fl_Choice* ch = static_cast<Fl_Choice*>(row.w);
      val = fmt::format("{}", reinterpret_cast<intptr_t>(
                                  ch->menu()[ch->value()].user_data()));
    } else if (row.kind == JC_W_INT) {
      val = fmt::format("{}", static_cast<long>(static_cast<Fl_Slider*>(row.w)->value()));
    } else if (row.kind == JC_W_FLOAT) {
      val = fmt::format("{}", static_cast<double>(
                                  static_cast<Fl_Value_Slider*>(row.w)->value()));
    } else {
      // Array controls must travel as a JSON ARRAY of numbers. The node's control handler accepts
      // only Boolean, Number or JSONArray and refuses anything else as "needs a boolean or numeric
      // value", so the camera's canonical token string - quoted - was rejected outright, which is
      // what a tone curve came back as.
      char canon[JC_TEXT_MAX];
      jc_canon_tokens(static_cast<Fl_Input*>(row.w)->value(), canon, sizeof canon);
      std::string items;
      for (const char* p = canon; *p != '\0';) {
        char* end = nullptr;
        const double number = std::strtod(p, &end);
        if (end == p) {
          ++p;
          continue;
        }
        items += fmt::format("{}{}", items.empty() ? "" : ", ", number);
        p = end;
      }
      val = fmt::format("[{}]", items);
    }
    body += fmt::format("{}\"{}\": {}", first ? "" : ", ", row.name, val);
    first = false;
  }
  body += "}";
  if (first) {
    logAppend("Controls: nothing to apply.");
    return;
  }
  char resp[JC_TEXT_MAX] = {0};
  char err[JC_ERR_MAX] = {0};
  if (jc_controls_post(g_jxs_ctrl_url, body.c_str(), resp, sizeof resp, err, sizeof err))
    logAppend(fmt::format("Controls: applied {}", body));
  else
    logAppend(fmt::format("Controls: apply failed ({})", err));
}

static void jxs_controls_match_cb(Fl_Button*, void*)
{
  if (!g_match_master_choice || g_match_master_choice->size() <= 0)
    return;
  const int msel = g_match_master_choice->value();
  const size_t slave = g_match_slave_slot;
  const size_t master =
      static_cast<size_t>(reinterpret_cast<intptr_t>(g_match_master_choice->menu()[msel].user_data()));
  // Shape is the honest measure while both cameras are on auto exposure (the absolute level is the
  // AEs' business, not the curve's); absolute is the honest one once the exposure is pinned.
  const bool absolute = g_match_absolute && g_match_absolute->value() != 0;

  std::string why;
  // The recorder decides whether a walk can run, and the result comes back through the UI thread.
  if (!osr::start_match_walk(
          slave, master, absolute,
          [](const osr::MatchOutcome& outcome)
          {
            if (g_match_button)
              g_match_button->activate();
            if (g_match_status)
            {
              const std::string s = outcome.ok
                  ? fmt::format("Match: residual {:.2f} (gamma {:.2f}, contrast {:.2f})",
                                outcome.residual, outcome.gamma, outcome.contrast)
                  : std::string("Match: no result");
              g_match_status->copy_label(s.c_str());
              g_match_status->redraw();
            }
          },
          why))
  {
    logAppend(fmt::format("Match: {}", why));
    return;
  }
  if (g_match_button)
    g_match_button->deactivate();
  if (g_match_status)
  {
    g_match_status->copy_label("Match: running...");
    g_match_status->redraw();
  }
}

static void jxs_controls_dest_cb(Fl_Button*, void*);

void btn_jxs_controls_cb(Fl_Button*, void*)
{
  const int sel = osr::ui != nullptr ? osr::ui->selected_source() : -1;
  if (sel < 0 || !osr::slot_is_jxs(static_cast<size_t>(sel))) {
    logAppend("Controls: select a JXS camera in the source list first.");
    return;
  }
  const std::string url = osr::jxs_controls_url(static_cast<size_t>(sel));
  if (url.empty()) {
    logAppend("Controls: this camera has no API port known - add it via JXS Cameras... after a scan.");
    return;
  }
  jc_controls_t ctrl;
  if (!jc_controls_fetch(url.c_str(), &ctrl)) {
    logAppend(fmt::format("Controls: cannot reach {} ({})", url, ctrl.error));
    return;
  }
  g_strlcpy(g_jxs_ctrl_url, url.c_str(), sizeof g_jxs_ctrl_url);

  if (g_jxs_controls_win) {
    g_jxs_controls_win->hide();
    Fl::delete_widget(g_jxs_controls_win);
    g_jxs_controls_win = nullptr;
    // The match widgets die with the window; a walk that is still finishing must not touch freed
    // widgets, so drop the pointers here and let the rebuild below re-point them.
    g_match_master_choice = nullptr;
    g_match_absolute = nullptr;
    g_match_status = nullptr;
    g_match_button = nullptr;
  }
  g_jxs_ctrl_widgets.clear();

  const int rows = ctrl.n_fields + 11;
  // FLTK stores the label POINTER (Fl_Widget::label(const char*)); only
  // copy_label() duplicates it. ctrl is a local, so every label that points
  // into it must be copied - the window outlives this function.
  const std::string title = fmt::format("Controls - {}", osr::slot_label(static_cast<size_t>(sel)));
  Fl_Window* win = new Fl_Window(520, 40 + rows * 30 + 40, title.c_str());
  win->copy_label(title.c_str());
  int y = 30;
  if (!ctrl.status[0])
    snprintf(ctrl.status, sizeof ctrl.status, "%d control(s), hot=%s", ctrl.n_fields,
             ctrl.hot ? "yes" : "no");
  Fl_Box* status_box = new Fl_Box(15, 5, 490, 20, ctrl.status);
  status_box->copy_label(ctrl.status);

  for (int f = 0; f < ctrl.n_fields; ++f) {
    jc_field_t* c = &ctrl.fields[f];
    JxsCtrlWidget row{};
    row.kind = c->widget;
    g_strlcpy(row.name, c->name, sizeof row.name);
    // A ZOOM control states WHAT it drives: the node discovered the mechanism
    // from the device (libcamera ScalerCrop / Camera2 zoom range / a UVC
    // V4L2_CID_ZOOM_ABSOLUTE lens). Same rule as the OBS plugin's pane, so an
    // operator cannot mistake a digital crop for a lens.
    //
    // The label is held in a std::string and NOT handed to FLTK as a borrowed
    // pointer: Fl_Widget::label(const char*) stores the pointer, and anything
    // scoped to this loop body is overwritten by the next field - that is what
    // blanked every row in the pane. Each widget gets its own copy below.
    std::string label(c->name);
    if (c->has_zoom_type)
      label = fmt::format("{}  |  {}{}{}", c->name, jc_zoom_type_label(c->zoom_type),
                          c->zoom_type_source[0] ? ": " : "", c->zoom_type_source);
    Fl_Widget* w = nullptr;
    if (c->widget == JC_W_BOOL) {
      Fl_Check_Button* b = new Fl_Check_Button(25, y, 300, 25, label.c_str());
      b->value(c->has_value && c->val_bool);
      w = b;
    } else if (c->widget == JC_W_ENUM) {
      Fl_Choice* ch = new Fl_Choice(180, y, 250, 25, label.c_str());
      for (int e = 0; e < c->enum_count; ++e)
        ch->add(c->enums[e].label, nullptr, nullptr,
                reinterpret_cast<void*>(static_cast<intptr_t>(c->enums[e].value)));
      for (int e = 0; e < c->enum_count; ++e)
        if (c->has_value && c->enums[e].value == static_cast<int>(c->val_num))
          ch->value(e);
      w = ch;
    } else if (c->widget == JC_W_INT) {
      Fl_Slider* s = new Fl_Slider(180, y, 250, 25, label.c_str());
      s->type(FL_HOR_NICE_SLIDER);
      // Fl_Slider::draw() draws the label inside its own box, which for a nice
      // slider is the ~17px handle - the text never survives there. An outside
      // alignment hands the label to the group, which draws it in the name
      // column on the left like every other row.
      s->align(FL_ALIGN_LEFT);
      s->bounds(c->has_min ? c->imin : 0, c->has_max ? c->imax : 100);
      s->step(1);
      s->value(c->has_value ? c->val_num : 0);
      w = s;
    } else if (c->widget == JC_W_FLOAT) {
      Fl_Value_Slider* s = new Fl_Value_Slider(180, y, 250, 25, label.c_str());
      s->type(FL_HOR_NICE_SLIDER);
      s->align(FL_ALIGN_LEFT);
      s->bounds(c->has_min ? c->fmin : 0.0, c->has_max ? c->fmax : 1.0);
      s->value(c->has_value ? c->val_num : 0.0);
      w = s;
    } else {
      Fl_Input* in = new Fl_Input(180, y, 250, 25, label.c_str());
      if (c->has_value)
        in->value(c->val_text);
      w = in;
    }
    // copy_label() strdups; the widget frees its own copy when it is destroyed.
    w->copy_label(label.c_str());
    if (c->restart_required) {
      w->deactivate();
      w->tooltip("read-only while streaming: restart_required");
      const std::string rl = fmt::format("{} (restart required)", label);
      w->copy_label(rl.c_str());
    }
    row.w = w;
    g_jxs_ctrl_widgets.push_back(row);
    y += 30;
  }

  g_jxs_dest_input = new Fl_Input(180, y, 250, 25, "Stream destination");
  g_jxs_dest_port = new Fl_Input(445, y, 60, 25, "port");
  g_jxs_dest_port->value("5001");

  /* Readback: what the camera is ACTUALLY running, read from /api/status with the
   * shared jc_node_status_stream(), and rendered with jc_stream_status_display() -
   * the same helper the OBS plugin uses, so both panes agree. The readback is
   * read-only and harmless if the node is unreachable (it says so, it does not
   * invent values). */
  jc_stream_status_t st_now;
  const bool have_st = jc_node_status_stream(url.c_str(), &st_now);
  char rb_res[JC_TEXT_MAX], rb_fps[JC_TEXT_MAX], rb_bpp[JC_TEXT_MAX], rb_note[160];
  jc_stream_status_display(have_st ? &st_now : nullptr, rb_res, sizeof rb_res,
                           rb_fps, sizeof rb_fps, rb_bpp, sizeof rb_bpp, rb_note,
                           sizeof rb_note);
  const std::string rb_text = fmt::format(
      "Camera now running:  {}  @ {} fps  |  {} bpp   ({})", rb_res, rb_fps, rb_bpp, rb_note);
  Fl_Box* readback_box = new Fl_Box(15, y + 20, 490, 20, rb_text.c_str());
  readback_box->copy_label(rb_text.c_str());
  readback_box->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE);

  /* Stream shape. Each choice falls back to "camera default", which sends an
   * empty value so the node keeps whatever it has. The picker choices come from
   * jc_stream_pick_list(), the SAME derivation the OBS pane uses. */
  auto fill_choice = [&](Fl_Choice* ch, enum jc_stream_field field) {
    ch->add("camera default"); /* index 0 -> send nothing, node keeps its value */
    char csv[JC_TEXT_MAX];
    jc_stream_pick_list(field, have_st ? &st_now : nullptr, csv, sizeof csv);
    for (const char* p = csv; p && *p;) {
      const char* comma = std::strchr(p, ',');
      const std::string item(p, comma ? static_cast<size_t>(comma - p) : std::strlen(p));
      if (!item.empty())
        ch->add(item.c_str());
      p = comma ? comma + 1 : nullptr;
    }
  };

  g_jxs_stream_res = new Fl_Choice(180, y + 50, 150, 25, "Resolution");
  fill_choice(g_jxs_stream_res, JC_STREAM_RESOLUTION);
  g_jxs_stream_res->value(0);
  g_jxs_stream_fps = new Fl_Choice(400, y + 50, 105, 25, "fps");
  fill_choice(g_jxs_stream_fps, JC_STREAM_FPS);
  g_jxs_stream_fps->value(0);

  g_jxs_stream_bpp = new Fl_Choice(180, y + 80, 150, 25, "Bits/pixel");
  fill_choice(g_jxs_stream_bpp, JC_STREAM_BPP);
  g_jxs_stream_bpp->value(0);
  g_jxs_stream_audio = new Fl_Choice(400, y + 80, 105, 25, "Audio");
  for (const char* l : kJxsAudioLabels) g_jxs_stream_audio->add(l);
  g_jxs_stream_audio->value(0);

  Fl_Button* setdest = new Fl_Button(180, y + 110, 130, 25, "Set destination");
  setdest->callback((Fl_Callback*)jxs_controls_dest_cb);
  Fl_Button* apply = new Fl_Button(320, y + 110, 110, 25, "Apply hot");
  apply->callback((Fl_Callback*)jxs_controls_apply_cb);
  new Fl_Box(25, y + 140, 480, 20,
             "restart_required controls are read-only; the destination restarts the stream.");

  // --- Match cameras: drive the shared image-match helper on THIS camera (the slave)
  //     against a chosen master. The Pi node is the intended master (the flatter reference).
  g_match_slave_slot = static_cast<size_t>(sel);
  g_match_master_choice = new Fl_Choice(180, y + 175, 250, 25, "Match master");
  g_match_master_choice->tooltip(
      "The camera to match TO. The Raspberry Pi node is the intended master: it is the flatter "
      "reference (no tone curve), so this camera is bent to it.");
  for (size_t i = 0; i < osr::slot_count(); ++i)
  {
    if (i == g_match_slave_slot)
      continue;  // a camera cannot be its own master
    g_match_master_choice->add(osr::slot_label(i).c_str(), nullptr, nullptr,
                               reinterpret_cast<void*>(static_cast<intptr_t>(i)));
  }
  const int def_master = osr::default_match_master(g_match_slave_slot);
  for (int e = 0; e < g_match_master_choice->size(); ++e)
    if (static_cast<int>(reinterpret_cast<intptr_t>(
            g_match_master_choice->menu()[e].user_data())) == def_master)
      g_match_master_choice->value(e);
  g_match_absolute = new Fl_Check_Button(25, y + 205, 340, 25, "Exposure pinned (score absolute)");
  g_match_absolute->tooltip(
      "Off while both cameras are on auto exposure: the shape score is the honest measure then. "
      "On once the exposure is pinned: the absolute score is.");
  g_match_button = new Fl_Button(180, y + 235, 130, 25, "Match cameras");
  g_match_button->callback((Fl_Callback*)jxs_controls_match_cb);
  g_match_status = new Fl_Box(25, y + 265, 480, 20, "Match: idle");
  g_match_status->copy_label("Match: idle");
  g_match_status->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE);

  win->end();
  g_jxs_controls_win = win;
  win->show();
  logAppend(fmt::format("Controls: {} fetched {} field(s), {} restart-required",
                        url, ctrl.n_fields, ctrl.n_restart));
}

static void jxs_controls_dest_cb(Fl_Button*, void*)
{
  if (g_jxs_ctrl_url[0] == '\0' || !g_jxs_dest_input)
    return;
  const char* dest = g_jxs_dest_input->value();
  const int port = g_jxs_dest_port ? atoi(g_jxs_dest_port->value()) : 5001;
  if (!dest || *dest == '\0') {
    logAppend("Controls: enter a destination address first.");
    return;
  }
  const std::string port_str = fmt::format("{}", port);

  auto pick_idx = [](Fl_Choice* c, int n) {
    const int v = c ? c->value() : 0;
    return (v >= 0 && v < n) ? v : 0;
  };
  // The stream shape travels with the destination: all four keys restart the
  // node's stream, so one write covers them and the camera restarts once.
  //
  // The pickers are built from jc_stream_pick_list(), so what each menu index
  // MEANS is its label text, not a fixed table. Index 0 is "camera default" ->
  // send nothing (the node keeps its value); any other entry IS the value.
  auto sel_text = [](Fl_Choice* c) -> const char* {
    if (!c || c->value() < 0 || c->value() >= c->size())
      return "";
    const Fl_Menu_Item& it = c->menu()[c->value()];
    return it.label() ? it.label() : "";
  };
  char fps_buf[16] = "";
  char bpp_buf[16] = "";
  const char* res_sel = sel_text(g_jxs_stream_res);
  const char* fps_sel = sel_text(g_jxs_stream_fps);
  const char* bpp_sel = sel_text(g_jxs_stream_bpp);
  if (fps_sel[0] && std::strcmp(fps_sel, "camera default") != 0)
    std::snprintf(fps_buf, sizeof fps_buf, "%d", atoi(fps_sel));
  if (bpp_sel[0] && std::strcmp(bpp_sel, "camera default") != 0)
    std::snprintf(bpp_buf, sizeof bpp_buf, "%d", atoi(bpp_sel));

  jc_stream_cfg_t cfg{};
  cfg.dest = dest;
  cfg.port = port_str.c_str();
  cfg.resolution = (res_sel[0] && std::strcmp(res_sel, "camera default") != 0) ? res_sel : "";
  cfg.fps = atoi(fps_buf);   /* 0 == unchanged */
  cfg.bpp = atoi(bpp_buf);   /* 0 == unchanged */
  cfg.audio = kJxsAudioValues[pick_idx(g_jxs_stream_audio, 3)];

  char resp[JC_TEXT_MAX] = {0};
  char err[JC_ERR_MAX] = {0};
  if (jc_node_configure_stream(g_jxs_ctrl_url, &cfg, resp, sizeof resp, err, sizeof err))
    logAppend(fmt::format(
        "Controls: {}:{} bpp={} res={} fps={} audio={} (the camera restarts its stream)", dest, port,
        cfg.bpp ? std::to_string(cfg.bpp) : "unchanged",
        (cfg.resolution && *cfg.resolution) ? cfg.resolution : "unchanged",
        cfg.fps ? std::to_string(cfg.fps) : "unchanged",
        cfg.audio < 0 ? "unchanged" : (cfg.audio ? "on" : "off")));
  else
    logAppend(fmt::format("Controls: destination refused ({})", err));
}
