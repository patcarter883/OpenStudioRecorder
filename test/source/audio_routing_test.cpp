// Regression test for the per-source audio routing (source/audio_routing.h): the session file's
// audio field and the per-device branch names/chains a pipeline is built from.
//
// The point of these cases is the move from ONE audio device per source to a list: a source with
// two devices must name two intersinks, two intersrcs and two mux branches, and a session that
// recorded two must round-trip as two while a v1 session (one identity, no '|') still loads.
#include <catch2/catch_test_macros.hpp>

#include <string>
#include <vector>

#include "audio_routing.h"

namespace
{

size_t count_of(const std::string& haystack, const std::string& needle)
{
  size_t count = 0;
  for (size_t at = haystack.find(needle); at != std::string::npos; at = haystack.find(needle, at + 1))
    ++count;
  return count;
}

std::vector<std::string> split_tabs(const std::string& line)
{
  std::vector<std::string> fields;
  size_t start = 0;
  while (true)
  {
    const size_t tab = line.find('\t', start);
    fields.push_back(line.substr(start, tab == std::string::npos ? std::string::npos : tab - start));
    if (tab == std::string::npos)
      break;
    start = tab + 1;
  }
  return fields;
}

// What main.cpp builds for one source: its capture branches, its preview branches and its record
// branches. Kept here so the assertions run over the same text the pipelines are made of.
struct SourceChain
{
  std::string producer;
  std::string preview;
  std::string record;

  static SourceChain for_devices(size_t i, const std::vector<std::string>& elements)
  {
    SourceChain chain;
    for (size_t k = 0; k < elements.size(); ++k)
    {
      chain.producer += osr::audio_producer_chain(i, k, elements[k], kIpcCaps, kBufferTime);
      chain.preview += osr::audio_preview_branch(i, k, kIpcCaps, kBufferTime);
      chain.record += osr::audio_record_branch(i, k, kIpcCaps, kPcmCaps, kBufferTime);
    }
    return chain;
  }

  static constexpr uint64_t kBufferTime = 1000000000;
  static inline const std::string kIpcCaps = "audio/x-raw, format=F32LE, channels=2, rate=48000";
  static inline const std::string kPcmCaps = "audio/x-raw,format=S24LE";
};

}  // namespace

TEST_CASE("A v2 device line round-trips two audio devices", "[session][audio]")
{
  osr::SessionDeviceLine written;
  written.node = "/dev/video0";
  written.audio = {"/org/freedesktop/PipeWire/source/usb-hdmi", "H1-Zoom"};
  written.filename = "cam0";

  const std::string line = osr::session_device_line(written);
  REQUIRE(line == "device\t/dev/video0\t/org/freedesktop/PipeWire/source/usb-hdmi|H1-Zoom\tcam0");

  osr::SessionDeviceLine read;
  REQUIRE(osr::parse_session_device_line(split_tabs(line), read));
  REQUIRE(read.node == written.node);
  REQUIRE(read.filename == written.filename);
  REQUIRE(read.audio == written.audio);
  REQUIRE(read.audio.size() == 2);
}

TEST_CASE("A source with no audio writes '-' and loads as an empty list", "[session][audio]")
{
  osr::SessionDeviceLine written;
  written.node = "/dev/video2";
  written.filename = "cam1";
  REQUIRE(osr::join_audio_identities({}) == std::string("-"));

  const std::vector<std::string> fields = {"device", "/dev/video2", "-", "cam1"};
  osr::SessionDeviceLine read;
  REQUIRE(osr::parse_session_device_line(fields, read));
  REQUIRE(read.audio.empty());
  REQUIRE(osr::join_audio_identities(written.audio) == std::string("-"));
}

TEST_CASE("A v1 device line loads as one audio device", "[session][audio]")
{
  // v1: one identity, no '|'.
  const std::vector<std::string> fields = {"device", "/dev/video0", "usb-hdmi", "cam0"};
  osr::SessionDeviceLine read;
  REQUIRE(osr::parse_session_device_line(fields, read));
  REQUIRE(read.audio.size() == 1);
  REQUIRE(read.audio.front() == "usb-hdmi");
}

TEST_CASE("The audio field is only parsed for a device line", "[session][audio]")
{
  osr::SessionDeviceLine read;
  REQUIRE_FALSE(osr::parse_session_device_line({"jxs", "10.0.0.2"}, read));
  REQUIRE_FALSE(osr::parse_session_device_line({"device", "/dev/video0", "-"}, read));
}

TEST_CASE("A source has audio for 1 or 2 openable devices and not for 0", "[audio][source]")
{
  REQUIRE_FALSE(osr::source_has_audio_element({}));
  REQUIRE(osr::source_has_audio_element({"pipewiresrc do-timestamp=true target-object=a"}));
  REQUIRE(osr::source_has_audio_element({"pipewiresrc target-object=a", "alsasrc device=hw:1,0"}));
  // A device no known element can open contributes nothing on its own.
  REQUIRE_FALSE(osr::source_has_audio_element({""}));
  REQUIRE(osr::source_has_audio_element({"", "alsasrc device=hw:1,0"}));
}

TEST_CASE("Two devices build two intersinks, two intersrcs and two mux branches", "[audio][pipeline]")
{
  const SourceChain two = SourceChain::for_devices(0, {"pipewiresrc target-object=hdmi",
                                                       "pipewiresrc target-object=h1"});
  REQUIRE(count_of(two.producer, "intersink name=intersink_a") == 2);
  REQUIRE(count_of(two.producer, "producer-name=audio0_0sink") == 1);
  REQUIRE(count_of(two.producer, "producer-name=audio0_1sink") == 1);
  REQUIRE(count_of(two.preview, "intersrc name=intersrc_a") == 2);
  REQUIRE(count_of(two.preview, "mix.") == 2);
  REQUIRE(count_of(two.record, "intersrc name=intersrc_a") == 2);
  REQUIRE(count_of(two.record, "mux.") == 2);
  REQUIRE(two.producer.find("intersink name=intersink_a0_0 ") != std::string::npos);
  REQUIRE(two.producer.find("intersink name=intersink_a0_1 ") != std::string::npos);
}

TEST_CASE("One device builds the single branch it built before, under an indexed name", "[audio][pipeline]")
{
  const SourceChain one = SourceChain::for_devices(3, {"alsasrc device=hw:1,0"});
  REQUIRE(count_of(one.producer, "intersink name=intersink_a") == 1);
  REQUIRE(count_of(one.preview, "intersrc name=intersrc_a") == 1);
  REQUIRE(count_of(one.record, "mux.") == 1);
  REQUIRE(one.producer.find("intersink name=intersink_a3_0 producer-name=audio3_0sink") !=
          std::string::npos);
  // The element chain itself is unchanged for N=1.
  REQUIRE(one.record.find("audioconvert ! audioresample ! audio/x-raw,format=S24LE ! "
                          "queue max-size-buffers=3 ! mux.") != std::string::npos);
}

TEST_CASE("No devices build no audio branch at all", "[audio][pipeline]")
{
  const SourceChain none = SourceChain::for_devices(0, {});
  REQUIRE(none.producer.empty());
  REQUIRE(none.preview.empty());
  REQUIRE(none.record.empty());
}
