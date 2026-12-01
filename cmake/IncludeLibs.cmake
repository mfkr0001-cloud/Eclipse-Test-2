cmake_minimum_required(VERSION 3.21)
add_library(third_party INTERFACE)

# Include libraries
add_library(imgui INTERFACE)
CPMAddPackage(
    NAME imgui
    GIT_REPOSITORY "https://git.eclipse.menu/EclipseMenu/imgui.git"
    GIT_TAG "8cf1bfc"
)
target_include_directories(imgui INTERFACE ${imgui_SOURCE_DIR})
target_sources(imgui INTERFACE
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_demo.cpp
    ${imgui_SOURCE_DIR}/misc/cpp/imgui_stdlib.cpp
)
set(HAS_IMGUI ON)
set(IMGUI_HOOK_EARLY OFF)

if (NOT ANDROID AND NOT IOS)
    CPMAddPackage(
        NAME discord-presence
        GIT_REPOSITORY "https://git.eclipse.menu/EclipseMenu/discord-presence.git"
        GIT_TAG "3b50b08"
    )
endif()

CPMAddPackage(
    NAME gd_imgui_cocos
    GIT_REPOSITORY "https://github.com/prevter/gd-imgui-cocos.git"
    GIT_TAG "6383c75"
)

# Patch the dependency's existing Android touch hook instead of adding a
# second CCTouchDispatcher hook from Eclipse. Two hooks compete for the same
# event stream and can consume each other's touch events.
set(_eclipse_imgui_cocos_hooks "${gd_imgui_cocos_SOURCE_DIR}/src/hooks.cpp")
if (NOT EXISTS "${_eclipse_imgui_cocos_hooks}")
    message(FATAL_ERROR "gd-imgui-cocos hooks.cpp was not found: ${_eclipse_imgui_cocos_hooks}")
endif()
file(READ "${_eclipse_imgui_cocos_hooks}" _eclipse_imgui_cocos_hooks_text)
if (NOT _eclipse_imgui_cocos_hooks_text MATCHES "ECLIPSE_ANDROID_TOUCH_FIX")
    string(FIND "${_eclipse_imgui_cocos_hooks_text}" "#include <imgui.h>" _eclipse_imgui_include_pos)
    string(FIND "${_eclipse_imgui_cocos_hooks_text}" "if (!touch) return CCTouchDispatcher::touches(touches, event, type);" _eclipse_imgui_touch_pos)
    string(FIND "${_eclipse_imgui_cocos_hooks_text}" "if (geode::cocos::getMousePos().isZero()) {" _eclipse_imgui_mouse_guard_pos)
    if (_eclipse_imgui_include_pos EQUAL -1 OR _eclipse_imgui_touch_pos EQUAL -1 OR _eclipse_imgui_mouse_guard_pos EQUAL -1)
        message(FATAL_ERROR "gd-imgui-cocos touch hook changed; Eclipse Android touch patch could not be applied safely")
    endif()

    string(REPLACE
        "#include <imgui.h>"
        "#include <imgui.h>\n#ifdef GEODE_IS_ANDROID\n#include <modules/gui/float-button.hpp>\n#endif"
        _eclipse_imgui_cocos_hooks_text "${_eclipse_imgui_cocos_hooks_text}")

    string(REPLACE
        "using namespace geode::prelude;"
        "using namespace geode::prelude;\n#ifdef GEODE_IS_ANDROID\nstatic bool s_eclipseFloatingButtonTouchActive = false;\n#endif"
        _eclipse_imgui_cocos_hooks_text "${_eclipse_imgui_cocos_hooks_text}")

    string(REPLACE
        "if (!touch) return CCTouchDispatcher::touches(touches, event, type);"
        "if (!touch) return CCTouchDispatcher::touches(touches, event, type);\n#ifdef GEODE_IS_ANDROID\n        if (type == CCTOUCHBEGAN) {\n            auto* floatingButton = eclipse::gui::FloatingButton::getIfCreated();\n            s_eclipseFloatingButtonTouchActive = floatingButton && floatingButton->isTouchInside(touch);\n        }\n        if (s_eclipseFloatingButtonTouchActive) {\n            CCTouchDispatcher::touches(touches, event, type);\n            if (type == CCTOUCHENDED || type == CCTOUCHCANCELLED)\n                s_eclipseFloatingButtonTouchActive = false;\n            return;\n        }\n#endif"
        _eclipse_imgui_cocos_hooks_text "${_eclipse_imgui_cocos_hooks_text}")

    # On Android, always refresh the touch position. The upstream zero-mouse
    # check can keep a stale non-zero position and make all ImGui taps miss.
    string(REPLACE
        "if (geode::cocos::getMousePos().isZero()) {"
        "#ifdef GEODE_IS_ANDROID\n        { // ECLIPSE_ANDROID_TOUCH_FIX: refresh touch coordinates every event\n#else\n        if (geode::cocos::getMousePos().isZero()) {\n#endif"
        _eclipse_imgui_cocos_hooks_text "${_eclipse_imgui_cocos_hooks_text}")

    file(WRITE "${_eclipse_imgui_cocos_hooks}" "${_eclipse_imgui_cocos_hooks_text}")
endif()
CPMAddPackage("gh:prevter/msgpack-for-matjson#12edd5a")
CPMAddPackage("gh:maxnut/GDR-converter#71104a9")
CPMAddPackage(
    NAME rift
    GIT_REPOSITORY "https://git.eclipse.menu/EclipseMenu/rift.git"
    GIT_TAG "v2.0.2"
)
CPMAddPackage("gh:prevter/AdvancedLabel#e9e1649")
CPMAddPackage("gh:prevter/sinaps#7d2f7b1")
CPMAddPackage("gh:prevter/rock#6a2d29e")

if (WIN32)
    CPMAddPackage("gh:zyantific/zydis#ae12a09")
endif ()

# Fix debug build
if (CMAKE_BUILD_TYPE STREQUAL "Debug" AND WIN32)
    target_compile_definitions(discord-rpc PRIVATE _ITERATOR_DEBUG_LEVEL=0)
    target_compile_definitions(rift PRIVATE _HAS_ITERATOR_DEBUGGING=0)
endif()

# Link them to the project
target_link_libraries(third_party INTERFACE
    GDRconverter
    libGDR
    imgui
    imgui-cocos
    rift
    advanced_label
    sinaps
    rock
)

if (NOT ANDROID AND NOT IOS)
    target_link_libraries(third_party INTERFACE discord-rpc)
endif()

if (WIN32)
    target_link_libraries(third_party INTERFACE Zydis Zycore)
endif ()
