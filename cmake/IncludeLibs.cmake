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

# Use the dependency's single touch dispatcher hook. The alternate custom
# hook caused two input paths to compete on Android.
if (ANDROID)
    set(IMGUI_ILL_HANDLE_TOUCHES OFF CACHE BOOL "Let gd-imgui-cocos handle Android touches" FORCE)
endif()

if (NOT ANDROID AND NOT IOS)
    CPMAddPackage(
        NAME discord-presence
        GIT_REPOSITORY "https://git.eclipse.menu/EclipseMenu/discord-presence.git"
        GIT_TAG "3b50b08"
    )
endif()

# Keep an explicit package name so its source directory is stable below.
CPMAddPackage(
    NAME gd_imgui_cocos
    GIT_REPOSITORY "https://github.com/prevter/gd-imgui-cocos.git"
    GIT_TAG "390ffb4"
)

# Patch two Android issues in the pinned gd-imgui-cocos backend:
# 1) always refresh touch coordinates (the upstream code only does this if
#    the system mouse position is zero, which can leave taps at stale coords);
# 2) validate the focused ImGui text state before opening/reading Android IME.
if (ANDROID)
    set(_imgui_cocos_hooks "${gd_imgui_cocos_SOURCE_DIR}/src/hooks.cpp")
    set(_imgui_cocos_backend "${gd_imgui_cocos_SOURCE_DIR}/src/backend.cpp")
    if (NOT EXISTS "${_imgui_cocos_hooks}" OR NOT EXISTS "${_imgui_cocos_backend}")
        message(FATAL_ERROR "gd-imgui-cocos source files were not found; cannot apply Android input fixes")
    endif()

    file(READ "${_imgui_cocos_hooks}" _imgui_hooks_src)
    set(_touch_old "if (geode::cocos::getMousePos().isZero()) {")
    string(FIND "${_imgui_hooks_src}" "${_touch_old}" _touch_pos)
    if (_touch_pos GREATER_EQUAL 0)
        # The enclosing block already checks that 'touch' is non-null.
        string(REPLACE "${_touch_old}" "if (touch) {" _imgui_hooks_src "${_imgui_hooks_src}")
        file(WRITE "${_imgui_cocos_hooks}" "${_imgui_hooks_src}")
    else()
        string(FIND "${_imgui_hooks_src}" "if (touch) {" _touch_done_pos)
        if (_touch_done_pos LESS 0)
            message(FATAL_ERROR "Unexpected gd-imgui-cocos touch hook; refusing to apply an unverified patch")
        endif()
    endif()

    file(READ "${_imgui_cocos_backend}" _imgui_backend_src)
    set(_TAB "\t")
    set(_NL "\n")

    # Protect against a missing/stale focus ID before dereferencing ImGui's
    # InputText state in the IME delegate.
    set(_ime_old "auto& buffer = ImGui::GetInputTextState(ImGui::GetFocusID())->TextA;")
    set(_ime_new "const auto focusID = ImGui::GetFocusID();${_NL}${_TAB}${_TAB}auto* inputState = focusID ? ImGui::GetInputTextState(focusID) : nullptr;${_NL}${_TAB}${_TAB}if (!inputState) {${_NL}${_TAB}${_TAB}${_TAB}m_text.clear();${_NL}${_TAB}${_TAB}${_TAB}return m_text.c_str();${_NL}${_TAB}${_TAB}}${_NL}${_TAB}${_TAB}const auto& buffer = inputState->TextA;")
    string(FIND "${_imgui_backend_src}" "${_ime_old}" _ime_pos)
    if (_ime_pos GREATER_EQUAL 0)
        string(REPLACE "${_ime_old}" "${_ime_new}" _imgui_backend_src "${_imgui_backend_src}")
    else()
        string(FIND "${_imgui_backend_src}" "auto* inputState = focusID ? ImGui::GetInputTextState(focusID) : nullptr;" _ime_done_pos)
        if (_ime_done_pos LESS 0)
            message(FATAL_ERROR "Unexpected gd-imgui-cocos IME delegate; refusing to apply an unverified patch")
        endif()
    endif()

    # Do not call attachWithIME unless an active ImGui InputText state exists.
    set(_attach_old "if (io.WantTextInput && !ime->isAttached()) {")
    set(_attach_new "if (io.WantTextInput && !ime->isAttached() && ImGui::GetFocusID() != 0 && ImGui::GetInputTextState(ImGui::GetFocusID())) {")
    string(FIND "${_imgui_backend_src}" "${_attach_old}" _attach_pos)
    if (_attach_pos GREATER_EQUAL 0)
        string(REPLACE "${_attach_old}" "${_attach_new}" _imgui_backend_src "${_imgui_backend_src}")
    else()
        string(FIND "${_imgui_backend_src}" "if (io.WantTextInput && !ime->isAttached() && ImGui::GetFocusID() != 0 && ImGui::GetInputTextState(ImGui::GetFocusID())) {" _attach_done_pos)
        if (_attach_done_pos LESS 0)
            message(FATAL_ERROR "Unexpected gd-imgui-cocos IME attach path; refusing to apply an unverified patch")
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
