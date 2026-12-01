#include <Geode/Geode.hpp>
#include <Geode/modify/CCTouchDispatcher.hpp>
#include <imgui-cocos.hpp>
#include <imgui.h>

#if defined(GEODE_IS_ANDROID)

using namespace geode::prelude;

namespace eclipse::gui::imgui {
    namespace {
        ImVec2 s_lastTouchPosition{};
        bool s_hasTouchPosition = false;
    }

    void setTouchPosition(ImVec2 const& position) {
        s_lastTouchPosition = position;
        s_hasTouchPosition = true;
    }

    // Called from ImGuiRenderer's draw callback, after gd-imgui-cocos has
    // started the ImGui frame. This makes the current finger position win over
    // any stale system-mouse position supplied by the backend.
    void applyTouchPosition() {
        if (s_hasTouchPosition) {
            ImGui::GetIO().MousePos = s_lastTouchPosition;
        }
    }
}

class $modify(EclipseImGuiTouchDispatcher, cocos2d::CCTouchDispatcher) {
    void touches(cocos2d::CCSet* touches, cocos2d::CCEvent* event, unsigned int type) {
        auto& bridge = ImGuiCocos::get();
        if (!bridge.isInitialized() || !touches) {
            return CCTouchDispatcher::touches(touches, event, type);
        }

        auto* touch = static_cast<cocos2d::CCTouch*>(touches->anyObject());
        if (!touch) {
            return CCTouchDispatcher::touches(touches, event, type);
        }

        auto& io = ImGui::GetIO();
        const auto pos = ImGuiCocos::cocosToFrame(touch->getLocation());
        eclipse::gui::imgui::setTouchPosition(pos);

        io.AddMouseSourceEvent(ImGuiMouseSource_TouchScreen);
        io.AddMousePosEvent(pos.x, pos.y);

        const bool blockGameInput =
            bridge.isVisible() &&
            bridge.getInputMode() == ImGuiCocos::InputMode::Blocking;

        if (io.WantCaptureMouse || blockGameInput) {
            if (type == cocos2d::CCTOUCHBEGAN) {
                io.AddMouseSourceEvent(ImGuiMouseSource_TouchScreen);
                io.AddMouseButtonEvent(0, true);
            } else if (type == cocos2d::CCTOUCHENDED || type == cocos2d::CCTOUCHCANCELLED) {
                io.AddMouseSourceEvent(ImGuiMouseSource_TouchScreen);
                io.AddMouseButtonEvent(0, false);
            }

            // Cancel any Cocos touch that began before ImGui started capturing.
            if (type == cocos2d::CCTOUCHMOVED) {
                CCTouchDispatcher::touches(touches, event, cocos2d::CCTOUCHCANCELLED);
            }
            return;
        }

        // Keep the ImGui mouse button released while touches are passed to GD.
        if (type != cocos2d::CCTOUCHMOVED) {
            io.AddMouseSourceEvent(ImGuiMouseSource_TouchScreen);
            io.AddMouseButtonEvent(0, false);
        }
        CCTouchDispatcher::touches(touches, event, type);
    }
};

#endif
