cmake_minimum_required(VERSION 3.14)
list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(cmake/prelude.cmake)

project(
    OpenStudioRecorder
    VERSION 0.1.0
    DESCRIPTION "Short description"
    HOMEPAGE_URL "https://example.com/"
    # C as well as CXX: the vendored discovery/controls translation units are C, as they
    # are in the plugin repo. With only CXX enabled CMake drops a .c file from the target
    # without an error - the link then fails on symbols nothing compiled.
    LANGUAGES C CXX
)

include(cmake/project-is-top-level.cmake)
include(cmake/variables.cmake)

IF (WIN32)
    add_compile_definitions(WIN32 WIN32_LEAN_AND_MEAN)
    find_package(GStreamer REQUIRED)
    find_package (Threads)

ELSE()
    find_package(PkgConfig REQUIRED)
    pkg_search_module(gstreamer REQUIRED IMPORTED_TARGET gstreamer-1.0>=1.4)
    pkg_search_module(gstreamer-net REQUIRED IMPORTED_TARGET gstreamer-net-1.0>=1.4)
    pkg_search_module(gstreamer-sdp REQUIRED IMPORTED_TARGET gstreamer-sdp-1.0>=1.4)
    pkg_search_module(gstreamer-rtp REQUIRED IMPORTED_TARGET gstreamer-rtp-1.0>=1.4)
    pkg_search_module(gstreamer-app REQUIRED IMPORTED_TARGET gstreamer-app-1.0>=1.4)
    pkg_search_module(gstreamer-video REQUIRED IMPORTED_TARGET gstreamer-video-1.0>=1.4)
    # GSocket (gio): the JXS multicast receive-socket fix injects a pre-built
    # GSocket into udpsrc (g_socket_new_from_fd); gstreamer-1.0 does not pull
    # gio into the exe's link line.
    pkg_search_module(gio REQUIRED IMPORTED_TARGET gio-2.0)
ENDIF()

find_package(NDI)
find_package(FLTK CONFIG REQUIRED)
# The control API's socket layer only: request handling is ours and is tested without this.
find_package(httplib CONFIG REQUIRED)

# ---- The Qt 6 console (optional) ----
# OFF is the shipped FLTK build, and with it nothing below runs: the gate is the same 38 tests.
# ON adds source/ui-qt/ as a separate front end. Qt comes from the SYSTEM (find_package), never
# from vcpkg: the manifest is the FLTK app's dependency set, and adding Qt to it would rebuild the
# world for an option that defaults to off.
#
# It is a separate executable rather than a swapped translation unit in OpenStudioRecorder_exe
# because main.cpp is not toolkit-free: it calls Fl::awake/Fl::lock/Fl::run and writes FLTK widgets
# directly, so it cannot be compiled into a Qt binary. Moving the recorder core behind
# control::Backend is the refactor that will let one main serve both - see the report.
option(OSR_UI_QT "Build the Qt 6 console front end (foundation)" OFF)

# ---- Declare library ----

add_library(
    OpenStudioRecorder_lib OBJECT
    source/lib.cpp
    # The take's file names, in the lib so the gate can pin them without a camera or a pipeline.
    source/naming.cpp
    # The per-camera control flags, in the lib for the same reason: a stop's reach is testable
    # without a device.
    source/camera_control.cpp
    # The control API's request handler, in the lib so the gate drives every endpoint through a
    # stub backend - no socket, no pipeline, no window.
    source/control_api.cpp
)

target_include_directories(
    OpenStudioRecorder_lib ${warning_guard}
    PUBLIC
    "\$<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/source>"
)

target_compile_features(OpenStudioRecorder_lib PUBLIC cxx_std_20)

find_package(fmt REQUIRED)
target_link_libraries(OpenStudioRecorder_lib PRIVATE fmt::fmt)

# ---- Declare executable ----

add_executable(OpenStudioRecorder_exe WIN32
    source/main.cpp
    # The two entry points and the FLTK window behind osr::RecorderUi. main.cpp is toolkit-free now:
    # these files are the only place the shipped build names an FLTK type.
    source/fltk_main.cpp
    source/fltk_recorder_ui.cpp
    source/fltk_jxs_panes.cpp
    # The localhost control API's listener. The handler it calls lives in the lib; only this file
    # needs the HTTP library.
    source/control_server.cpp
    source/UserInterface.cxx
    # The recorder's glue onto the vendored JPEG XS demux (plain C).
    source/jxs_range_probe.c
    # Vendored verbatim from the OBS plugin (src/mdns/VENDORED.md): the camera
    # discovery parser and the control-API client. The stack's rule is one parser,
    # never a third - the discovery code is the encoder's own, compiled as C++.
    vendor/jxs/jxs_discovery.cpp
    vendor/jxs/jxs_controls.c
    # Vendored verbatim from obs-jxs-camera (vendor/jxs/VENDORED.md), which is where the
    # JPEG XS stream's colour/range parsing lives: the PMT JXS_video_descriptor and the
    # per-frame jxes box. Copied rather than re-implemented - one definition per constant -
    # and pinned by a sha256 test (test/vendored_jxs_hash.cmake).
    vendor/jxs/jxs_ts.c
    vendor/jxs/s302m.c
    vendor/jxs/mdns/bridge/mdns.cpp
    vendor/jxs/mdns/bridge/discovery.cpp)
add_executable(OpenStudioRecorder::exe ALIAS OpenStudioRecorder_exe)

# The vendored JPEG XS units are C11 (jxs_ts.c uses _Atomic for its counters), exactly as they are
# compiled in the plugin repo - which sets C_STANDARD 11 for the same files. Pinning it here means a
# compiler whose default C dialect is older cannot silently reject the vendored copy.
set_target_properties(OpenStudioRecorder_exe PROPERTIES
    C_STANDARD 11 C_STANDARD_REQUIRED ON)

set_property(TARGET OpenStudioRecorder_exe PROPERTY OUTPUT_NAME OpenStudioRecorder)

target_compile_features(OpenStudioRecorder_exe PRIVATE cxx_std_20)

target_link_libraries(OpenStudioRecorder_exe PRIVATE OpenStudioRecorder_lib fmt::fmt fltk fltk_gl fltk_forms fltk_images httplib::httplib)

target_include_directories(OpenStudioRecorder_exe PUBLIC ${FLTK_INCLUDE_DIRS})
target_include_directories(OpenStudioRecorder_exe PUBLIC ${GSTREAMER_INCLUDE_DIRS})
target_include_directories(OpenStudioRecorder_exe PRIVATE ${NDI_INCLUDE_DIRS})
# vendor/jxs for the C shims; vendor/jxs/mdns so the vendored TUs' "bridge/..."
# includes resolve exactly as they do in the plugin repo.
target_include_directories(OpenStudioRecorder_exe PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/vendor/jxs
    ${CMAKE_CURRENT_SOURCE_DIR}/vendor/jxs/mdns)

IF (WIN32)
    target_link_libraries(OpenStudioRecorder_exe PRIVATE ${GSTREAMER_LIBRARIES})
    target_link_libraries(OpenStudioRecorder_exe PRIVATE Threads::Threads)
ELSE()
    target_link_libraries(OpenStudioRecorder_exe PRIVATE
    PkgConfig::gstreamer
    PkgConfig::gstreamer-net
    PkgConfig::gstreamer-sdp
    PkgConfig::gstreamer-rtp
    PkgConfig::gstreamer-app
    PkgConfig::gstreamer-video
    PkgConfig::gio)
ENDIF()

# ---- The Qt console front end ----

if(OSR_UI_QT)
    find_package(Qt6 COMPONENTS Widgets REQUIRED)

    # The shell and its two pane extension points. Every file a pane owner needs is here and only
    # here: configure_panes.* and live_panes.* are the whole surface they touch.
    add_library(
        OpenStudioRecorder_ui_qt STATIC
        source/ui-qt/qt_user_interface.cpp
        source/ui-qt/qt_user_interface.h
        source/ui-qt/log_sink.cpp
        source/ui-qt/log_sink.h
        source/ui-qt/configure_panes.cpp
        source/ui-qt/configure_panes.h
        source/ui-qt/live_panes.cpp
        source/ui-qt/live_panes.h)

    target_include_directories(
        OpenStudioRecorder_ui_qt PUBLIC
        "${PROJECT_SOURCE_DIR}/source"
        # main.h (osr::Config) pulls FLTK and GStreamer headers. They are HEADERS only here: the Qt
        # target never links FLTK, it just has to be able to include the recorder's own definitions.
        ${FLTK_INCLUDE_DIRS}
        ${GSTREAMER_INCLUDE_DIRS})

    target_compile_features(OpenStudioRecorder_ui_qt PUBLIC cxx_std_20)
    # Only this target's translation units define the Qt build's logAppend; main.cpp's definition is
    # in the FLTK executable and the two never meet.
    target_compile_definitions(OpenStudioRecorder_ui_qt PRIVATE OSR_UI_QT_BUILD=1)
    target_link_libraries(OpenStudioRecorder_ui_qt PUBLIC Qt6::Widgets fmt::fmt)
    # The theme is a compiled-in resource (:/theme.qss), so the binary does not depend on where the
    # source tree lives.
    set_target_properties(OpenStudioRecorder_ui_qt PROPERTIES AUTOMOC ON)
    qt_add_resources(
        OpenStudioRecorder_ui_qt "osr_theme"
        PREFIX "/"
        BASE "${CMAKE_CURRENT_SOURCE_DIR}/source/ui-qt"
        FILES source/ui-qt/theme.qss)

    # A runnable shell. Until the recorder core is behind control::Backend this binary carries an
    # honest "not wired" backend: it shows the real layout and refuses every action with a reason.
    add_executable(OpenStudioRecorder_qtui WIN32 source/ui-qt/qt_main.cpp)
    set_property(TARGET OpenStudioRecorder_qtui PROPERTY OUTPUT_NAME "OpenStudioRecorder-qtui")
    target_compile_features(OpenStudioRecorder_qtui PRIVATE cxx_std_20)
    target_link_libraries(OpenStudioRecorder_qtui PRIVATE OpenStudioRecorder_ui_qt Qt6::Widgets)

    add_custom_target(
        run-qtui
        COMMAND OpenStudioRecorder_qtui
        VERBATIM)
    add_dependencies(run-qtui OpenStudioRecorder_qtui)
endif()

# ---- HTJ2K encoder plugin ----
# No released GStreamer plugin encodes HTJ2K (JPEG 2000 Part 15): openjpegenc is classic JPEG 2000
# and OpenJPEG cannot write the HT block coder. The app ships its own element, loaded from
# <exe dir>/gst-plugins - the same directory the patched mxfmux deploys into.
#
# This builds on BOTH platforms. The app is distributed as a Windows package as well as running on
# the Linux rig, so a codec offered on one only would be a partial product. OpenJPH therefore comes
# from vcpkg (BSD-2, pinned by the manifest) rather than the host, which keeps the codec identical
# across the two packages instead of tracking whatever the build machine happens to have.
find_package(openjph CONFIG REQUIRED)
if(TARGET openjph::openjph)
  set(OSR_OPENJPH_TARGET openjph::openjph)
else()
  set(OSR_OPENJPH_TARGET openjph)
endif()

add_library(gstopenjph MODULE source/gst-plugin/openjphenc/gstopenjphenc.cpp)
target_compile_features(gstopenjph PRIVATE cxx_std_17)
target_link_libraries(gstopenjph PRIVATE ${OSR_OPENJPH_TARGET})
if(WIN32)
  target_include_directories(gstopenjph PRIVATE ${GSTREAMER_INCLUDE_DIRS})
  target_link_libraries(gstopenjph PRIVATE ${GSTREAMER_LIBRARIES})
else()
  find_package(PkgConfig REQUIRED)
  pkg_check_modules(
      OSR_PLUGIN_GST REQUIRED IMPORTED_TARGET
      gstreamer-1.0
      gstreamer-base-1.0
      gstreamer-video-1.0)
  target_link_libraries(gstopenjph PRIVATE PkgConfig::OSR_PLUGIN_GST)
endif()

set_target_properties(gstopenjph PROPERTIES OUTPUT_NAME "gstopenjph")

# Deploy the plugin beside the executable, where the app looks for its GStreamer plugins. A
# dedicated ALL target rather than a POST_BUILD: hanging the copy off either the exe (it would not
# re-run when only the plugin changes) or the plugin (referencing the exe's output directory from
# the plugin's post-build is a target cycle) leaves a stale .so in the deployed directory.
add_custom_target(
    deploy_gstopenjph ALL
    COMMAND ${CMAKE_COMMAND} -E make_directory
            $<TARGET_FILE_DIR:OpenStudioRecorder_exe>/gst-plugins
    COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:gstopenjph>
            $<TARGET_FILE_DIR:OpenStudioRecorder_exe>/gst-plugins/
    DEPENDS gstopenjph OpenStudioRecorder_exe
    COMMENT "Deploying the HTJ2K encoder plugin next to the recorder")

# ---- Install rules ----

if(NOT CMAKE_SKIP_INSTALL_RULES)
  include(cmake/install-rules.cmake)
endif()

# ---- Developer mode ----

if(NOT OpenStudioRecorder_DEVELOPER_MODE)
  return()
elseif(NOT PROJECT_IS_TOP_LEVEL)
  message(
      AUTHOR_WARNING
      "Developer mode is intended for developers of OpenStudioRecorder"
  )
endif()

include(cmake/dev-mode.cmake)
