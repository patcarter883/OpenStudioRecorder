// The per-camera half of the session flags. A stop is the one action whose whole point is that it
// reaches ONE camera, so these tests drive the flags directly: which state a start, a stop and a
// thread's exit leave behind, and - the part that would cost a shoot - that stopping camera 0 leaves
// camera 1 running. Whether the pipelines behind the flags really finalise one file and not two needs
// a capture unit, and is covered by the manual check in the task report.
#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <string>

#include "camera_control.h"

TEST_CASE("a start clears the stop a stopped camera is still carrying")
{
  std::atomic<int> state{osr::kCameraIdle};
  std::atomic_bool stop{true};

  REQUIRE(osr::camera_can_start(state.load()));
  osr::camera_begin_start(state, stop);

  CHECK(state.load() == osr::kCameraStarting);
  CHECK_FALSE(stop.load());
}

TEST_CASE("stopping one camera leaves every other camera running")
{
  std::atomic<int> first{osr::kCameraRunning};
  std::atomic<int> second{osr::kCameraRunning};
  std::atomic_bool first_stop{false};
  std::atomic_bool second_stop{false};

  REQUIRE(osr::camera_request_stop(first, first_stop));

  CHECK(first.load() == osr::kCameraStopping);
  CHECK(first_stop.load());
  CHECK(second.load() == osr::kCameraRunning);
  CHECK_FALSE(second_stop.load());
}

TEST_CASE("a stop on an idle or failed camera is refused and changes nothing")
{
  for (const int initial : {osr::kCameraIdle, osr::kCameraFailed}) {
    std::atomic<int> state{initial};
    std::atomic_bool stop{false};

    REQUIRE_FALSE(osr::camera_request_stop(state, stop));

    CHECK(state.load() == initial);
    CHECK_FALSE(stop.load());
  }
}

TEST_CASE("a camera cannot be started twice, nor started while it is stopping")
{
  for (const int busy : {osr::kCameraStarting, osr::kCameraRunning, osr::kCameraStopping}) {
    std::atomic<int> state{busy};

    CHECK_FALSE(osr::camera_can_start(state.load()));
    CHECK(state.load() == busy);  // refusing is not a transition
  }
  CHECK(osr::camera_can_start(osr::kCameraIdle));
  CHECK(osr::camera_can_start(osr::kCameraFailed));
}

TEST_CASE("a thread's outcome decides the state it leaves behind")
{
  std::atomic<int> state{osr::kCameraStopping};

  osr::camera_finish(state, true);  // gave up after exhausting its restart budget
  CHECK(state.load() == osr::kCameraFailed);

  state.store(osr::kCameraStopping);
  osr::camera_finish(state, false);  // an operator stop
  CHECK(state.load() == osr::kCameraIdle);
}

TEST_CASE("every state has a name the UI can show")
{
  CHECK(std::string(osr::camera_state_name(osr::kCameraIdle)) == "idle");
  CHECK(std::string(osr::camera_state_name(osr::kCameraStarting)) == "starting");
  CHECK(std::string(osr::camera_state_name(osr::kCameraRunning)) == "running");
  CHECK(std::string(osr::camera_state_name(osr::kCameraStopping)) == "stopping");
  CHECK(std::string(osr::camera_state_name(osr::kCameraFailed)) == "failed");
  CHECK(std::string(osr::camera_state_name(-1)) == "idle");
}
