# Parent project does not export its library target, so this CML implicitly
# depends on being added from it, i.e. the testing is done only from the build
# tree and is not feasible from an install location

project(OpenStudioRecorderTests LANGUAGES C CXX)

# ---- Dependencies ----

find_package(Catch2 REQUIRED)
include(Catch)

# ---- Tests ----

add_executable(OpenStudioRecorder_test
    source/OpenStudioRecorder_test.cpp
    source/jxs_range_declaration_test.cpp
    source/audio_routing_test.cpp
    source/naming_test.cpp
    source/session_conf_test.cpp
    source/pipeline_reuse_test.cpp
    source/camera_control_test.cpp
    source/control_api_test.cpp
    source/stall_policy_test.cpp
    source/single_instance_test.cpp)
target_link_libraries(
    OpenStudioRecorder_test PRIVATE
    OpenStudioRecorder_lib
    Catch2::Catch2WithMain
    # The lifecycle tests build real GStreamer pipelines (no device, no muxer): the lib links
    # GStreamer PRIVATE, so the include dirs and symbols have to be named here too.
    PkgConfig::gstreamer
    PkgConfig::gstreamer-app
)
target_compile_features(OpenStudioRecorder_test PRIVATE cxx_std_20)
target_include_directories(
    OpenStudioRecorder_test PRIVATE
    ${PROJECT_SOURCE_DIR}/../source)

catch_discover_tests(OpenStudioRecorder_test)

# The Qt shell with no display: builds the window, feeds it a synthetic RecorderStatus and asserts
# what the operator would see. Only exists in a Qt build; the FLTK gate is untouched and stays 38.
if(OSR_UI_QT)
    add_executable(qt_ui_smoke
        ${PROJECT_SOURCE_DIR}/../source/ui-qt/qt_ui_smoke.cpp)
    target_link_libraries(qt_ui_smoke PRIVATE OpenStudioRecorder_ui_qt)
    target_compile_features(qt_ui_smoke PRIVATE cxx_std_20)
    add_test(NAME qt-ui-smoke COMMAND qt_ui_smoke)
    set_tests_properties(qt-ui-smoke PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endif()

# The JPEG XS range declaration, driven through the recorder's own probe glue over the VENDORED
# parser. Hand-built MPEG-TS wire bytes (both carriage points) - no muxer, no GStreamer, no device.
add_executable(jxs_ts_colour_test
    tools/jxs_ts_colour_test.c
    ${PROJECT_SOURCE_DIR}/../source/jxs_range_probe.c
    ${PROJECT_SOURCE_DIR}/../vendor/jxs/jxs_ts.c
    ${PROJECT_SOURCE_DIR}/../vendor/jxs/s302m.c)
target_include_directories(jxs_ts_colour_test PRIVATE
    ${PROJECT_SOURCE_DIR}/../source
    ${PROJECT_SOURCE_DIR}/../vendor/jxs)
target_compile_options(jxs_ts_colour_test PRIVATE -Wall -Wextra)
add_test(NAME jxs-ts-colour COMMAND jxs_ts_colour_test)
# The vendored units are C11 (see the main CMakeLists); pin it for the same reason.
set_target_properties(jxs_ts_colour_test PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON)

# Field check (not a test): feed a captured .ts through the probe and print what it declares. Used
# to check a capture on disk against what the node signed, without OBS and without a camera.
add_executable(jxs_range_probe_capture
    tools/jxs_range_probe_capture.c
    ${PROJECT_SOURCE_DIR}/../source/jxs_range_probe.c
    ${PROJECT_SOURCE_DIR}/../vendor/jxs/jxs_ts.c
    ${PROJECT_SOURCE_DIR}/../vendor/jxs/s302m.c)
target_include_directories(jxs_range_probe_capture PRIVATE
    ${PROJECT_SOURCE_DIR}/../source
    ${PROJECT_SOURCE_DIR}/../vendor/jxs)
target_compile_options(jxs_range_probe_capture PRIVATE -Wall -Wextra)

# The vendored parser must stay byte-identical to the copy it came from: one definition per
# constant. Fails the test if a vendored file drifts.
add_test(NAME vendored-jxs-hash
    COMMAND ${CMAKE_COMMAND}
        -DVENDOR_JXS_DIR=${PROJECT_SOURCE_DIR}/../vendor/jxs
        -P ${CMAKE_CURRENT_SOURCE_DIR}/vendored_jxs_hash.cmake)

# ---- End-of-file commands ----

add_folders(Test)
