# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.16)

project(CommBoardDesktop VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOUIC ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

if (MSVC)
    add_compile_options(/utf-8)
elseif (MINGW OR CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    add_compile_options(-finput-charset=UTF-8 -fexec-charset=UTF-8)
endif ()

find_package(QT NAMES Qt6 REQUIRED COMPONENTS Widgets)
find_package(Qt6 REQUIRED COMPONENTS Widgets Network Svg)
find_package(Qt6 QUIET COMPONENTS OpenGLWidgets)
find_package(Python3 REQUIRED COMPONENTS Interpreter)

include(FetchContent)
set(FLUENT_QT_BUILD_SHARED OFF)
set(FLUENT_QT_BUILD_TESTS OFF)
set(FLUENT_QT_BUILD_EXAMPLES OFF)
set(FLUENT_QT_BUILD_GALLERY OFF)
set(FLUENT_QT_BUILD_PARTICLES ON)
set(FLUENT_QT_BUILD_SPATIAL ON)
set(FLUENT_QT_BUILD_PLUGINS OFF)
set(FLUENT_QT_INSTALL OFF)
set(FLUENT_QT_ENABLE_WARNINGS OFF)
FetchContent_Declare(
    fluentqt
    GIT_REPOSITORY https://github.com/calvinhxx/Fluent-Qt.git
    GIT_TAG 40e444b1dfebf9f32bab383f111b74d3621a7320
    GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(fluentqt)

set(FLUENT_QT_ROOT "${fluentqt_SOURCE_DIR}")
set(GALLERY_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/Fluent-Qt")
set(GALLERY_APP_DIR "${GALLERY_DIR}/app")

set(COMM_BOARD_GALLERY_DEFINITIONS
    FLUENT_QT_GALLERY_VERSION="${PROJECT_VERSION}"
    FLUENT_QT_GALLERY_APP_ID="com.firesystem.commboard"
    FLUENT_QT_GALLERY_ORGANIZATION_NAME="FireSystem"
)

# ---------------------------------------------------------------------------
# Support infrastructure shared by the Gallery sources and the application.
# ---------------------------------------------------------------------------

# Fluent-Qt's upstream logging backend requires spdlog. This build keeps the
# same public Log.h API with a spdlog-free implementation in src/support.
add_library(CommBoardLoggingSupport STATIC
    src/support/logging/Log.cpp
    src/support/logging/DiagnosticSink.cpp
    src/support/logging/Log.h
)
set_target_properties(CommBoardLoggingSupport PROPERTIES
    AUTOMOC ON
    AUTORCC ON
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)
target_include_directories(CommBoardLoggingSupport PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${FLUENT_QT_ROOT}"
)
target_link_libraries(CommBoardLoggingSupport PUBLIC Qt6::Core)

# Upstream only defines FluentQtSpatialRenderer when its own Gallery or tests
# are enabled. Build the same internal static library here for GalleryWindow.
if (TARGET FluentQtSpatial)
    file(GLOB_RECURSE FLUENT_QT_SPATIAL_RENDERER_SOURCES CONFIGURE_DEPENDS
        "${FLUENT_QT_ROOT}/src/compatibility/private/spatial/renderer/*.cpp"
        "${FLUENT_QT_ROOT}/src/compatibility/private/spatial/renderer/*.h"
    )
    add_library(FluentQtSpatialRenderer STATIC
        ${FLUENT_QT_SPATIAL_RENDERER_SOURCES}
        "${FLUENT_QT_ROOT}/support/spatial/SpatialTextureHost.cpp"
        "${FLUENT_QT_ROOT}/support/spatial/SpatialTextureHost.h"
    )
    set_target_properties(FluentQtSpatialRenderer PROPERTIES
        AUTOMOC ON
        AUTORCC ON
        CXX_STANDARD 17
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
        POSITION_INDEPENDENT_CODE ON
    )
    target_link_libraries(FluentQtSpatialRenderer PUBLIC FluentQt::Spatial)
    target_include_directories(FluentQtSpatialRenderer PUBLIC "${FLUENT_QT_ROOT}")
    if (COMMAND fluent_qt_spatial_widgets_private_available)
        fluent_qt_spatial_widgets_private_available(_commboard_widgets_private)
        if (_commboard_widgets_private AND TARGET Qt6::WidgetsPrivate)
            target_link_libraries(FluentQtSpatialRenderer PRIVATE Qt6::WidgetsPrivate)
            target_compile_definitions(FluentQtSpatialRenderer PRIVATE FLUENT_QT_HAS_WIDGETS_PRIVATE=1)
        endif ()
    elseif (TARGET Qt6::WidgetsPrivate)
        target_link_libraries(FluentQtSpatialRenderer PRIVATE Qt6::WidgetsPrivate)
        target_compile_definitions(FluentQtSpatialRenderer PRIVATE FLUENT_QT_HAS_WIDGETS_PRIVATE=1)
    endif ()
    if (QT_VERSION_MAJOR EQUAL 6 AND Qt6_VERSION VERSION_GREATER_EQUAL 6.7 AND (WIN32 OR APPLE))
        set(_commboard_rhi_private FALSE)
        if (COMMAND fluent_qt_spatial_private_headers_available)
            fluent_qt_spatial_private_headers_available(_commboard_rhi_private
                MODULE Gui DEPENDENCIES Core
                HEADERS rhi/qrhi.h rhi/qrhi_platform.h rhi/qshader.h)
        endif ()
        if (_commboard_rhi_private AND TARGET Qt6::GuiPrivate)
            target_link_libraries(FluentQtSpatialRenderer PRIVATE Qt6::GuiPrivate)
            target_compile_definitions(FluentQtSpatialRenderer PRIVATE FLUENT_QT_HAS_RHI=1)
            target_sources(FluentQtSpatialRenderer PRIVATE
                "${FLUENT_QT_ROOT}/support/spatial/shaders/spatial_rhi.qrc")
        endif ()
    endif ()
endif ()

# ---------------------------------------------------------------------------
# Gallery playground resources (generated from assets/playgrounds/*.json).
# ---------------------------------------------------------------------------
set(_playground_generator "${GALLERY_DIR}/tools/site/generate_playgrounds.py")
set(_playground_dir "${CMAKE_CURRENT_BINARY_DIR}/playground-resources")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    "${_playground_generator}"
    "${GALLERY_APP_DIR}/assets/playgrounds/components.json"
    "${GALLERY_APP_DIR}/assets/playgrounds/button.json"
)
execute_process(
    COMMAND "${Python3_EXECUTABLE}" "${_playground_generator}" --resource-dir "${_playground_dir}"
    RESULT_VARIABLE _playground_result
)
if (NOT _playground_result EQUAL 0)
    message(FATAL_ERROR "Could not generate Gallery playground resources")
endif ()

set(COMM_BOARD_GALLERY_RESOURCES
    "${GALLERY_APP_DIR}/gallery_resources.qrc"
    "${GALLERY_APP_DIR}/gallery_web_resources.qrc"
    "${_playground_dir}/playground_resources.qrc"
)

# ---------------------------------------------------------------------------
# Upstream Gallery core (model / view / viewmodel), mirrored from app/.
# ---------------------------------------------------------------------------
file(GLOB_RECURSE FLUENT_QT_GALLERY_CORE_SOURCES CONFIGURE_DEPENDS
    "${GALLERY_APP_DIR}/model/*.h"
    "${GALLERY_APP_DIR}/model/*.cpp"
    "${GALLERY_APP_DIR}/view/*.h"
    "${GALLERY_APP_DIR}/view/*.cpp"
    "${GALLERY_APP_DIR}/viewmodel/*.h"
    "${GALLERY_APP_DIR}/viewmodel/*.cpp"
)
if (TARGET FluentQtSpatial)
    list(FILTER FLUENT_QT_GALLERY_CORE_SOURCES EXCLUDE REGEX "/GallerySpatialFallback\\.cpp$")
else ()
    list(FILTER FLUENT_QT_GALLERY_CORE_SOURCES EXCLUDE REGEX "/(SpatialSamples|GallerySpatialController)\\.cpp$")
endif ()
if (NOT TARGET FluentQtChartTools)
    list(FILTER FLUENT_QT_GALLERY_CORE_SOURCES EXCLUDE REGEX "/ChartToolsSamples\\.cpp$")
endif ()
if (NOT TARGET FluentQtQmlBridge)
    list(FILTER FLUENT_QT_GALLERY_CORE_SOURCES EXCLUDE REGEX "/QmlBridgeSamples\\.cpp$")
endif ()

add_library(FluentQtGalleryCore OBJECT ${FLUENT_QT_GALLERY_CORE_SOURCES})
set_target_properties(FluentQtGalleryCore PROPERTIES
    AUTOMOC ON
    AUTORCC ON
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)
target_include_directories(FluentQtGalleryCore PUBLIC
    "${GALLERY_APP_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${FLUENT_QT_ROOT}"
)
target_compile_definitions(FluentQtGalleryCore PRIVATE ${COMM_BOARD_GALLERY_DEFINITIONS})
target_link_libraries(FluentQtGalleryCore
    PRIVATE
        CommBoardLoggingSupport
        FluentQt::FluentQt
        FluentQt::Particles
        FluentQt::Spatial
        FluentQtSpatialRenderer
        Qt6::Widgets
        Qt6::Network
        Qt6::Svg
)
if (TARGET Qt6::OpenGLWidgets)
    target_link_libraries(FluentQtGalleryCore PRIVATE Qt6::OpenGLWidgets)
endif ()

# ---------------------------------------------------------------------------
# Application executable.
# ---------------------------------------------------------------------------
set(APP_SOURCES
    src/main.cpp
    src/main_window.h
    "${GALLERY_APP_DIR}/platform/desktop/GalleryApplication.cpp"
    "${GALLERY_APP_DIR}/platform/desktop/GalleryPlatform.cpp"
    "${FLUENT_QT_ROOT}/support/clipboard/ClipboardSupport.cpp"
    ${COMM_BOARD_GALLERY_RESOURCES}
)

qt_add_executable(CommBoardDesktop
    MANUAL_FINALIZATION
    ${APP_SOURCES}
    $<TARGET_OBJECTS:FluentQtGalleryCore>
)

if (WIN32)
    set_target_properties(CommBoardDesktop PROPERTIES
        WIN32_EXECUTABLE $<NOT:$<CONFIG:Debug>>
    )
    target_link_libraries(CommBoardDesktop PRIVATE user32)
endif ()

target_include_directories(CommBoardDesktop PRIVATE
    "${GALLERY_APP_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${FLUENT_QT_ROOT}"
)
target_compile_definitions(CommBoardDesktop PRIVATE ${COMM_BOARD_GALLERY_DEFINITIONS})
target_link_libraries(CommBoardDesktop PRIVATE
    CommBoardLoggingSupport
    FluentQt::FluentQt
    FluentQt::Particles
    FluentQt::Spatial
    FluentQtSpatialRenderer
    Qt6::Widgets
    Qt6::Network
    Qt6::Svg
)
if (TARGET Qt6::OpenGLWidgets)
    target_link_libraries(CommBoardDesktop PRIVATE Qt6::OpenGLWidgets)
endif ()

if (COMMAND fluent_qt_add_interface_zoom_support)
    fluent_qt_add_interface_zoom_support(CommBoardDesktop REQUIRED)
endif ()

qt_finalize_executable(CommBoardDesktop)

# ---------------------------------------------------------------------------
# Desktop smoke test.
# ---------------------------------------------------------------------------
include(CTest)
if (BUILD_TESTING)
    find_package(Qt6 REQUIRED COMPONENTS Test)

    add_executable(tst_main_window
        tests/tst_main_window.cpp
        src/main_window.h
        "${GALLERY_APP_DIR}/platform/desktop/GalleryPlatform.cpp"
        "${FLUENT_QT_ROOT}/support/clipboard/ClipboardSupport.cpp"
        ${COMM_BOARD_GALLERY_RESOURCES}
        $<TARGET_OBJECTS:FluentQtGalleryCore>
    )
    set_target_properties(tst_main_window PROPERTIES
        AUTOMOC ON
        AUTORCC ON
        CXX_STANDARD 17
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
    )
    target_include_directories(tst_main_window PRIVATE
        "${GALLERY_APP_DIR}"
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
        "${FLUENT_QT_ROOT}"
    )
    target_compile_definitions(tst_main_window PRIVATE ${COMM_BOARD_GALLERY_DEFINITIONS})
    target_link_libraries(tst_main_window PRIVATE
        CommBoardLoggingSupport
        FluentQt::FluentQt
        FluentQt::Particles
        FluentQt::Spatial
        FluentQtSpatialRenderer
        Qt6::Widgets
        Qt6::Test
        Qt6::Network
        Qt6::Svg
    )
    if (TARGET Qt6::OpenGLWidgets)
        target_link_libraries(tst_main_window PRIVATE Qt6::OpenGLWidgets)
    endif ()
    if (COMMAND fluent_qt_add_interface_zoom_support)
        fluent_qt_add_interface_zoom_support(tst_main_window)
    endif ()

    add_test(NAME tst_main_window COMMAND tst_main_window)
endif ()
