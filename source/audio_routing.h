#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

// The audio routing of a device source, in the parts that are decided from text alone: how the
// session file records a source's list of audio devices, and the names and chains of the per-device
// branches every pipeline builds. Kept here rather than in main.cpp so the gate can pin them
// without a GstDevice, a monitor or a pipeline.
namespace osr
{

// session.conf: v2 carries a source's audio devices in one field, '|'-separated, and '-' when the
// source has no audio. A v1 file has a single identity and no '|', so it loads as a one-element
// list - see split_audio_identities().
//
// v3 (see session_conf.h) adds the take's `root` line and makes each source's file field a label;
// v1 and v2 still load, so this number only ever goes up.
constexpr int kSessionVersion = 3;
constexpr char kNoAudioField = '-';

inline std::string join_audio_identities(const std::vector<std::string>& identities)
{
  std::string field;
  for (const std::string& identity : identities)
  {
    if (identity.empty())
      continue;  // a device that has no identity contributes no track to the file
    field += field.empty() ? "" : "|";
    field += identity;
  }
  return field.empty() ? std::string(1, kNoAudioField) : field;
}

inline std::vector<std::string> split_audio_identities(const std::string& field)
{
  std::vector<std::string> identities;
  if (field.empty() || (field.size() == 1 && field[0] == kNoAudioField))
    return identities;
  size_t start = 0;
  while (start <= field.size())
  {
    const size_t bar = field.find('|', start);
    const std::string identity =
        field.substr(start, bar == std::string::npos ? std::string::npos : bar - start);
    if (!identity.empty())
      identities.push_back(identity);
    if (bar == std::string::npos)
      break;
    start = bar + 1;
  }
  return identities;
}

// One `device` line of the session file. The filename stays the last field in both versions, so a
// v1 parser and this one agree on the field count.
struct SessionDeviceLine
{
  std::string node;                 // the capture node that identifies the video unit
  std::vector<std::string> audio;   // audio device identities; empty means "no audio"
  std::string filename;
};

inline std::string session_device_line(const SessionDeviceLine& line)
{
  return "device\t" + line.node + "\t" + join_audio_identities(line.audio) + "\t" + line.filename;
}

inline bool parse_session_device_line(const std::vector<std::string>& fields, SessionDeviceLine& out)
{
  if (fields.size() < 4 || fields[0] != "device")
    return false;
  out.node = fields[1];
  out.audio = split_audio_identities(fields[2]);
  out.filename = fields[3];
  return true;
}

// A source records audio when at least one of its devices has an element that can open it. A device
// no known element can open must not count: the preview mixer and the encode leg would then wait
// for a producer that never appears, and an audiomixer with no input never prerolls.
inline bool source_has_audio_element(const std::vector<std::string>& elements)
{
  for (const std::string& element : elements)
  {
    if (!element.empty())
      return true;
  }
  return false;
}

// Element names. One intersink/intersrc per (source, device), because a pipeline with two audio
// devices for one source cannot name both branches "intersink_a".
inline std::string audio_producer_name(size_t i, size_t k)
{
  return "audio" + std::to_string(i) + "_" + std::to_string(k) + "sink";
}

inline std::string audio_intersink_name(size_t i, size_t k)
{
  return "intersink_a" + std::to_string(i) + "_" + std::to_string(k);
}

inline std::string audio_intersrc_name(size_t i, size_t k)
{
  return "intersrc_a" + std::to_string(i) + "_" + std::to_string(k);
}

// The capture branch of one audio device: the device's own source element converted to the IPC
// contract, then out over its own intersink. N=1 is today's chain with an indexed name.
//
// This queue is the boundary between the device and the inter hop, and it is LEAKY DOWNSTREAM on
// purpose. If the consumer side (the mux, or the preview mixer) runs slower than the device, a
// blocking queue here back-pressures the capture pipeline and takes the video leg down with it - a
// whole take stalls because one audio branch is late. Leaking drops the oldest audio at this
// boundary instead, so the camera keeps delivering: one track loses buffers (visible as a short
// track in the sidecar) rather than the take ending. A device whose clock does not follow the
// pipeline is exactly the case that would otherwise block here forever.
inline std::string audio_producer_chain(size_t i, size_t k, const std::string& element,
                                        const std::string& ipc_caps, uint64_t max_buffer_time)
{
  return element + " ! audioconvert ! audioresample ! " + ipc_caps +
         " ! queue leaky=downstream max-size-time=" + std::to_string(max_buffer_time) +
         " ! intersink name=" +
         audio_intersink_name(i, k) + " producer-name=" + audio_producer_name(i, k) + "  ";
}

// The preview branch: summed into the mixer. Summing is a preview-only concern; every recorded
// track stays separate.
inline std::string audio_preview_branch(size_t i, size_t k, const std::string& ipc_caps,
                                        uint64_t max_buffer_time)
{
  return "intersrc name=" + audio_intersrc_name(i, k) +
         " producer-name=" + audio_producer_name(i, k) + " ! " + ipc_caps +
         " ! queue max-size-time=" + std::to_string(max_buffer_time) + " ! mix. ";
}

// The record branch: its own BWF track at the muxer's request pad. mxfmux's audio pad is
// bwf_audio_sink_%u, so N branches give N separate tracks in the one file.
inline std::string audio_record_branch(size_t i, size_t k, const std::string& ipc_caps,
                                       const std::string& pcm_caps, uint64_t max_buffer_time)
{
  return "intersrc name=" + audio_intersrc_name(i, k) +
         " producer-name=" + audio_producer_name(i, k) + " ! " + ipc_caps +
         " ! queue max-size-time=" + std::to_string(max_buffer_time) +
         " ! audioconvert ! audioresample ! " + pcm_caps +
         " ! queue max-size-buffers=3 ! mux. ";
}

}  // namespace osr
