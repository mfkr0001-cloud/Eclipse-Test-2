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

// Arrow controls open secondary settings popups. Use the same touch-down
// hit test as the other ImGui buttons; IsItemActivated() is not reliable for
// ArrowButton in the Android touch-input path.
inline bool touchActivated(bool normalPressed) {
    if (ImGui::GetIO().MouseSource == ImGuiMouseSource_TouchScreen) {
        return ImGui::IsItemClicked(ImGuiMouseButton_Left);
    }
    return normalPressed;
}

} // namespace eclipse::gui::imgui
