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

find_package(QT NAMES Qt6 Qt5 REQUIRED COMPONENTS Widgets)
if (QT_VERSION_MAJOR EQUAL 6)
    find_package(Qt6 REQUIRED COMPONENTS Widgets WidgetsPrivate)
else ()
    find_package(Qt${QT_VERSION_MAJOR} REQUIRED COMPONENTS Widgets)
endif ()

# 直接引入 ElaWidgetTools 库子目录，绕过上游根 CMakeLists.txt 中硬编码的 QT_SDK_DIR 和旧版本上限检查
add_subdirectory(third_party/ElaWidgetTools/ElaWidgetTools)

set(APP_SOURCES
    src/main.cpp
    src/main_window.h
    src/main_window.cpp
)

if (QT_VERSION_MAJOR GREATER_EQUAL 6)
    qt_add_executable(CommBoardDesktop
        MANUAL_FINALIZATION
        ${APP_SOURCES}
    )
else ()
    add_executable(CommBoardDesktop
        ${APP_SOURCES}
    )
endif ()

if (WIN32)
    set_target_properties(CommBoardDesktop PROPERTIES WIN32_EXECUTABLE ON)
endif ()

target_link_libraries(CommBoardDesktop PRIVATE
    Qt${QT_VERSION_MAJOR}::Widgets
    Ela::WidgetTools
)

if (WIN32 AND NOT ELAWIDGETTOOLS_BUILD_STATIC_LIB)
    add_custom_command(TARGET CommBoardDesktop POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_FILE:ElaWidgetTools>
            $<TARGET_FILE_DIR:CommBoardDesktop>
        COMMENT "Copy ElaWidgetTools runtime library beside executable"
    )
endif ()

if (QT_VERSION_MAJOR GREATER_EQUAL 6)
    qt_finalize_executable(CommBoardDesktop)
endif ()

include(CTest)
if (BUILD_TESTING)
    find_package(Qt${QT_VERSION_MAJOR} REQUIRED COMPONENTS Test)

    add_executable(tst_main_window
        tests/tst_main_window.cpp
        src/main_window.h
        src/main_window.cpp
    )

    target_include_directories(tst_main_window PRIVATE src)

    target_link_libraries(tst_main_window PRIVATE
        Qt${QT_VERSION_MAJOR}::Widgets
        Qt${QT_VERSION_MAJOR}::Test
        Ela::WidgetTools
    )

    if (WIN32 AND NOT ELAWIDGETTOOLS_BUILD_STATIC_LIB)
        add_custom_command(TARGET tst_main_window POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                $<TARGET_FILE:ElaWidgetTools>
                $<TARGET_FILE_DIR:tst_main_window>
            COMMENT "Copy ElaWidgetTools runtime library beside test executable"
        )
    endif ()

    add_test(NAME tst_main_window COMMAND tst_main_window)
endif ()
