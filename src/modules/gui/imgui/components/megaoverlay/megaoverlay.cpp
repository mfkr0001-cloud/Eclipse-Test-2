#include "megaoverlay.hpp"

#include <imgui.h>
#include <modules/gui/gui.hpp>
#include <modules/gui/color.hpp>
#include <modules/gui/theming/manager.hpp>

namespace eclipse::gui::imgui::themes {
    bool MegaOverlay::checkbox(
        std::string const& label, bool& value, bool isSearchedFor, FunctionRef<void()> postDraw
    ) const {
        auto tm = ThemeManager::get();
        auto textColor = value ? tm->getCheckboxForegroundColor() : tm->getDisabledColor();
        auto checkboxColor = value ? tm->getCheckboxCheckmarkColor() : tm->getDisabledColor().darken(0.2f);

        // Use a regular ImGui item for hit-testing. The previous implementation
        // built a custom ItemAdd/ButtonBehavior rectangle from text metrics;
        // on Android's PC-scaled UI that rectangle could be smaller and offset
        // from the visible row, so taps changed the tooltip but not the toggle.
        ImGuiIO& io = ImGui::GetIO();
        ImGuiStyle const& style = ImGui::GetStyle();
        ImVec2 const labelSize = ImGui::CalcTextSize(label.c_str(), nullptr, true);
        ImVec2 const rowMin = ImGui::GetCursorScreenPos();
        float const rowHeight = labelSize.y + style.FramePadding.y * 2.0f;
        float const rowWidth = ImGui::GetContentRegionAvail().x;
        float const ccSize = 3.0f * io.FontGlobalScale;
        constexpr float ccPadding = 10.0f;

        ImGui::PushID(label.c_str());
        // Keep the row as a normal ImGui item for hit-testing, but react on
        // the initial touch-down. This avoids depending on Android delivering
        // a matching release event to the same ImGui item.
        ImGui::InvisibleButton("##megaoverlay-toggle", ImVec2(rowWidth, rowHeight));
        bool const pressed = ImGui::IsItemClicked(ImGuiMouseButton_Left);
        bool const hovered = ImGui::IsItemHovered();
        if (pressed)
            value = !value;

        // Keep tooltip and keybind-menu behavior attached to the row item.
        postDraw();

        ImDrawList* drawList = ImGui::GetWindowDrawList();
        ImVec2 const rowMax(rowMin.x + rowWidth, rowMin.y + rowHeight);
        if (hovered) {
            auto hoverColor = tm->getButtonHoveredBackground();
            drawList->AddRectFilled(rowMin, rowMax, static_cast<ImU32>(hoverColor), style.FrameRounding);
        }

        drawList->AddRectFilled(
            rowMin,
            ImVec2(rowMin.x + ccSize, rowMax.y),
            static_cast<ImU32>(checkboxColor),
            style.FrameRounding
        );

        auto const visibleTextColor = isSearchedFor ? tm->getSearchedColor() : textColor;
        ImVec2 const textPos(
            rowMin.x + ccSize + ccPadding,
            rowMin.y + (rowHeight - labelSize.y) * 0.5f
        );
        drawList->AddText(textPos, ImGui::GetColorU32(static_cast<ImVec4>(visibleTextColor)), label.c_str());

        ImGui::PopID();
        return pressed;
    }
}
