// Android/iOS touch events for ImGui are handled by gd-imgui-cocos.
// Do not install a second CCTouchDispatcher::touches hook here: the previous
// FIRST_PRIORITY hook competed with the ImGui touch hook and could prevent
// ImGui widgets (including feature toggles) from receiving a consistent
// press/release sequence.
//
// Mouse keybind emulation from touchscreen taps is intentionally disabled
// here. The GUI's own touch input path must remain the single owner of touch
// dispatch while the PC View menu is open.
