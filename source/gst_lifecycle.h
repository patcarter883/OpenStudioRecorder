#pragma once

#include <gst/gst.h>

// Setting a pipeline to NULL is asynchronous, and unreffing straight away lets the next pipeline of
// the same shape start before this one has released anything. The inter plugin then refuses the
// producer name it is asked to register again -
//   "Failed to prepare: An active producer already exists with name audio0_0sink"
// - the ALSA device is still held, and a camera that fails once can never come back: it retries
// 1/6 .. 6/6 and dies. Wait for the transition (bounded) before releasing.
//
// In a header rather than in main.cpp so the test suite can drive the same code path: the recovery
// path IS the feature, and a recovery path without a test that forces the failure is how this
// happened.
inline void osr_shutdown_and_release(GstElement*& element, GstClockTime timeout = 2 * GST_SECOND)
{
  if (element == nullptr)
    return;
  gst_element_set_state(element, GST_STATE_NULL);
  gst_element_get_state(element, nullptr, nullptr, timeout);
  gst_object_unref(element);
  element = nullptr;
}
