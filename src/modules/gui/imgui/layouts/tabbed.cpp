#include "tabbed.hpp"
#include <utils.hpp>
#include <modules/config/config.hpp>
#include <modules/gui/gui.hpp>
#include <modules/gui/components/base-component.hpp>
#include <modules/gui/imgui/imgui.hpp>
#include <modules/gui/theming/manager.hpp>

namespace eclipse::gui::imgui {

    void TabbedLayout::init() {
        m_windows.clear();

        // Load tabs
        auto& tabs = Engine::get().getTabs();
        m_windows.reserve(tabs.size());
        for (auto& tab : tabs) {
            m_windows.emplace_back(tab.getTitle(), [tab = &tab] {
                for (auto& component : tab->getComponents()) {
                    if (component->getFlags() & ComponentFlags::DisableTabbed) continue;
                    ImGuiRenderer::get()->visitComponent(component.get());
                }
            });
        }

        // Load saved window states
        {
            auto windowStates = config::get("windows", std::vector<matjson::Value>());
            for (auto &windowState: windowStates) {
                auto title = windowState["title"].as<std::string>().unwrapOrDefault();
                auto window = std::ranges::find_if(m_windows, [&title](Window const& w) {
                    return w.getTitle() == title;
                });
                if (window != m_windows.end()) {
                    window->applyJson(windowState);
                    window->setDrawPosition(window->getPosition());
                }
            }
        }

        m_preloadStep = config::get("menu.animateWindows", true) ? 0 : 2;
    }

    bool TabbedLayout::shouldRender() const {
        return Engine::get().isToggled() || wantStayVisible();
    }

    bool TabbedLayout::wantStayVisible() const {
        return !m_actions.empty() || m_preloadStep < 2;
    }

    void TabbedLayout::draw() {
        switch (m_preloadStep) {
            case 0:
                // Render windows once, to get the correct size
                ImGui::GetStyle().Alpha = 0.f;
                ImGui::GetStyle().WindowShadowSize = 0.f;
                for (auto &window: m_windows) {
                    window.draw();
                }
                // Load saved window states
                {
                    auto windowStates = config::get("windows", std::vector<matjson::Value>());
                    for (auto& windowState: windowStates) {
                        auto title = windowState["title"].as<std::string>().unwrapOrDefault();
                        auto window = std::ranges::find_if(m_windows, [&title](Window const& window) {
                            return window.getTitle() == title;
                        });
                        if (window != m_windows.end()) {
                            window->applyJson(windowState);
                        }
                    }
                }
                m_preloadStep = 1;
                return;
            case 1:
                // Move windows outside the screen to prepare for animation
                for (auto& window : m_windows) {
                    window.draw();
                    window.setDrawPosition(randomWindowPosition(window));
                }
                ImGui::GetStyle().Alpha = 1.f;
                m_preloadStep = 2;
                return;
            default:
                break;
        }

        // Run move actions
        auto deltaTime = ImGui::GetIO().DeltaTime;
        for (auto const& action : m_actions)
            action->update(deltaTime);

        // Remove finished actions
        std::erase_if(m_actions, [](auto& action) {
            return action->isFinished();
        });

        if (!shouldRender()) return;

        // Render windows
        for (auto& window : m_windows) {
            window.draw();
        }

        // Auto reset window positions
        auto isDragging = config::getTemp<"draggingWindow">(false);
        auto stackEnabled = config::get<"menu.stackWindows", bool>(true);
        if (m_actions.empty() && !isDragging && stackEnabled)
            stackWindows();

        // Reset dragging state
        config::setTemp("draggingWindow", false);

        if (m_actions.empty()) {
            m_canForceKeyboardFocus = false;
        }
    }

    void TabbedLayout::toggle(bool state) {
        m_canForceKeyboardFocus = state;

        if (!state) {
            // Save window states
            std::vector<matjson::Value> windowStates;
            for (auto& window : m_windows) {
                windowStates.push_back(window);
            }
            config::set("windows", windowStates);
        }

        if (config::get<bool>("menu.animateWindows", true)) {
            double duration = config::get("menu.animationDuration", 0.3);
            auto easingType = config::get("menu.animationEasingType", animation::Easing::Quadratic);
            auto easingMode = config::get("menu.animationEasingMode", animation::EasingMode::EaseInOut);
            auto easing = animation::getEasingFunction(easingType, easingMode);

            for (auto& window : m_windows) {
                auto target = state ? window.getPosition() : randomWindowPosition(window);
                m_actions.push_back(window.animateTo(target, duration, easing));
            }
        }
    }

    /// @brief Calculate a random window position outside the screen.
    ImVec2 TabbedLayout::randomWindowPosition(Window const& window) {
        // Calculate target position randomly to be outside the screen
        auto screenSize = ImGui::GetIO().DisplaySize;
        auto windowSize = window.getSize();
        ImVec2 target;

        // Pick a random side of the screen
        switch (utils::random(3)) {
            case 0:
                target = ImVec2(utils::random(screenSize.x - windowSize.x), -windowSize.y);
                break;
            case 1:
                target = ImVec2(utils::random(screenSize.x - windowSize.x), screenSize.y);
                break;
            case 2:
                target = ImVec2(-windowSize.x, utils::random(screenSize.y - windowSize.y));
                break;
            default:
                target = ImVec2(screenSize.x, utils::random(screenSize.y - windowSize.y));
                break;
        }

        return target;
    }

    /// @brief Auto-stacks windows on screen.
    std::vector<std::pair<Window*, ImVec2>> TabbedLayout::getStackedPositions() {
        auto const firstColumnLock = config::get<"menu.lockFirstColumn", bool>(false);
        auto tm = ThemeManager::get();
        auto const scale = tm->getGlobalScale();
        auto const margin = tm->getWindowMargin() * scale;
        ImVec2 const screenSize = ImGui::GetIO().DisplaySize;
        float const windowWidth = Window::getLayoutWindowWidth(scale);
        auto const columns = std::max(1, static_cast<int>(
            (screenSize.x - margin) / (windowWidth + margin)
        ));

        float freeSpace = margin;
        if (config::get<"menu.horizontallyCenter", bool>(true)) {
            freeSpace += (screenSize.x - margin - (columns * (windowWidth + margin))) * 0.5f;
        }

        std::vector<std::pair<Window*, ImVec2>> positions;
        positions.reserve(m_windows.size());
        std::vector<float> heights(columns, margin);
        std::vector<Window*> placed;
        placed.reserve(m_windows.size());

        auto findWindow = [this](std::string_view id) -> Window* {
            auto it = std::ranges::find_if(m_windows, [id](Window const& window) {
                return window.getTitle() == id;
            });
            return it == m_windows.end() ? nullptr : &(*it);
        };

        auto placeInColumn = [&](Window* window, int column) {
            if (!window) return;
            column = std::clamp(column, 0, columns - 1);
            positions.emplace_back(window, ImVec2(
                freeSpace + static_cast<float>(column) * (windowWidth + margin),
                heights[column]
            ));
            heights[column] += window->getSize().y + margin;
            placed.push_back(window);
        };

        // Keep the eight primary tabs in their intended left-to-right order.
        // This is the reference PC View arrangement: Global, Level, Bypass,
        // Player, Bot, Creator, Labels, Shortcuts.
        static constexpr std::array<std::string_view, 8> PrimaryTabs = {
            "tab.global", "tab.level", "tab.bypass", "tab.player",
            "tab.bot", "tab.creator", "tab.labels", "tab.shortcuts"
        };

        if (firstColumnLock) {
            // Preserve the optional locked first column behavior.
            for (auto id : {std::string_view("tab.interface"), std::string_view("tab.keybinds"), std::string_view("tab.recorder")}) {
                placeInColumn(findWindow(id), 0);
            }
            for (size_t i = 0; i < PrimaryTabs.size(); ++i) {
                auto* window = findWindow(PrimaryTabs[i]);
                if (!window) continue;
                int column = columns > 1 ? 1 + static_cast<int>(i) % (columns - 1) : 0;
                placeInColumn(window, column);
            }
        } else {
            for (size_t i = 0; i < PrimaryTabs.size(); ++i) {
                auto* window = findWindow(PrimaryTabs[i]);
                if (!window) continue;
                int column = static_cast<int>(i);
                if (column >= columns) {
                    auto min = std::ranges::min_element(heights);
                    column = static_cast<int>(std::distance(heights.begin(), min));
                }
                placeInColumn(window, column);
            }

            // These built-in panels belong directly below their matching
            // primary columns, rather than being sent to the shortest column.
            placeInColumn(findWindow("tab.keybinds"), 4); // below Bot
            placeInColumn(findWindow("tab.interface"), 5); // below Creator
            placeInColumn(findWindow("tab.recorder"), 7); // below Shortcuts
        }

        // Third-party tabs are placed in whichever column currently has the
        // least content, without disturbing the fixed built-in arrangement.
        for (auto& window : m_windows) {
            if (std::ranges::find(placed, &window) != placed.end()) continue;
            auto min = std::ranges::min_element(heights);
            auto column = static_cast<int>(std::distance(heights.begin(), min));
            placeInColumn(&window, column);
        }

        return positions;
    }

    void TabbedLayout::stackWindows() {
        double duration = config::get<"menu.animationDuration", double>(0.3);
        auto easingType = config::get<"menu.animationEasingType", animation::Easing>(animation::Easing::Quadratic);
        auto easingMode = config::get<"menu.animationEasingMode", animation::EasingMode>(animation::EasingMode::EaseInOut);
        auto easing = animation::getEasingFunction(easingType, easingMode);

        for (auto& [window, target] : getStackedPositions()) {
            // Check if the window is already in the correct position
            if (window->getPosition().x == target.x && window->getPosition().y == target.y)
                continue;

            m_actions.push_back(window->animateTo(target, duration, easing, true));
        }
    }
}
