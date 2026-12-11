#include "imgui.hpp"
#include <modules/gui/imgui/touch-input.hpp>

#include <algorithm>
#include <fstream>
#include <cmath>
#include <limits>
#include <imgui-cocos.hpp>
#include <utils.hpp>
#include <asp/fs/fs.hpp>
#include <misc/cpp/imgui_stdlib.h>
#include <modules/config/config.hpp>
#include <modules/gui/gui.hpp>
#include <modules/gui/components/base-component.hpp>
#include <modules/gui/theming/manager.hpp>
#include <modules/i18n/translations.hpp>

#include "components/gruvbox/gruvbox.hpp"
#include "components/megahack/megahack.hpp"
#include "components/megaoverlay/megaoverlay.hpp"
#include "components/openhack/openhack.hpp"
#include "layouts/panel.hpp"
#include "layouts/sidebar.hpp"
#include "layouts/tabbed.hpp"

#ifdef ECLIPSE_DEBUG_BUILD
#include <modules/debug/benchmark.hpp>
#include <modules/keybinds/manager.hpp>

static bool isTracingPopupOpen = false;

void showTracingPopup() {
    using namespace eclipse;
    static auto _ = [] {
        auto& keybind = keybinds::Manager::get()->addListener("debug.tracing", [](auto evt) {
            if (evt.down) {
                isTracingPopupOpen = !isTracingPopupOpen;
                if (auto imgui = gui::imgui::ImGuiRenderer::get())
                    imgui->refreshDisplayState();
            }
        });
        keybind.setKey(keybinds::Keys::F3);
        return 0;
    }();

    if (!isTracingPopupOpen) return;

    if (ImGui::Begin("Profiler", &isTracingPopupOpen)) {
        auto& tabs = debug::Profiler::getTimes();
        ImGui::Text("Total profilers: %zu", tabs.size());
        if (ImGui::BeginTabBar("TracingTabs")) {
            for (auto const& [tab, data] : tabs) {
                auto ind = tab.find_first_of(')');
                auto name = tab.substr(ind + 1);

                if (ImGui::BeginTabItem(name.c_str())) {
                    ImGui::Text("Function: %s", name.c_str());
                    auto filename = tab.substr(1, ind);
                    ImGui::Text("File: %s", filename.c_str());

                    if (data.empty()) {
                        ImGui::Text("No data available.");
                        ImGui::EndTabItem();
                        continue;
                    }

                    std::vector<float> times;
                    times.reserve(data.size());
                    auto it = data.begin();
                    float minTime = *it;
                    float maxTime = *it;
                    while (it != data.end()) {
                        times.push_back(*it);
                        if (*it < minTime) minTime = *it;
                        if (*it > maxTime) maxTime = *it;
                        ++it;
                    }

                    // build a graph
                    auto availableSize = ImGui::GetContentRegionAvail();
                    ImGui::PlotLines("##graph", times.data(), times.size(), 0, nullptr, minTime, maxTime, ImVec2(availableSize.x, 100));

                    ImGui::Text("Average: %.3f us", debug::Profiler::averageTimeFor(tab) / 1000.f);

                    ImGui::EndTabItem();
                }
            }
            ImGui::EndTabBar();
        }
    }
    ImGui::End();
}
#endif

namespace eclipse::gui::imgui {
    bool ImGuiRenderer::s_initialized = false;

    std::string_view FontManager::FontMetadata::getName() const {
        return m_name;
    }

    ImFont* FontManager::FontMetadata::get() {
        if (m_font) return m_font;

        this->load();
        return m_font;
    }

    ImWchar const* getDefaultRange() {
        static constexpr ImWchar ranges[] = {
            0x0020, 0x00FF, // Basic Latin + Latin Supplement
            0x0100, 0x017F, // Latin Extended-A
            0,
        };
        return &ranges[0];
    }

    ImWchar const* getGlyphRange(i18n::GlyphRange range) {
        switch (range) {
            case i18n::GlyphRange::Greek: return ImGui::GetIO().Fonts->GetGlyphRangesGreek();
            case i18n::GlyphRange::Korean: return ImGui::GetIO().Fonts->GetGlyphRangesKorean();
            case i18n::GlyphRange::Japanese: return ImGui::GetIO().Fonts->GetGlyphRangesJapanese();
            case i18n::GlyphRange::ChineseFull: return ImGui::GetIO().Fonts->GetGlyphRangesChineseFull();
            case i18n::GlyphRange::ChineseSimplified: return ImGui::GetIO().Fonts->GetGlyphRangesChineseSimplifiedCommon();
            case i18n::GlyphRange::Cyrillic: return ImGui::GetIO().Fonts->GetGlyphRangesCyrillic();
            case i18n::GlyphRange::Thai: return ImGui::GetIO().Fonts->GetGlyphRangesThai();
            case i18n::GlyphRange::Vietnamese: return ImGui::GetIO().Fonts->GetGlyphRangesVietnamese();
            default: return getDefaultRange();
        }
    }

    void FontManager::FontMetadata::load() {
        // PC View can be enabled at runtime on Android. Do not touch the font
        // atlas until ImGui has created a valid context and atlas.
        if (!ImGui::GetCurrentContext()) {
            geode::log::error("Cannot load Eclipse font: ImGui context is not initialized");
            return;
        }
        auto& io = ImGui::GetIO();
        if (!io.Fonts) {
            geode::log::error("Cannot load Eclipse font: ImGui font atlas is not initialized");
            return;
        }
        if (m_font) return;

        // On Android, avoid the custom TTF file-stream path. Switching to PC View
        // initializes ImGui at runtime, and this path crashes in libc++ stream
        // destruction on 32-bit devices. Use the atlas default font instead.
#ifdef GEODE_IS_ANDROID
        if (io.Fonts->Fonts.Size > 0) {
            m_font = io.Fonts->Fonts[0];
        } else {
            m_font = io.Fonts->AddFontDefault();
        }
        return;
#endif

        auto fontSize = ThemeManager::get()->getFontSize() * DEFAULT_SCALE;
        if (!std::isfinite(fontSize) || fontSize <= 0.f) {
            geode::log::error("Invalid font size while loading {}", m_path);
            return;
        }

        std::ifstream file(m_path.c_str(), std::ios::binary);
        if (!file.is_open()) {
            geode::log::error("Failed to open font file: {}", m_path);
            return;
        }

        file.seekg(0, std::ios::end);
        auto end = file.tellg();
        if (end <= 0 || end > static_cast<std::streamoff>(std::numeric_limits<int>::max())) {
            geode::log::error("Invalid font file size: {} ({})", m_path, static_cast<long long>(static_cast<std::streamoff>(end)));
            return;
        }
        auto const size = static_cast<int>(end);
        file.seekg(0, std::ios::beg);

        // AddFontFromMemoryTTF frees owned data with ImGui's allocator. Using
        // new[] here mismatches that allocator and can crash on Android builds.
        auto* data = static_cast<unsigned char*>(IM_ALLOC(static_cast<size_t>(size)));
        if (!data) {
            geode::log::error("Not enough memory to load font: {}", m_path);
            return;
        }
        file.read(reinterpret_cast<char*>(data), static_cast<std::streamsize>(size));
        if (!file || file.gcount() != static_cast<std::streamsize>(size)) {
            geode::log::error("Failed to read font file: {}", m_path);
            IM_FREE(data);
            return;
        }

        m_font = io.Fonts->AddFontFromMemoryTTF(
            data, size, fontSize,
            nullptr, getGlyphRange(i18n::getRequiredGlyphRanges())
        );
        if (!m_font) {
            // AddFontFromMemoryTTF normally takes ownership on success only.
            IM_FREE(data);
            geode::log::error("ImGui rejected font file: {}", m_path);
        }
    }

    FontManager* FontManager::get() {
        auto imgui = ImGuiRenderer::get();
        return imgui ? &imgui->getFontManager() : nullptr;
    }

    std::vector<FontManager::FontMetadata> FontManager::fetchAvailableFonts() {
        std::vector<FontMetadata> result;
        auto globFonts = [&](asp::fs::PathView path) {
            auto res = asp::fs::createDirAll(path);
            if (!res) {
                geode::log::warn("Failed to create fonts directory {}: {}", path, res.unwrapErr());
                return;
            }

            auto iterRes = asp::fs::iterDir(path);
            if (!iterRes) {
                geode::log::warn("Failed to list fonts in {}: {}", path, iterRes.unwrapErr());
                return;
            }

            for (auto entry : iterRes.unwrap()) {
                if (entry.isErr()) continue;
                if (entry.unwrap().path.extension() != "ttf") continue;
                auto filename = entry.unwrap().path.stem().value_or(asp::fs::PathView{});
                FontMetadata font{std::string(filename), entry.unwrap().path};
                result.push_back(std::move(font));
            }
        };

        globFonts(geode::Mod::get()->getResourcesDir());
        globFonts(geode::Mod::get()->getConfigDir() / "fonts");

        return result;
    }

    void FontManager::fetchFonts() {
        m_availableFonts = fetchAvailableFonts();
    }

    std::vector<FontManager::FontMetadata> const& FontManager::getAvailableFonts() {
        return m_availableFonts;
    }

    void FontManager::init() {
        this->fetchFonts();

        // A missing/temporarily unavailable resources directory must not leave
        // getFont() indexing an empty vector. Keep the ImGui default font as a
        // safe fallback so the menu can still render.
        if (m_availableFonts.empty()) {
            geode::log::warn("No Eclipse TTF fonts were found; using ImGui default font");
            m_availableFonts.emplace_back("Default", asp::fs::Path{});
            if (ImGui::GetCurrentContext()) {
                auto& io = ImGui::GetIO();
                if (io.Fonts) {
                    auto* defaultFont = io.Fonts->Fonts.Size > 0
                        ? io.Fonts->Fonts[0]
                        : io.Fonts->AddFontDefault();
                    m_availableFonts.back().m_font = defaultFont;
                }
            }
        }

        // load all fonts
        for (auto& font : m_availableFonts) {
            font.load();
        }

        // pick current font
        this->setFont(ThemeManager::get()->getSelectedFont());
    }

    FontManager::FontMetadata& FontManager::getFont() {
        if (m_availableFonts.empty()) {
            geode::log::warn("Eclipse font list is empty; creating a default-font fallback");
            m_availableFonts.emplace_back("Default", asp::fs::Path{});
        }

        if (m_selectedFontIndex < 0 ||
            static_cast<size_t>(m_selectedFontIndex) >= m_availableFonts.size()) {
            geode::log::warn("Eclipse selected font index {} is out of range; resetting to 0", m_selectedFontIndex);
            m_selectedFontIndex = 0;
        }

        auto& font = m_availableFonts[static_cast<size_t>(m_selectedFontIndex)];
        if (!font.m_font && ImGui::GetCurrentContext()) {
            auto& io = ImGui::GetIO();
            if (io.Fonts) {
                font.m_font = io.Fonts->Fonts.Size > 0
                    ? io.Fonts->Fonts[0]
                    : io.Fonts->AddFontDefault();
            }
        }
        return font;
    }

    void FontManager::setFont(std::string_view name) {
        if (m_availableFonts.empty()) {
            geode::log::warn("Tried to select a non-existent font: {}", name);
            return;
        }

        for (int i = 0; i < m_availableFonts.size(); i++) {
            if (m_availableFonts[i].getName() != name)
                continue;

            m_selectedFontIndex = i;
            ImGui::GetIO().FontDefault = getFont().get();
            config::setTemp("fontIndex", i);
            return;
        }
    }

    void ImGuiRenderer::init() {
        if (s_initialized) return;

        // first call will initialize the layout/theme
        setLayoutMode(ThemeManager::get()->getLayoutMode());
        setComponentTheme(ThemeManager::get()->getComponentTheme());

        ImGuiCocos::get()
            .setup([this] {
                auto& io = ImGui::GetIO();
                auto& style = ImGui::GetStyle();
                io.IniFilename = nullptr;
                // disable error recovery tooltip and logs
                io.ConfigErrorRecoveryEnableTooltip = false;
                io.ConfigErrorRecoveryEnableDebugLog = false;
                style.DisplaySafeAreaPadding = ImVec2(0, 0);
                if (m_theme) m_theme->init();
                m_fontManager.init();
            })
            .draw([this] {
                if (!s_initialized) return;
#ifdef GEODE_IS_ANDROID
                // The Android touch dispatcher decides gesture ownership at
                // CCTOUCHBEGAN. While the menu is open, force it to route taps
                // to ImGui so feature-row presses are not consumed by the game.
                ImGuiCocos::get().setInputMode(
                    m_isOpened ? ImGuiCocos::InputMode::Blocking : ImGuiCocos::InputMode::Default
                );
#else
                ImGuiCocos::get().setInputMode(ImGuiCocos::InputMode::Default);
#endif
                draw();
                drawFinished();
            });

        s_initialized = true;
    }

    void ImGuiRenderer::updateTabs() {
        // init will recreate all tabs
        if (m_layout) m_layout->init();
    }

    void ImGuiRenderer::draw() {
#ifdef GEODE_IS_ANDROID
        // Use the shorter screen edge so portrait and landscape phones have
        // comparable control sizes. PC View needs a slightly larger baseline
        // on phones because its desktop-style windows otherwise look too small.
        auto const displaySize = ImGui::GetIO().DisplaySize;
        auto const shortSide = std::min(displaySize.x, displaySize.y);
        auto scale = std::clamp(shortSide / 900.f, 0.85f, 1.15f);
#else
        auto scale = ImGui::GetIO().DisplaySize.x / 1920.f;
#endif
        config::setTemp("ui.scale", scale);

        bool wantVisible = m_isOpened;

        m_insideDraw = true;
        if (m_theme) m_theme->update();
        if (m_layout) m_layout->draw();
        renderPopups();
        #ifdef ECLIPSE_DEBUG_BUILD
        showTracingPopup();
        #endif

#ifdef GEODE_IS_ANDROID
        // Keep a dedicated close control above the PC View windows. This is
        // drawn last so the menu cannot cover it on small phone screens.
        bool closeMenu = false;
        if (m_isOpened) {
            auto const displaySize = ImGui::GetIO().DisplaySize;
            auto const buttonSize = 44.f * scale;
            auto const margin = 8.f * scale;
            ImGui::SetNextWindowPos(
                ImVec2(displaySize.x - buttonSize - margin, margin),
                ImGuiCond_Always
            );
            ImGui::SetNextWindowSize(ImVec2(buttonSize, buttonSize), ImGuiCond_Always);
            ImGui::SetNextWindowBgAlpha(0.92f);
            // Keep the close control above tabs and every other PC View window.
            ImGui::SetNextWindowFocus();
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(2.f * scale, 2.f * scale));
            ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 8.f * scale);
            ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 6.f * scale);
            constexpr ImGuiWindowFlags closeFlags =
                ImGuiWindowFlags_NoDecoration |
                ImGuiWindowFlags_NoMove |
                ImGuiWindowFlags_NoSavedSettings |
                ImGuiWindowFlags_NoNav;
            if (ImGui::Begin("##eclipse-pc-view-close", nullptr, closeFlags)) {
                closeMenu = ImGui::Button("X", ImVec2(-1.f, -1.f));
                closeMenu = touchPressed(closeMenu);
            }
            ImGui::End();
            ImGui::PopStyleVar(3);
        }
        if (closeMenu) {
            toggle();
        }
#endif

        m_insideDraw = false;
        setLayoutMode(m_queuedMode);
    }

    void ImGuiRenderer::toggle() {
        m_isOpened = !m_isOpened;

        utils::updateCursorState(m_isOpened);
        m_layout->toggle(m_isOpened);
        refreshDisplayState();
    }

    bool ImGuiRenderer::isToggled() const {
        return m_isOpened;
    }

    std::unique_ptr<Layout> const& ImGuiRenderer::getLayout() const {
        return m_layout;
    }

    void ImGuiRenderer::shutdown() {
        ImGuiCocos::get().destroy();
        s_initialized = false;
    }

    void ImGuiRenderer::setLayoutMode(LayoutMode mode) {
        if (m_layout && m_layout->getMode() == mode) return;
        if (m_insideDraw) {
            // replacing layout during rendering is a bad idea
            // so we queue the change after the frame is finished
            m_queuedMode = mode;
            return;
        }
        switch (mode) {
            case LayoutMode::Tabbed:
                m_layout = std::make_unique<TabbedLayout>();
                break;
            case LayoutMode::Panel:
                m_layout = std::make_unique<PanelLayout>();
                break;
            case LayoutMode::Sidebar:
                m_layout = std::make_unique<SidebarLayout>();
                break;
        }
        m_layout->init();
        if (s_initialized) m_layout->toggle(m_isOpened);
        m_queuedMode = mode;
    }

    void ImGuiRenderer::setComponentTheme(ComponentTheme theme) {
        auto tm = ThemeManager::get();
        if (m_theme && theme == m_theme->getTheme()) return;
        switch (theme) {
            case ComponentTheme::ImGui:
                m_theme = &themes::DEFAULT_THEME;
                break;
            case ComponentTheme::MegaHack:
            default:
                m_theme = &themes::MEGAHACK_THEME;
                break;
            case ComponentTheme::MegaOverlay:
                m_theme = &themes::MEGAOVERLAY_THEME;
                break;
            case ComponentTheme::Gruvbox:
                m_theme = &themes::GRUVBOX_THEME;
                break;
            case ComponentTheme::OpenHack:
                m_theme = &themes::OPENHACK_THEME;
                break;
        }
        if (s_initialized) m_theme->init();
    }

    void ImGuiRenderer::visitComponent(Component* component) const {
        if (!m_theme) return;
        component->onUpdate();
        m_theme->visit(component);
    }

    bool ImGuiRenderer::beginWindow(std::string const& title) const {
        if (!m_theme) {
            geode::log::error("beginWindow called without initialized theme");
            return false;
        }
        return m_theme->beginWindow(title);
    }

    void ImGuiRenderer::endWindow() const {
        if (!m_theme) return;
        m_theme->endWindow();
    }

    void ImGuiRenderer::reload() const {
        ImGuiCocos::get().reload();
    }

    void ImGuiRenderer::queueAfterDrawing(Function<void()>&& func) {
        m_runAfterDrawingQueue.push_back(std::move(func));
    }

    void ImGuiRenderer::showPopup(Popup&& popup) {
        m_popups.push_back(std::move(popup));
        refreshDisplayState();
    }

    void ImGuiRenderer::drawFinished() {
        for (auto& f : m_runAfterDrawingQueue) {
            f();
        }
        m_runAfterDrawingQueue.clear();
        refreshDisplayState();
    }

    // https://stackoverflow.com/a/70073137/16349466
    void TextCentered(std::string const& text) {
        float win_width = ImGui::GetWindowSize().x;
        float text_width = ImGui::CalcTextSize(text.c_str()).x;

        // calculate the indentation that centers the text on one line, relative
        // to window left, regardless of the `ImGuiStyleVar_WindowPadding` value
        float text_indentation = (win_width - text_width) * 0.5f;

        // if text is too long to be drawn on one line, `text_indentation` can
        // become too small or even negative, so we check a minimum indentation
        float min_indentation = 20.0f;
        if (text_indentation <= min_indentation) {
            text_indentation = min_indentation;
        }

        ImGui::SameLine(text_indentation);
        ImGui::PushTextWrapPos(win_width - text_indentation);
        ImGui::TextWrapped("%s", text.c_str());
        ImGui::PopTextWrapPos();
    }

    void ImGuiRenderer::renderPopups() {
        std::vector<Popup*> toRemove;

        auto scale = ThemeManager::get()->getGlobalScale();
        constexpr float MIN_POPUP_WIDTH = 400.f;
        constexpr float MAX_POPUP_WIDTH = 600.f;
        constexpr float MIN_POPUP_HEIGHT = 1.f;
        constexpr float MAX_POPUP_HEIGHT = 800.f;

        for (auto& popup : m_popups) {
            auto popupName = fmt::format("{}##{}", popup.getTitle(), popup.getId());
            bool isOpen = false;

            ImGui::OpenPopup(popupName.c_str(), ImGuiPopupFlags_NoOpenOverExistingPopup | ImGuiPopupFlags_NoOpenOverItems);
            ImGui::SetNextWindowSizeConstraints(
                {MIN_POPUP_WIDTH * scale, MIN_POPUP_HEIGHT * scale},
                {MAX_POPUP_WIDTH * scale, MAX_POPUP_HEIGHT * scale}
            );
            if (ImGui::BeginPopupModal(popupName.c_str(), nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
                isOpen = true;
                // if (keybinds::isKeyPressed(keybinds::Keys::Escape)) {
                //     ImGui::CloseCurrentPopup();
                //     ImGui::EndPopup();
                //     toRemove.push_back(&popup);
                //     continue;
                // }

                // Main render logic

                // center text horizontally


                if (!popup.isPrompt()) {
                    TextCentered(popup.getMessage());
                    if (m_theme->button(popup.getButton1(), false)) {
                        popup.getCallback()(true);
                        toRemove.push_back(&popup);
                        ImGui::CloseCurrentPopup();
                    }
                    if (!popup.getButton2().empty()) {
                        // TODO: Make an option for same-line buttons
                        // ImGui::SameLine(0, 2);
                        if (m_theme->button(popup.getButton2(), false)) {
                            popup.getCallback()(false);
                            toRemove.push_back(&popup);
                            ImGui::CloseCurrentPopup();
                        }
                    }
                } else {
                    TextCentered(popup.getMessage());
                    ImGui::PushItemWidth(ImGui::GetWindowWidth() - 20);
                    ImGui::InputText("##prompt", &popup.getPromptValue());
                    ImGui::PopItemWidth();
                    if (m_theme->button(popup.getButton1(), false)) {
                        popup.getPromptCallback()(true, popup.getPromptValue());
                        toRemove.push_back(&popup);
                        ImGui::CloseCurrentPopup();
                    }
                    if (!popup.getButton2().empty()) {
                        // TODO: Make an option for same-line buttons
                        // ImGui::SameLine(0, 2);
                        if (m_theme->button(popup.getButton2(), false)) {
                            popup.getPromptCallback()(false, popup.getPromptValue());
                            toRemove.push_back(&popup);
                            ImGui::CloseCurrentPopup();
                        }
                    }
                }

                ImGui::EndPopup();
            }

            if (!isOpen) {
                toRemove.push_back(&popup);
            }
        }

        // remove all popups that are done (compare by id)
        m_popups.erase(std::ranges::remove_if(m_popups, [&](Popup const& p) {
            for (auto* r : toRemove) {
                if (r->getId() == p.getId()) return true;
            }
            return false;
        }).begin(), m_popups.end());
    }

    void ImGuiRenderer::refreshDisplayState() const {
        bool wantVisible = m_isOpened;
        if (m_layout) wantVisible |= m_layout->wantStayVisible();
        wantVisible |= !m_popups.empty();
        #ifdef ECLIPSE_DEBUG_BUILD
        wantVisible |= isTracingPopupOpen;
        #endif

        ImGuiCocos::get().setVisible(wantVisible);
    }
}
