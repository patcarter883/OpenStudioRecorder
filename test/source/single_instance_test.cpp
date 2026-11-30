// The single-instance guard: a second copy of the recorder must refuse to start, and a crashed
// instance must never leave a lock behind that blocks the next one.
//
// Two open()s of the same path in ONE process are two file descriptions, so flock() contends
// between them exactly as it would between two processes - the duplicate case is testable here
// without forking.

#include <cstdio>
#include <cstdlib>
#include <string>

#include <unistd.h>

#include <catch2/catch_test_macros.hpp>

#include "single_instance.h"

namespace {

// A private, already-removed temp path, so each case starts from "no file at all".
std::string fresh_lock_path(const char* tag)
{
  std::string path = "/tmp/osr-single-instance-" + std::to_string(::getpid()) + "-" + tag + ".lock";
  std::remove(path.c_str());
  return path;
}

}  // namespace

TEST_CASE("a second instance is refused and the holder is named", "[single-instance]")
{
  const std::string path = fresh_lock_path("busy");

  const int first = osr::acquire_single_instance_lock(path.c_str(), nullptr);
  REQUIRE(first >= 0);

  long holder = 0;
  const int second = osr::acquire_single_instance_lock(path.c_str(), &holder);
  CHECK(second == osr::kSingleInstanceBusy);
  CHECK(holder == static_cast<long>(::getpid()));

  // The refused attempt must not have stolen the lock: releasing "second" is a no-op on a bad
  // handle, and the first still owns it.
  osr::release_single_instance_lock(second);
  CHECK(osr::acquire_single_instance_lock(path.c_str(), nullptr) == osr::kSingleInstanceBusy);

  osr::release_single_instance_lock(first);
  std::remove(path.c_str());
}

TEST_CASE("releasing the lock lets the next instance in", "[single-instance]")
{
  const std::string path = fresh_lock_path("release");

  const int first = osr::acquire_single_instance_lock(path.c_str(), nullptr);
  REQUIRE(first >= 0);
  osr::release_single_instance_lock(first);

  const int second = osr::acquire_single_instance_lock(path.c_str(), nullptr);
  CHECK(second >= 0);
  osr::release_single_instance_lock(second);

  std::remove(path.c_str());
}

TEST_CASE("a leftover lock FILE from a crash does not block a start", "[single-instance]")
{
  // Simulate a SIGKILLed instance: the file exists and still names a dead pid, but no process
  // holds the flock. If the guard ever switches to "file exists => busy", this fails.
  const std::string path = fresh_lock_path("stale");
  {
    FILE* f = std::fopen(path.c_str(), "w");
    REQUIRE(f != nullptr);
    std::fputs("999999\n", f);
    std::fclose(f);
  }

  long holder = 0;
  const int acquired = osr::acquire_single_instance_lock(path.c_str(), &holder);
  CHECK(acquired >= 0);
  osr::release_single_instance_lock(acquired);

  std::remove(path.c_str());
}

TEST_CASE("an unusable path degrades to no lock rather than blocking the app", "[single-instance]")
{
  // A missing directory is what a session without XDG_RUNTIME_DIR looks like. The recorder must
  // still start: losing a take to a lock problem is worse than running unguarded.
  const std::string path = "/nonexistent-osr-dir-" + std::to_string(::getpid()) + "/x.lock";
  CHECK(osr::acquire_single_instance_lock(path.c_str(), nullptr) == osr::kSingleInstanceNoLock);
}
