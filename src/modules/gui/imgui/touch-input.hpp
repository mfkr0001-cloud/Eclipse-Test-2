#pragma once

#include <imgui.h>

namespace eclipse::gui::imgui {

// ImGui buttons normally activate on mouse release. Android touch gestures can
// lose the release event when Cocos changes the gesture owner, so use the
// initial touch-down for touchscreen items only. Desktop behavior is unchanged.
inline bool touchPressed(bool normalPressed) {
    if (ImGui::GetIO().MouseSource == ImGuiMouseSource_TouchScreen) {
        return ImGui::IsItemClicked(ImGuiMouseButton_Left);
    }
    return normalPressed;
}

// Arrow controls open secondary settings popups. Activate them on touch-down
// instead of waiting for ImGui's mouse-release result, which can be lost when
// Android changes the Cocos touch owner during the same gesture.
inline bool touchActivated(bool normalPressed) {
    if (ImGui::GetIO().MouseSource == ImGuiMouseSource_TouchScreen) {
        return ImGui::IsItemActivated();
    }
    return normalPressed;
}

} // namespace eclipse::gui::imgui
