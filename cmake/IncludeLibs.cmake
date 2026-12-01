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

# Android touch screens can deliver the press event without a reliable release
# event to Dear ImGui. Make clickable controls activate on touch-down so a tap
# does not depend on the release event. Keep desktop behavior unchanged.
if (ANDROID)
    set(_eclipse_imgui_widgets "${imgui_SOURCE_DIR}/imgui_widgets.cpp")
    if (NOT EXISTS "${_eclipse_imgui_widgets}")
        message(FATAL_ERROR "Dear ImGui imgui_widgets.cpp was not found: ${_eclipse_imgui_widgets}")
    endif()
    file(READ "${_eclipse_imgui_widgets}" _eclipse_imgui_widgets_text)
    if (NOT _eclipse_imgui_widgets_text MATCHES "ECLIPSE_ANDROID_PRESS_ON_TOUCH")
        string(FIND "${_eclipse_imgui_widgets_text}" "ButtonBehavior(bb, id, &hovered, &held, flags);" _eclipse_button_call_pos)
        string(FIND "${_eclipse_imgui_widgets_text}" "ButtonBehavior(total_bb, id, &hovered, &held);" _eclipse_checkbox_call_pos)
        if (_eclipse_button_call_pos EQUAL -1 OR _eclipse_checkbox_call_pos EQUAL -1)
            message(FATAL_ERROR "Dear ImGui widget source changed; Android touch activation patch could not be applied safely")
        endif()
        string(REPLACE
            "ButtonBehavior(bb, id, &hovered, &held, flags);"
            "ButtonBehavior(bb, id, &hovered, &held, flags | ImGuiButtonFlags_PressedOnClick); // ECLIPSE_ANDROID_PRESS_ON_TOUCH"
            _eclipse_imgui_widgets_text "${_eclipse_imgui_widgets_text}")
        string(REPLACE
            "ButtonBehavior(total_bb, id, &hovered, &held);"
            "ButtonBehavior(total_bb, id, &hovered, &held, ImGuiButtonFlags_PressedOnClick); // ECLIPSE_ANDROID_PRESS_ON_TOUCH"
            _eclipse_imgui_widgets_text "${_eclipse_imgui_widgets_text}")
        file(WRITE "${_eclipse_imgui_widgets}" "${_eclipse_imgui_widgets_text}")
    endif()
endif()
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
if (NOT _eclipse_imgui_cocos_hooks_text MATCHES "ECLIPSE_ANDROID_TOUCH_FIX_V2")
    string(FIND "${_eclipse_imgui_cocos_hooks_text}" "if (!touch) return CCTouchDispatcher::touches(touches, event, type);" _eclipse_imgui_touch_pos)
    if (_eclipse_imgui_touch_pos EQUAL -1)
        message(FATAL_ERROR "gd-imgui-cocos touch hook changed; Eclipse Android touch patch could not be applied safely")
    endif()

    # Keep the floating-button touch exception, but only inject it once. This
    # also allows upgrading a dependency source already patched by v1.
    if (NOT _eclipse_imgui_cocos_hooks_text MATCHES "modules/gui/float-button.hpp")
        string(REPLACE
            "#include <imgui.h>"
            "#include <imgui.h>\n#ifdef GEODE_IS_ANDROID\n#include <modules/gui/float-button.hpp>\n#endif"
            _eclipse_imgui_cocos_hooks_text "${_eclipse_imgui_cocos_hooks_text}")
    endif()
    if (NOT _eclipse_imgui_cocos_hooks_text MATCHES "s_eclipseFloatingButtonTouchActive")
        string(REPLACE
            "using namespace geode::prelude;"
            "using namespace geode::prelude;\n#ifdef GEODE_IS_ANDROID\nstatic bool s_eclipseFloatingButtonTouchActive = false;\n#endif"
            _eclipse_imgui_cocos_hooks_text "${_eclipse_imgui_cocos_hooks_text}")
    endif()
    if (NOT _eclipse_imgui_cocos_hooks_text MATCHES "floatingButton->isTouchInside\(touch\)")
        string(REPLACE
            "if (!touch) return CCTouchDispatcher::touches(touches, event, type);"
            "if (!touch) return CCTouchDispatcher::touches(touches, event, type);\n#ifdef GEODE_IS_ANDROID\n        if (type == CCTOUCHBEGAN) {\n            auto* floatingButton = eclipse::gui::FloatingButton::getIfCreated();\n            s_eclipseFloatingButtonTouchActive = floatingButton && floatingButton->isTouchInside(touch);\n        }\n        if (s_eclipseFloatingButtonTouchActive) {\n            CCTouchDispatcher::touches(touches, event, type);\n            if (type == CCTOUCHENDED || type == CCTOUCHCANCELLED)\n                s_eclipseFloatingButtonTouchActive = false;\n            return;\n        }\n#endif // ECLIPSE_FLOATING_BUTTON_TOUCH"
            _eclipse_imgui_cocos_hooks_text "${_eclipse_imgui_cocos_hooks_text}")
    endif()

    # Android touches must refresh ImGui's pointer position every event.
    if (_eclipse_imgui_cocos_hooks_text MATCHES "if \\(geode::cocos::getMousePos\\(\\)\\.isZero\\(\\)\\) \\{")
        string(REPLACE
            "if (geode::cocos::getMousePos().isZero()) {"
            "#ifdef GEODE_IS_ANDROID\n        { // ECLIPSE_ANDROID_TOUCH_FIX_V2: refresh touch coordinates every event\n#else\n        if (geode::cocos::getMousePos().isZero()) {\n#endif"
            _eclipse_imgui_cocos_hooks_text "${_eclipse_imgui_cocos_hooks_text}")
    endif()

    # Critical fix: send the actual press/release to ImGui regardless of the
    # previous frame's WantCaptureMouse state. The old fallback sent a RELEASE
    # on touch-began whenever WantCaptureMouse was false, so widgets never saw
    # a mouse-down event on Android.
    set(_eclipse_old_touch_dispatch [=[		if (io.WantCaptureMouse || shouldBlockInput()) {
			if (type == CCTOUCHBEGAN) {
				io.AddMouseSourceEvent(ImGuiMouseSource_TouchScreen);
				io.AddMouseButtonEvent(0, true);
			} else if (type == CCTOUCHENDED || type == CCTOUCHCANCELLED) {
				io.AddMouseSourceEvent(ImGuiMouseSource_TouchScreen);
				io.AddMouseButtonEvent(0, false);
			}
			if (type == CCTOUCHMOVED) {
				CCTouchDispatcher::touches(touches, event, CCTOUCHCANCELLED);
			}
		} else {
			if (type != CCTOUCHMOVED) {
				io.AddMouseSourceEvent(ImGuiMouseSource_TouchScreen);
				io.AddMouseButtonEvent(0, false);
			}
			CCTouchDispatcher::touches(touches, event, type);
		}]=])
    set(_eclipse_new_touch_dispatch [=[		const bool eclipseCaptureMouse = io.WantCaptureMouse || shouldBlockInput();
		// ECLIPSE_ANDROID_TOUCH_FIX_V2: always deliver touch down/up to ImGui.
		// WantCaptureMouse may still be false on the first tap because it is updated by ImGui's frame.
		if (type == CCTOUCHBEGAN) {
			io.AddMouseSourceEvent(ImGuiMouseSource_TouchScreen);
			io.AddMouseButtonEvent(0, true);
		} else if (type == CCTOUCHENDED || type == CCTOUCHCANCELLED) {
			io.AddMouseSourceEvent(ImGuiMouseSource_TouchScreen);
			io.AddMouseButtonEvent(0, false);
		}
		if (eclipseCaptureMouse) {
			if (type == CCTOUCHMOVED) {
				CCTouchDispatcher::touches(touches, event, CCTOUCHCANCELLED);
			}
		} else {
			CCTouchDispatcher::touches(touches, event, type);
		}]=])
    string(REPLACE "${_eclipse_old_touch_dispatch}" "${_eclipse_new_touch_dispatch}"
        _eclipse_imgui_cocos_hooks_text "${_eclipse_imgui_cocos_hooks_text}")

    if (NOT _eclipse_imgui_cocos_hooks_text MATCHES "eclipseCaptureMouse")
        message(FATAL_ERROR "Could not patch gd-imgui-cocos touch dispatch; expected source block was not found")
    endif()
    string(REPLACE
        "ECLIPSE_ANDROID_TOUCH_FIX_V2: refresh touch coordinates every event"
        "ECLIPSE_ANDROID_TOUCH_FIX_V2: refresh touch coordinates every event"
        _eclipse_imgui_cocos_hooks_text "${_eclipse_imgui_cocos_hooks_text}")
    file(WRITE "${_eclipse_imgui_cocos_hooks}" "${_eclipse_imgui_cocos_hooks_text}")
endif()

# Fix a crash in gd-imgui-cocos' Android/iOS keyboard bridge. When the soft
# keyboard is attached, Java immediately calls ImGuiIMEDelegate::getContentText(),
# which dereferenced ImGui::GetInputTextState(...) without a null check. That
# pointer is null whenever no text field currently owns the focus id, which
# crashed the game (SIGSEGV at address 0x18). Guard it and fall back to the
# active id; return an empty string when there is no active text field.
set(_eclipse_imgui_cocos_backend "${gd_imgui_cocos_SOURCE_DIR}/src/backend.cpp")
if (NOT EXISTS "${_eclipse_imgui_cocos_backend}")
    message(FATAL_ERROR "gd-imgui-cocos backend.cpp was not found: ${_eclipse_imgui_cocos_backend}")
endif()
file(READ "${_eclipse_imgui_cocos_backend}" _eclipse_imgui_cocos_backend_text)
if (NOT _eclipse_imgui_cocos_backend_text MATCHES "ECLIPSE_IME_NULL_FIX")
    set(_eclipse_ime_old "auto& buffer = ImGui::GetInputTextState(ImGui::GetFocusID())->TextA;")
    string(FIND "${_eclipse_imgui_cocos_backend_text}" "${_eclipse_ime_old}" _eclipse_ime_pos)
    if (_eclipse_ime_pos EQUAL -1)
        message(FATAL_ERROR "gd-imgui-cocos getContentText changed; Eclipse IME null-pointer patch could not be applied safely")
    endif()
    set(_eclipse_ime_new [=[ImGuiInputTextState* eclipseInputState = nullptr; // ECLIPSE_IME_NULL_FIX
		if (ImGui::GetCurrentContext()) {
			eclipseInputState = ImGui::GetInputTextState(ImGui::GetFocusID());
			if (!eclipseInputState) eclipseInputState = ImGui::GetInputTextState(ImGui::GetCurrentContext()->ActiveId);
		}
		if (!eclipseInputState) {
			m_text.clear();
			return m_text.c_str();
		}
		auto& buffer = eclipseInputState->TextA;]=])
    string(REPLACE "${_eclipse_ime_old}" "${_eclipse_ime_new}"
        _eclipse_imgui_cocos_backend_text "${_eclipse_imgui_cocos_backend_text}")
    file(WRITE "${_eclipse_imgui_cocos_backend}" "${_eclipse_imgui_cocos_backend_text}")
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
