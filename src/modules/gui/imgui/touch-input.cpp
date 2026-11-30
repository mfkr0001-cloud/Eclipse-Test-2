#include <Geode/Geode.hpp>
#include <Geode/modify/CCTouchDispatcher.hpp>
#include <imgui-cocos.hpp>
#include <imgui.h>

#ifdef GEODE_IS_ANDROID
using namespace geode::prelude;

// The upstream gd-imgui-cocos touch bridge only updates ImGui's pointer
// position when cocos reports a zero mouse position. On Android this can be
// stale/non-zero, so taps reach ImGui with an old coordinate and controls do
// not activate. Always forward the current touch coordinate instead.
class $modify(EclipsePCViewTouchDispatcher, CCTouchDispatcher) {
    void touches(CCSet* touches, CCEvent* event, unsigned int type) {
        auto& backend = ImGuiCocos::get();
        if (!backend.isInitialized() || !backend.isVisible() || !touches) {
            return CCTouchDispatcher::touches(touches, event, type);
        }

        auto* touch = static_cast<CCTouch*>(touches->anyObject());
        if (!touch) {
            return CCTouchDispatcher::touches(touches, event, type);
        }

        auto& io = ImGui::GetIO();
        const auto pos = ImGuiCocos::cocosToFrame(touch->getLocation());
        io.AddMouseSourceEvent(ImGuiMouseSource_TouchScreen);
        io.AddMousePosEvent(pos.x, pos.y);

        const bool shouldCapture =
            backend.getInputMode() == ImGuiCocos::InputMode::Blocking || io.WantCaptureMouse;

        if (!shouldCapture) {
            return CCTouchDispatcher::touches(touches, event, type);
        }

        if (type == CCTOUCHBEGAN) {
            io.AddMouseButtonEvent(0, true);
        } else if (type == CCTOUCHENDED || type == CCTOUCHCANCELLED) {
            io.AddMouseButtonEvent(0, false);
        }

        // Do not dispatch captured touches to Geometry Dash. ImGui receives
        // the full begin/move/end sequence above.
    }
};
#endif
