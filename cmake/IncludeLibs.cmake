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

# Android touch events are patched in the dependency's single dispatcher.
# Do not compile a second CCTouchDispatcher hook from this project.
if (ANDROID)
    set(IMGUI_ILL_HANDLE_TOUCHES OFF CACHE BOOL "Use the patched gd-imgui-cocos touch dispatcher" FORCE)
endif()

CPMAddPackage(
    NAME gd_imgui_cocos
    GIT_REPOSITORY "https://github.com/prevter/gd-imgui-cocos.git"
    GIT_TAG "390ffb4"
)

if (ANDROID)
    set(_imgui_cocos_hooks "${gd_imgui_cocos_SOURCE_DIR}/src/hooks.cpp")
    set(_imgui_cocos_backend "${gd_imgui_cocos_SOURCE_DIR}/src/backend.cpp")
    if (NOT EXISTS "${_imgui_cocos_hooks}" OR NOT EXISTS "${_imgui_cocos_backend}")
        message(FATAL_ERROR "gd-imgui-cocos sources not found; Android input patch cannot be applied")
    endif()

    # Replace the dependency's stateless touch branch with one gesture owner.
    file(READ "${_imgui_cocos_hooks}" _imgui_hooks_src)
    string(FIND "${_imgui_hooks_src}" "static bool s_imguiTouchOwnsGesture" _touch_already_patched)
    if (_touch_already_patched LESS 0)
        set(_touch_start [=[#ifndef IMGUI_ILL_HANDLE_TOUCHES
class $modify(ImGuiCocosCCTouchDispatcher, CCTouchDispatcher) {]=])
        set(_touch_end [=[
#endif]=])
        string(FIND "${_imgui_hooks_src}" "${_touch_start}" _touch_start_pos)
        if (_touch_start_pos LESS 0)
            message(FATAL_ERROR "gd-imgui-cocos touch dispatcher start marker not found")
        endif()

        # Search for the closing #endif only AFTER the dispatcher start.
        # This avoids matching an earlier #endif elsewhere in hooks.cpp and
        # tolerates comments/blank lines after the dispatcher.
        string(SUBSTRING "${_imgui_hooks_src}" ${_touch_start_pos} -1 _touch_tail)
        string(FIND "${_touch_tail}" "\n#endif" _touch_end_rel)
        if (_touch_end_rel LESS 0)
            message(FATAL_ERROR "gd-imgui-cocos touch dispatcher end marker not found")
        endif()
        math(EXPR _touch_end_pos "${_touch_start_pos} + ${_touch_end_rel} + 1")

        set(_touch_replacement [=[#ifndef IMGUI_ILL_HANDLE_TOUCHES
static bool s_imguiTouchOwnsGesture = false;
static bool s_gameTouchOwnsGesture = false;

class $modify(ImGuiCocosCCTouchDispatcher, CCTouchDispatcher) {
    void touches(CCSet* touches, CCEvent* event, unsigned int type) {
        if (!ImGuiCocos::get().isInitialized() || !touches)
            return CCTouchDispatcher::touches(touches, event, type);

        auto* touch = static_cast<CCTouch*>(touches->anyObject());
        if (!touch)
            return CCTouchDispatcher::touches(touches, event, type);

        auto& io = ImGui::GetIO();
        const auto pos = ImGuiCocos::cocosToFrame(touch->getLocation());
        io.AddMouseSourceEvent(ImGuiMouseSource_TouchScreen);
        io.AddMousePosEvent(pos.x, pos.y);

        // WantCaptureMouse may not be updated yet when Android sends touch-began.
        // If the overlay is visible, capture the whole gesture from its first event.
        const bool capture = ImGuiCocos::get().isVisible() || io.WantCaptureMouse || shouldBlockInput();

        if (type == CCTOUCHBEGAN) {
            // Decide ownership once, at the start of the gesture.
            s_imguiTouchOwnsGesture = capture;
            s_gameTouchOwnsGesture = !capture;
            if (s_imguiTouchOwnsGesture) {
                io.AddMouseButtonEvent(0, true);
                return;
            }
            io.AddMouseButtonEvent(0, false);
            return CCTouchDispatcher::touches(touches, event, type);
        }

        if (type == CCTOUCHMOVED) {
            if (s_imguiTouchOwnsGesture) {
                // Do not dispatch movement or a fake cancel to the game.
                return;
            }

            if (s_gameTouchOwnsGesture && capture) {
                // Cancel once only if the game really received the touch begin.
                CCTouchDispatcher::touches(touches, event, CCTOUCHCANCELLED);
                s_gameTouchOwnsGesture = false;
                s_imguiTouchOwnsGesture = true;
                io.AddMouseButtonEvent(0, true);
                return;
            }

            if (s_gameTouchOwnsGesture)
                return CCTouchDispatcher::touches(touches, event, type);

            if (capture) {
                s_imguiTouchOwnsGesture = true;
                io.AddMouseButtonEvent(0, true);
                return;
            }
            return CCTouchDispatcher::touches(touches, event, type);
        }

        if (type == CCTOUCHENDED || type == CCTOUCHCANCELLED) {
            io.AddMouseButtonEvent(0, false);
            if (s_imguiTouchOwnsGesture) {
                s_imguiTouchOwnsGesture = false;
                s_gameTouchOwnsGesture = false;
                return;
            }
            if (s_gameTouchOwnsGesture) {
                s_gameTouchOwnsGesture = false;
                return CCTouchDispatcher::touches(touches, event, type);
            }
            return CCTouchDispatcher::touches(touches, event, type);
        }

        return CCTouchDispatcher::touches(touches, event, type);
    }
};
]=])
        string(SUBSTRING "${_imgui_hooks_src}" 0 ${_touch_start_pos} _hooks_before)
        string(SUBSTRING "${_imgui_hooks_src}" ${_touch_end_pos} -1 _hooks_after)
        set(_imgui_hooks_src "${_hooks_before}${_touch_replacement}${_hooks_after}")
        file(WRITE "${_imgui_cocos_hooks}" "${_imgui_hooks_src}")
    endif()

    # CPM may reuse a dependency source tree that was patched by an earlier
    # configure. Re-apply the capture condition even when the gesture-owner
    # dispatcher already exists in that cached source tree.
    file(READ "${_imgui_cocos_hooks}" _imgui_hooks_src)
    set(_touch_capture_old [=[const bool capture = io.WantCaptureMouse || shouldBlockInput();]=])
    set(_touch_capture_new [=[const bool capture = ImGuiCocos::get().isVisible() || io.WantCaptureMouse || shouldBlockInput();]=])
    string(FIND "${_imgui_hooks_src}" "${_touch_capture_old}" _touch_capture_old_pos)
    if (_touch_capture_old_pos GREATER_EQUAL 0)
        string(REPLACE "${_touch_capture_old}" "${_touch_capture_new}" _imgui_hooks_src "${_imgui_hooks_src}")
        file(WRITE "${_imgui_cocos_hooks}" "${_imgui_hooks_src}")
    else()
        string(FIND "${_imgui_hooks_src}" "${_touch_capture_new}" _touch_capture_new_pos)
        if (_touch_capture_new_pos LESS 0)
            message(FATAL_ERROR "Unexpected gd-imgui-cocos touch capture code; refusing an unsafe patch")
        endif()
    endif()

    # Android receives CCTouch coordinates through the hook above. The
    # backend's per-frame desktop mouse poll must not overwrite them.
    file(READ "${_imgui_cocos_backend}" _imgui_backend_src)
    set(_mouse_old [=[if (auto pos = geode::cocos::getMousePos(); !pos.isZero()) {]=])
    set(_mouse_new "#ifndef GEODE_IS_ANDROID\n\tif (auto pos = geode::cocos::getMousePos(); !pos.isZero()) {")
    string(FIND "${_imgui_backend_src}" "#ifndef GEODE_IS_ANDROID\n\tif (auto pos = geode::cocos::getMousePos(); !pos.isZero()) {" _mouse_already_patched)
    string(FIND "${_imgui_backend_src}" "${_mouse_old}" _mouse_pos)
    if (_mouse_already_patched LESS 0 AND _mouse_pos GREATER_EQUAL 0)
        string(REPLACE "${_mouse_old}" "${_mouse_new}" _imgui_backend_src "${_imgui_backend_src}")
        set(_mouse_close "\t\tio.AddMousePosEvent(mouse.x, mouse.y);\n\t}\n")
        set(_mouse_close_new "\t\tio.AddMousePosEvent(mouse.x, mouse.y);\n\t}\n\t#endif\n")
        string(FIND "${_imgui_backend_src}" "${_mouse_close}" _mouse_close_pos)
        if (_mouse_close_pos LESS 0)
            message(FATAL_ERROR "Unexpected gd-imgui-cocos mouse position block; refusing an unsafe patch")
        endif()
        string(REPLACE "${_mouse_close}" "${_mouse_close_new}" _imgui_backend_src "${_imgui_backend_src}")
    else()
        if (_mouse_already_patched LESS 0)
            message(FATAL_ERROR "Unexpected gd-imgui-cocos mouse polling code; refusing an unsafe patch")
        endif()
    endif()

    # Guard Android IME requests against a missing ImGui InputText state.
    set(_ime_old [=[auto& buffer = ImGui::GetInputTextState(ImGui::GetFocusID())->TextA;]=])
    set(_ime_new [=[const auto focusID = ImGui::GetFocusID();
        auto* inputState = focusID ? ImGui::GetInputTextState(focusID) : nullptr;
        if (!inputState) {
            m_text.clear();
            return m_text.c_str();
        }
        const auto& buffer = inputState->TextA;]=])
    string(FIND "${_imgui_backend_src}" "${_ime_old}" _ime_pos)
    if (_ime_pos GREATER_EQUAL 0)
        string(REPLACE "${_ime_old}" "${_ime_new}" _imgui_backend_src "${_imgui_backend_src}")
    else()
        string(FIND "${_imgui_backend_src}" "auto* inputState = focusID ? ImGui::GetInputTextState(focusID) : nullptr;" _ime_already_patched)
        if (_ime_already_patched LESS 0)
            message(FATAL_ERROR "Unexpected gd-imgui-cocos IME delegate; refusing an unsafe patch")
        endif()
    endif()

    # Do not require GetInputTextState() to exist before attaching the Android
    # IME. On the first frame after a touch focuses InputFloat/InputText, that
    # internal state may not be available yet; the extra guard prevented the
    # on-screen keyboard from opening. getContentText() above remains null-safe.
    set(_ime_attach_guarded [=[if (io.WantTextInput && !ime->isAttached() && ImGui::GetFocusID() != 0 && ImGui::GetInputTextState(ImGui::GetFocusID())) {]=])
    set(_ime_attach_normal [=[if (io.WantTextInput && !ime->isAttached()) {]=])
    string(FIND "${_imgui_backend_src}" "${_ime_attach_guarded}" _ime_attach_guarded_pos)
    if (_ime_attach_guarded_pos GREATER_EQUAL 0)
        string(REPLACE "${_ime_attach_guarded}" "${_ime_attach_normal}" _imgui_backend_src "${_imgui_backend_src}")
    else()
        string(FIND "${_imgui_backend_src}" "${_ime_attach_normal}" _ime_attach_normal_pos)
        if (_ime_attach_normal_pos LESS 0)
            message(FATAL_ERROR "Unexpected gd-imgui-cocos IME attach code; refusing an unsafe patch")
        endif()
    endif()

    # Keep Android IME attached while an ImGui text widget still owns focus.
    # WantTextInput can briefly be false during the frame in which Android opens
    # the soft keyboard. Detaching here calls ClearActiveID() in the IME delegate,
    # which drops the text field focus and immediately closes the keyboard.
    set(_ime_detach_old [=[else if (!io.WantTextInput && ime->isAttached()) {]=])
    set(_ime_detach_new [=[else if (!io.WantTextInput && ImGui::GetFocusID() == 0 && ime->isAttached()) {]=])
    string(FIND "${_imgui_backend_src}" "${_ime_detach_old}" _ime_detach_old_pos)
    if (_ime_detach_old_pos GREATER_EQUAL 0)
        string(REPLACE "${_ime_detach_old}" "${_ime_detach_new}" _imgui_backend_src "${_imgui_backend_src}")
    else()
        string(FIND "${_imgui_backend_src}" "${_ime_detach_new}" _ime_detach_new_pos)
        if (_ime_detach_new_pos LESS 0)
            message(FATAL_ERROR "Unexpected gd-imgui-cocos IME detach code; refusing an unsafe patch")
        endif()
    endif()

    file(WRITE "${_imgui_cocos_backend}" "${_imgui_backend_src}")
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
