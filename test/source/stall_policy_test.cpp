#include <catch2/catch_test_macros.hpp>

#include "stall_policy.h"

// The failure these pin: a capture branch that stops delivering frames with no GStreamer error looks
// healthy to the bus, so nothing rotated the segment and the muxer wrote a track whose audio ran on
// past the last picture. The files were unreadable in the NLE after the event and had to be repaired
// by hand. The predicate below is the decision that turns that silence into a rotation.

TEST_CASE("Preview-only silence never rotates a segment")
{
  const osr::StallPolicy policy;
  // No file is being written, so a stalled preview costs nothing and restarting it would only flap.
  REQUIRE_FALSE(policy.should_restart(false, false, 600, 600));
}

TEST_CASE("Silence shorter than the stall window is tolerated")
{
  const osr::StallPolicy policy;
  REQUIRE_FALSE(policy.should_restart(true, false, 0, 60));
  REQUIRE_FALSE(policy.should_restart(true, false, 3, 60));
}

TEST_CASE("Silence at the stall window rotates the segment")
{
  const osr::StallPolicy policy;
  REQUIRE(policy.should_restart(true, false, 4, 60));
  REQUIRE(policy.should_restart(true, false, 30, 60));
}

TEST_CASE("A segment younger than the arming window is left alone")
{
  const osr::StallPolicy policy;
  // A camera takes a moment to produce its first frame after a rebuild; rotating it then would loop.
  REQUIRE_FALSE(policy.should_restart(true, false, 4, 0));
  REQUIRE_FALSE(policy.should_restart(true, false, 4, 7));
  REQUIRE(policy.should_restart(true, false, 4, 8));
}

TEST_CASE("A camera that has given up is not flagged again")
{
  const osr::StallPolicy policy;
  // Its thread has already stopped trying; a red flag and a rotation request add nothing but noise.
  REQUIRE_FALSE(policy.should_restart(true, true, 60, 60));
}
