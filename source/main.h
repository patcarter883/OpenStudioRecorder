#pragma once

#include <gst/gst.h>
#include <thread>
#include <vector>
#include <future>
#include <atomic>
#include <mutex>
#include <cstdint>
#include <string>
#include "range_declaration.h"  // osr::RangeMode: the range policy and what each leg declares
#include "camera_control.h"     // osr::CameraState: one camera's own lifecycle flags
#include "stall_policy.h"       // osr::StallPolicy: when silence from a camera forces a segment rotation
// jxs_controls.h is SELF-GUARDING: its whole body - the control client AND the image-match
// helper - sits inside an include guard and, for C++, inside extern "C". It is therefore included
// plainly here, exactly as a C consumer does, and this consumer needs no wrapper of its own. (It
// once did: the image-match section was appended after the header's closing #endif, and from C++
// those declarations then took C++ linkage while vendor/jxs/jxs_controls.c exported them unmangled.
// That placement defect is fixed in the canonical header, node/jxs_controls.h, and the vendored
// copy carries the fix; the local wrapper was removed with it.)
#include "jxs_controls.h"  // JC_GROUP_* / JC_MCAST_DEFAULT_PORT and the image-match helper

namespace osr
{

// The toolkit-neutral window the recorder drives (recorder_ui.h). main.cpp never names a toolkit
// type: the FLTK and Qt builds each supply one implementation.
class RecorderUi;

enum class Codec
{
  DNxHR,  // avenc_dnxhd -> mxfmux/.mxf
  ProRes, // avenc_prores_ks -> matroskamux/.mkv
  HTJ2K   // openjphenc (source/gst-plugin/openjphenc) -> mxfmux/.mxf; royalty-free mezzanine
};

enum class Quality
{
  Low,
  Medium,
  High
};

// What the recorder has to do about a camera's quantisation range (and what each pipeline leg then
// declares) lives in source/range_declaration.h, so the mapping can be unit-tested on its own.
// osr::RangeMode is defined there and reaches every includer of this header through the include
// above.

struct PipelineElements
{
  GstElement* pipeline;
  GstElement* source;
  GstElement* convert;
  GstElement* resample;
  GstElement* sink;
};

// How a JXS camera reaches disk. The default decodes and encodes like every other
// camera (the edit suite cannot read JPEG XS); the alternatives record the camera's
// transport stream as it arrives, or transcode it losslessly into Matroska where
// stock ffmpeg can read it. Per camera, because it describes the camera.
enum class JxsRecordMode
{
  Encode,       // decode + the operator's codec and muxer (the default path)
  Passthrough,  // the camera's own MPEG-TS, tapped before tsdemux
  ToMkv         // decode -> FFV1 in Matroska, lossless and portable
};

// How a JXS camera's stream is addressed. Multicast puts EVERY camera on one
// fixed port and separates them by GROUP ("<group_base>.<group_index>"), which is
// what IGMP snooping actually acts on; unicast keeps one port per camera as
// before. See docs/multicast-mode.md.
enum class JxsTransport
{
  Unicast,
  Multicast
};

// A JPEG XS camera on the LAN (the phone node, the Pi node). Deliberately NOT a
// GstDevice: GstDeviceMonitor cannot produce one, and synthesising one would lie to
// every consumer of the device lists. Cameras live in their own list and occupy the
// source slots AFTER the device cameras, so a slot index still identifies a camera
// for producer names, threads and the sidecar.
struct JxsCamera
{
  std::string host;       // the address its stream arrives from
  int port = 5001;        // its stream port (multicast: the shared port, 5000)
  std::string name;       // operator label (the TXT "name" when discovery found it)
  std::string api_port;   // its HTTP API port, when known
  bool audio = true;      // does this camera carry the ST 302M audio elementary stream
  JxsRecordMode mode = JxsRecordMode::Encode;
  // Multicast: the group this camera's stream is carried on ("<base>.<index>"),
  // derived, never typed. In unicast it is empty and `port` is per camera.
  JxsTransport transport = JxsTransport::Unicast;
  std::string group;
  int group_index = JC_GROUP_INDEX_DEFAULT;
};

struct Config
{
  // std::vector<GstDevice*> sources;
  std::vector<GstDevice*> video_sources;
  // Parallel to video_sources: the audio devices each source records as its own tracks. Empty for
  // a source with no audio; a JXS camera's audio comes from the camera, not from here.
  std::vector<std::vector<GstDevice*>> audio_sources;
  // The take's output names, shared by every camera: root is the session's folder plus its name,
  // labels[i] is source i's own label. A segment file is "<root>-<label>-<NNN>.<ext>" - see
  // naming.h - so all of a take's cameras land in one folder under one name.
  std::string root;
  std::vector<std::string> labels;  // Parallel to the source slots; a label, not a path

  // Per-camera override for the range conversion. An entry here wins; leaving the vector empty (or
  // shorter than the camera list) means "decide from the capture device" - see
  // range_mode_for_camera() in main.cpp.
  // Network cameras, in their own list - see JxsCamera. Source slot numbering is
  // device cameras first, then these.
  std::vector<JxsCamera> jxs_cameras;

  std::vector<RangeMode> range_modes;
  Codec codec = Codec::DNxHR;
  Quality quality = Quality::High;

  int v_width = 1920;
  int v_height = 1080;
  int v_framerate = 30;

  int a_sample_rate = 48000;
  int a_channels = 2;

  int preview_cols = 2;

  GstClockTime base_safety_margin = 5 * GST_MSECOND;
  GstClockTime capture_latency = 40 * GST_MSECOND;
  GstClockTime preview_latency = 230 * GST_MSECOND;
  GstClockTime encode_latency = 1000 * GST_MSECOND;

  GstClockTime max_buffer_time = 1000 * GST_MSECOND;

  // Restart policy for a camera that dies mid-take.
  int restart_max_attempts = 6;               // consecutive failures before giving up
  GstClockTime restart_backoff_min = 1 * GST_SECOND;
  GstClockTime restart_backoff_max = 30 * GST_SECOND;
};

// One file of a camera's take. A camera that dies and comes back writes a NEW segment rather
// than reopening the file it died on (a muxer that latched an error refuses all further work,
// including the EOS that writes the footer/index). Its container timestamps start fresh, so the
// wall-clock instant each segment really began is recorded here instead of being faked into the
// container.
struct SegmentRecord
{
  int index = 1;
  std::string file;
  std::string utc_start;
  std::string reason;   // empty for the first segment of a take
  bool closed = false;  // did the muxer manage to write its footer/index?
};

// Per-camera recording state, owned by that camera's own thread. The UI only reads the atomics.
//
// Cameras are isolated from each other: each has its own capture pipeline (producer side,
// feeding the shared preview pipeline over intersink/intersrc by producer name) and its own
// encode pipeline (consumer side: one encoder chain, one muxer, one file). A camera that dies
// therefore takes down nothing but itself and can be rebuilt in place while every other camera
// keeps recording.
struct SourceState
{
  std::atomic_bool recording{false};  // this camera is currently writing a segment
  std::atomic_bool gave_up{false};    // restart budget exhausted; no longer recording
  std::atomic<int>  segment{1};       // 1 == the first file of the take
  std::atomic<int>  restarts{0};      // successful restarts this session

  // This camera's own lifecycle, independent of the app-wide run/stop flags: one camera can be
  // stopped and started again while every other keeps recording. Values are osr::CameraState.
  std::atomic<int>  state{kCameraIdle};
  std::atomic_bool  camera_stop{false};  // operator asked for THIS camera to finish

  // The file this camera's current segment reserved, so every caller in a segment - the muxer's
  // location, the sidecar, the log - names the same file instead of reserving a new number each.
  // Guarded by file_mutex, with the segment number it belongs to.
  std::mutex  file_mutex;
  std::string file;
  int         file_segment = 0;
};

struct App
{
  RecorderUi* ui;

  GstDeviceMonitor* audio_monitor;
  GstDeviceMonitor* video_monitor;

  GstDevice* selected_video_device = nullptr;
  GstDevice* selected_audio_device = nullptr;
  GstDevice* selected_audio_device_2 = nullptr;   // the optional second device of a new source

  std::atomic_bool run = true;              // whole-application run flag
  std::atomic_bool recording = false;       // a take is open and cameras should keep running
  std::atomic_bool stop_requested = false;  // operator asked for a clean stop of everything

  // Preview is shared: every camera's producer feeds it by name, so a camera restart is picked
  // up by the preview automatically and the preview is never touched by a restart.
  GstElement* preview_pipeline = nullptr;
  std::atomic_bool preview_running = false;
  std::atomic_bool preview_eos = false;
  std::future<void> preview_thread;

  // A stop waits for every camera to finalise its file, so it runs off the UI thread.
  std::future<void> shutdown_thread;

  // One thread per camera owns that camera's two pipelines for their whole lifetime, so no two
  // threads ever touch the same pipeline pointer.
  std::vector<std::future<void>> camera_threads;

  GstClock* global_sync_clock = nullptr;

  static constexpr size_t kMaxSources = 16;
  SourceState source[kMaxSources];

  // Per-source capture accounting (fps watchdog + recording sidecar).
  // Bandwidth starvation on USB capture shows up as dropped frames that
  // in-file timestamps cannot reveal, so the app counts frames itself and
  // writes session facts (UTC start, per-clip frame counts, drop estimates,
  // degraded flag) to <clip>.json next to each recording.
  std::atomic<uint64_t> source_frame_counts[kMaxSources] = {};
  std::atomic<int64_t> source_drop_estimates[kMaxSources] = {};

  // Watchdog -> camera thread. The fps watchdog owns the decision that a branch is silent (it is
  // the only thing ticking while the camera thread blocks on its bus); the camera thread owns the
  // restart, because it owns the pipelines. A request is consumed once, by that camera's thread.
  // epoch increments on every rebuild so the watchdog starts its silence clock from the new
  // segment instead of counting a legitimate restart against the camera.
  std::atomic_bool source_restart_requested[kMaxSources] = {};
  std::atomic<int64_t> source_stall_seconds[kMaxSources] = {};
  std::atomic<uint64_t> source_epoch[kMaxSources] = {};

  // Encoder-side accounting: frames leaving each camera's encoder = its file pipeline is really
  // consuming them. The preview's per-source health indicator reads this; a counter that stops
  // moving while a take is open is the failure signal (flags alone must never show green).
  std::atomic<uint64_t> source_encode_counts[kMaxSources] = {};

  // Session lifecycle. session_active = camera threads are running (a take or a preview-only
  // session). detach_requested = the stop must NOT EOS the producer pipelines: used by the
  // preview -> record transition so the shared preview survives and the take's new producers
  // re-register under the same names.
  std::atomic_bool session_active = false;
  std::atomic_bool detach_requested = false;

  std::string session_id;
  std::string session_utc_start;
  GstClockTime session_base_time = GST_CLOCK_TIME_NONE;

  // What happened to each camera: its file segments, and any error/restart events. Guarded by a
  // mutex because the UI thread reads it while camera threads write it.
  std::mutex notes_mutex;
  std::vector<SegmentRecord> source_segments[kMaxSources];
  std::vector<std::string> source_notes[kMaxSources];

  std::atomic_bool watchdog_should_run = false;
  std::future<void> watchdog_thread;
};

// The recorder's one configuration and one application state, owned by main.cpp. The FLTK window
// edits config.codec/quality through its menu callbacks, exactly as it always has; the Qt front end
// reads the same Config.
extern Config config;
extern App app;
}
