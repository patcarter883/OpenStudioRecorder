#include <catch2/catch_test_macros.hpp>

#include <gst/gst.h>

#include <string>

#include "gst_lifecycle.h"

// A camera's recovery path REBUILDS its producer pipeline under the same inter producer name. That is
// the resilience feature, and it used to be broken: teardown is asynchronous, the old producer was
// still registered, and the rebuilt pipeline could never reach PLAYING -
//   "Failed to prepare: An active producer already exists with name audio0_0sink"
// which left that camera dead for the rest of the take (108 times in one day of capture work).
//
// These tests drive the same helper main.cpp uses, so removing the bounded wait fails the gate rather
// than the shoot.

namespace {

GstElement* make_producer(const std::string& producer_name, const std::string& element_name)
{
  const std::string desc =
      "audiotestsrc is-live=true num-buffers=60 ! audioconvert ! "
      "audio/x-raw,format=F32LE,rate=48000,channels=2 ! "
      "intersink name=" + element_name + " producer-name=" + producer_name;
  GError* error = nullptr;
  GstElement* pipeline = gst_parse_launch(desc.c_str(), &error);
  if (error != nullptr) {
    g_error_free(error);
    return nullptr;
  }
  return pipeline;
}

// true when the pipeline reached PLAYING (or was already there) within the timeout
bool reaches_playing(GstElement* pipeline, GstClockTime timeout = 3 * GST_SECOND)
{
  if (pipeline == nullptr)
    return false;
  const GstStateChangeReturn ret = gst_element_set_state(pipeline, GST_STATE_PLAYING);
  if (ret == GST_STATE_CHANGE_FAILURE)
    return false;
  GstState state = GST_STATE_VOID_PENDING;
  return gst_element_get_state(pipeline, &state, nullptr, timeout) != GST_STATE_CHANGE_FAILURE
         && state == GST_STATE_PLAYING;
}

}  // namespace

TEST_CASE("a producer name can be reused after a bounded teardown", "[lifecycle]")
{
  gst_init(nullptr, nullptr);

  const std::string producer = "audio0_0sink";

  GstElement* first = make_producer(producer, "intersink_a0_0");
  REQUIRE(first != nullptr);
  REQUIRE(reaches_playing(first));

  // The recorder's own teardown: NULL, wait for the transition, release.
  osr_shutdown_and_release(first);
  REQUIRE(first == nullptr);

  // A rebuild under the SAME name is what a camera restart does. It must start.
  GstElement* second = make_producer(producer, "intersink_a0_0");
  REQUIRE(second != nullptr);
  INFO("a rebuilt producer under the same name must reach PLAYING");
  REQUIRE(reaches_playing(second));
  osr_shutdown_and_release(second);
}

TEST_CASE("a released pipeline is really in NULL, not merely unref'd", "[lifecycle]")
{
  gst_init(nullptr, nullptr);

  GstElement* pipeline = make_producer("audio1_1sink", "intersink_a1_1");
  REQUIRE(pipeline != nullptr);
  REQUIRE(reaches_playing(pipeline));

  // Keep our own reference in a SEPARATE variable: the helper nulls the pointer it is given.
  GstElement* held = GST_ELEMENT(gst_object_ref(pipeline));
  osr_shutdown_and_release(pipeline);
  REQUIRE(pipeline == nullptr);

  GstState state = GST_STATE_VOID_PENDING;
  gst_element_get_state(held, &state, nullptr, GST_SECOND);
  REQUIRE(state == GST_STATE_NULL);
  gst_object_unref(held);
}
