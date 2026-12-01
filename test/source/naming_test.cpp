// The take's file names: "<root>-<label>-<NNN>.<ext>", assigned by creating the file, so two
// cameras that race for a number can never be handed the same one.
#include <catch2/catch_test_macros.hpp>

#include <cstdlib>
#include <filesystem>
#include <string>
#include <system_error>

#include "naming.h"

namespace
{

// A directory of this test's own, so the numbers it sees are the ones it created.
struct TempDir
{
  std::filesystem::path path;

  TempDir()
  {
    std::string pattern = (std::filesystem::temp_directory_path() / "osr-naming-XXXXXX").string();
    path = mkdtemp(pattern.data());
  }

  ~TempDir()
  {
    std::error_code ec;
    std::filesystem::remove_all(path, ec);
  }

  std::string operator()(const std::string& name) const { return (path / name).string(); }
};

}  // namespace

TEST_CASE("a label becomes a portable file-name fragment", "[naming]")
{
  REQUIRE(osr::sanitise_label("Front Left! (A)") == "front-left-a");
  REQUIRE(osr::sanitise_label("JXS 10.0.0.2") == "jxs-10-0-0-2");
  REQUIRE(osr::sanitise_label("  ") == "cam");
  REQUIRE(osr::numbered_path("take-front", 2, ".mxf") == "take-front-002.mxf");
}

TEST_CASE("reserved numbers go up so a restart never lands on the same file", "[naming]")
{
  TempDir dir;

  const std::string first = osr::reserve_path(dir("take-cam"), ".mxf");
  const std::string second = osr::reserve_path(dir("take-cam"), ".mxf");

  REQUIRE(std::filesystem::path(first).filename() == "take-cam-001.mxf");
  REQUIRE(std::filesystem::path(second).filename() == "take-cam-002.mxf");
  // The reservation IS the file the muxer will open, so a crash leaves a name nobody reuses.
  REQUIRE(std::filesystem::exists(first));
}

TEST_CASE("a name already taken by something else is never reused", "[naming]")
{
  TempDir dir;
  const std::string outside = dir("outside.mxf");
  std::error_code ec;
  std::filesystem::create_symlink(outside, dir("take-cam-001.mxf"), ec);
  REQUIRE_FALSE(ec);

  const std::string chosen = osr::reserve_path(dir("take-cam"), ".mxf");

  REQUIRE(std::filesystem::path(chosen).filename() == "take-cam-002.mxf");
  // Nothing was opened through the link: the reservation must not truncate what is there.
  REQUIRE_FALSE(std::filesystem::exists(outside));
}
