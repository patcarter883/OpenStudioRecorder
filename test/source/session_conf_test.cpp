// session.conf v3: one `root` for the take, and each source's last field is a label rather than a
// path. A v2 file (a full path per source) must keep loading, so its file names are split into the
// old directory, which becomes the root, and the label.
#include <catch2/catch_test_macros.hpp>

#include <string>

#include "session_conf.h"

namespace
{

const char* kV2 =
    "v\t2\n"
    "codec\tdnxhr\n"
    "quality\thigh\n"
    "device\t/dev/video0\tusb-1.2.3\t/home/pat/Videos/EDA_2026/nikon\n"
    "device\t/dev/video2\t-\t/home/pat/Videos/EDA_2026/sony\n"
    "jxs\t10.0.0.7\t80\tPi\tunicast\t\t1\t5001\tencode\t1\t/home/pat/Videos/EDA_2026/pi\n";

const char* kV3 =
    "v\t3\n"
    "root\t/home/pat/Videos/EDA_2026/EDA_2026\n"
    "codec\tdnxhr\n"
    "quality\thigh\n"
    "device\t/dev/video0\tusb-1.2.3\tnikon\n"
    "jxs\t10.0.0.7\t80\tPi\tunicast\t\t1\t5001\tencode\t1\tpi\n";

}  // namespace

TEST_CASE("a v3 session carries one root and a label per source", "[session]")
{
  const osr::SessionConf conf = osr::parse_session_conf(kV3);

  REQUIRE(conf.version == 3);
  REQUIRE(conf.root == "/home/pat/Videos/EDA_2026/EDA_2026");
  REQUIRE(conf.sources.size() == 2);
  REQUIRE(conf.sources[0].label() == "nikon");
  REQUIRE(conf.sources[1].label() == "pi");
  REQUIRE(conf.codec == "dnxhr");
  REQUIRE(conf.quality == "high");

  // Saving rewrites exactly what was read: v3 is now the only version written.
  REQUIRE(osr::format_session_conf(conf) == kV3);
}

TEST_CASE("a v2 session migrates without losing a take name", "[session]")
{
  const osr::SessionConf conf = osr::parse_session_conf(kV2);

  REQUIRE(conf.version == 3);
  REQUIRE(conf.root == "/home/pat/Videos/EDA_2026/EDA_2026");
  REQUIRE(conf.sources.size() == 3);
  REQUIRE(conf.sources[0].label() == "nikon");
  REQUIRE(conf.sources[1].label() == "sony");
  REQUIRE(conf.sources[2].label() == "pi");

  // A v2 file is never written back: the next save is v3, with the root on its own line.
  const std::string written = osr::format_session_conf(conf);
  REQUIRE(written.starts_with("v\t3\n"));
  REQUIRE(written.find("root\t/home/pat/Videos/EDA_2026/EDA_2026\n") != std::string::npos);
  REQUIRE(written.find("\tpi\n") != std::string::npos);
  REQUIRE(written.find("/home/pat/Videos/EDA_2026/pi") == std::string::npos);
}
