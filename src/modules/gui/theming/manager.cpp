#include "manager.hpp"
#include <filesystem>
#include <asp/fs/fs.hpp>
#include <modules/config/config.hpp>
#include <modules/gui/imgui/imgui.hpp>
#include <Geode/Loader.hpp>
#include <Geode/utils/cocos.hpp>
#include <modules/gui/blur/blur.hpp>

namespace eclipse::gui {
    static auto IMPORT_PICK_OPTIONS = geode::utils::file::FilePickOptions{
        std::nullopt, {{
            "Eclipse Themes",
            {"*.zip"}
        }}
    };

    int getDefaultThemeIndex(std::vector<ThemeMeta> const& themes) {
        #if defined(GEODE_IS_DESKTOP) || defined(GEODE_IS_ANDROID)
        static auto defaultPath = geode::Mod::get()->getResourcesDir() / "Themes" / "megaoverlay.json";
        #else
        static auto defaultPath = geode::Mod::get()->getResourcesDir() / "Themes" / "catppuccinmacchiato.json";
        #endif
        for (auto i = 0; i < themes.size(); i++) {
            if (themes[i].path == defaultPath) return i;
        }
        return 0;
    }

    ThemeManager::ThemeManager() {
        if (!loadTheme(geode::Mod::get()->getSaveDir() / "theme.json")) {
            // theme not created, load a built-in one
            auto themes = listAvailableThemes();
            if (themes.empty()) {
                // okay, we're screwed, just set the defaults
                applyValues(config::getTempStorage(), true);
                setDefaults();
                return;
            }

            // TODO: add a priority for default theme
            config::setIfEmpty("themeIndex", getDefaultThemeIndex(themes));
            auto index = config::get<int>("themeIndex", getDefaultThemeIndex(themes));
            if (index < 0 || static_cast<size_t>(index) >= themes.size()) {
                index = getDefaultThemeIndex(themes);
                config::set("themeIndex", index);
            }
            loadTheme(themes[static_cast<size_t>(index)].path);
        }
    }

    void ThemeManager::setDefaults() {
        #if defined(GEODE_IS_DESKTOP) || defined(GEODE_IS_ANDROID)
        m_renderer = RendererType::ImGui;
        m_layoutMode = imgui::LayoutMode::Tabbed;
        #else
        m_renderer = RendererType::Cocos2d;
        m_layoutMode = imgui::LayoutMode::Panel;
        #endif

#ifdef GEODE_IS_ANDROID
        m_componentTheme = imgui::ComponentTheme::MegaOverlay;
#else
        m_componentTheme = imgui::ComponentTheme::MegaHack;
#endif
        m_schemaVersion = THEME_SCHEMA_VERSION;

        m_uiScale = 1.f;
        m_borderSize = 1.f;
        m_windowRounding = 0.f;
        m_frameRounding = 4.f;
        m_windowMargin = 4.f;

        m_enableBlur = true;
        m_blurSpeed = 0.3f;
        m_blurRadius = 1.f;

        m_searchedColor = Color{ 255, 0, 0, 255 };

        // TODO: fill this after all properties are figured out
    }

    ThemeManager* ThemeManager::get() {
        static ThemeManager instance;
        return &instance;
    }

    void ThemeManager::reloadTheme() {
        auto themes = listAvailableThemes();
        if (themes.empty()) {
            applyValues(config::getTempStorage(), true);
            return setDefaults();
        }
        auto index = config::get<int>("themeIndex", getDefaultThemeIndex(themes));
        if (index < 0 || static_cast<size_t>(index) >= themes.size()) {
            index = getDefaultThemeIndex(themes);
            config::set("themeIndex", index);
        }
        if (!loadTheme(themes[static_cast<size_t>(index)].path)) {
            geode::log::warn("Failed to reload selected theme; using defaults");
            setDefaults();
            applyValues(config::getTempStorage(), true);
        }
    }

    template <typename T>
    std::optional<T> json_try_get(matjson::Value const& j, std::string_view key) {
        auto res = j[key].as<T>();
        if (res.isErr()) return std::nullopt;
        return res.unwrap();
    }

    template <typename T>
    void try_assign(T& v, matjson::Value const& j, std::string_view key) {
        auto value = json_try_get<T>(j, key);
        if (value) v = *value;
        else geode::log::warn("Failed to read \"{}\" from theme", key);
    }

    bool ThemeManager::loadTheme(asp::fs::PathView path) {
        auto res = geode::utils::file::readJson(path);
        if (res.isErr()) {
            geode::log::error("Failed to read theme file: {}", res.unwrapErr());
            return false;
        }

        auto json = std::move(res).unwrap();
#if defined(GEODE_IS_ANDROID)
        // Preserve the active Android menu mode when a color theme is selected.
        // Only read the current layout after the GUI engine has initialized it.
        auto runtimeUiInitialized = Engine::get().isInitialized();
        auto runtimeRenderer = runtimeUiInitialized ? Engine::getRendererType() : RendererType::None;
        auto runtimeLayout = runtimeUiInitialized ? m_layoutMode : imgui::LayoutMode::Tabbed;
#endif
        setDefaults();
#if defined(GEODE_IS_ANDROID)
        if (runtimeUiInitialized) {
            if (runtimeRenderer != RendererType::None) m_renderer = runtimeRenderer;
            m_layoutMode = runtimeLayout;
        }
#endif
        auto details = json["details"];

        int schemaVersion = 0;
        try_assign(schemaVersion, details, "schema");
        if (schemaVersion != THEME_SCHEMA_VERSION) return false;
        m_schemaVersion = schemaVersion;

        try_assign(m_themeName, details, "name");
        try_assign(m_themeDescription, details, "description");
        try_assign(m_themeAuthor, details, "author");

        // Theme presets control appearance only on Android. The Android PC View / Mobile View
        // selector owns the renderer, and the selected menu layout must not be changed merely
        // because the user picked a color theme.
#ifndef GEODE_IS_ANDROID
        auto renderer = json_try_get<int>(details, "renderer");
        auto layout = json_try_get<int>(details, "layout");
        if (renderer) this->setRenderer(static_cast<RendererType>(*renderer));
        if (layout) this->setLayoutMode(static_cast<imgui::LayoutMode>(*layout));
#endif
        auto theme = json_try_get<int>(details, "style");
        if (theme) this->setComponentTheme(static_cast<imgui::ComponentTheme>(*theme));

        auto other = json["other"];
        try_assign(m_uiScale, other, "uiScale");
        try_assign(m_selectedFont, other, "font");

        float fontSize = m_fontSize;
        try_assign(fontSize, other, "fontSize");
        this->setFontSize(fontSize);
        if (auto imgui = imgui::ImGuiRenderer::get()) imgui->reload();

        try_assign(m_borderSize, other, "borderSize");
        try_assign(m_framePadding, other, "framePadding");
        try_assign(m_frameRounding, other, "frameRounding");
        try_assign(m_windowMargin, other, "windowMargin");
        try_assign(m_windowRounding, other, "windowRounding");
        try_assign(m_windowPadding, other, "windowPadding");
        try_assign(m_verticalSpacing, other, "verticalSpacing");
        try_assign(m_horizontalSpacing, other, "horizontalSpacing");
        try_assign(m_verticalInnerSpacing, other, "verticalInnerSpacing");
        try_assign(m_horizontalInnerSpacing, other, "horizontalInnerSpacing");
        try_assign(m_indentSpacing, other, "indentSpacing");

        // blur
        auto blur = json["blur"];
        try_assign(m_enableBlur, blur, "blurEnabled");
        try_assign(m_blurSpeed, blur, "blurSpeed");
        try_assign(m_blurRadius, blur, "blurRadius");

        // overrides
        auto colors = json["colors"];
        try_assign(m_backgroundColor, colors, "backgroundColor");
        try_assign(m_foregroundColor, colors, "foregroundColor");
        try_assign(m_frameBackground, colors, "frameBackground");
        try_assign(m_disabledColor, colors, "disabledColor");
        try_assign(m_searchedColor, colors, "searchedColor");
        try_assign(m_borderColor, colors, "borderColor");
        try_assign(m_titleBackgroundColor, colors, "titleBackgroundColor");
        try_assign(m_titleForegroundColor, colors, "titleForegroundColor");
        try_assign(m_checkboxBackgroundColor, colors, "checkboxBackgroundColor");
        try_assign(m_checkboxCheckmarkColor, colors, "checkboxCheckmarkColor");
        try_assign(m_checkboxForegroundColor, colors, "checkboxForegroundColor");
        try_assign(m_buttonBackgroundColor, colors, "buttonBackgroundColor");
        try_assign(m_buttonForegroundColor, colors, "buttonForegroundColor");
        try_assign(m_buttonDisabledColor, colors, "buttonDisabledColor");
        try_assign(m_buttonDisabledForeground, colors, "buttonDisabledForeground");
        try_assign(m_buttonHoveredColor, colors, "buttonHoveredColor");
        try_assign(m_buttonHoveredForeground, colors, "buttonHoveredForeground");
        try_assign(m_buttonActivatedColor, colors, "buttonActivatedColor");
        try_assign(m_buttonActiveForeground, colors, "buttonActiveForeground");

        applyValues(config::getTempStorage(), true);
        return true;
    }

    void ThemeManager::saveTheme(asp::fs::PathView path) const {
        matjson::Value json = matjson::Value::object();
        this->applyValues(json);

        auto res = geode::utils::file::writeString(path, json.dump());
        if (res.isErr()) {
            geode::log::error("Failed to save theme file: {}", res.unwrapErr());
        }
    }

    void ThemeManager::saveTheme() const {
        saveTheme(geode::Mod::get()->getSaveDir() / "theme.json");
    }

    void ThemeManager::applyValues(matjson::Value& json, bool flatten) const {
        // tech debt my beloved
        matjson::Value *detailsPtr, *blurPtr, *otherPtr, *colorsPtr;
        if (flatten) {
            detailsPtr = &json;
            blurPtr = &json;
            otherPtr = &json;
            colorsPtr = &json;
        } else {
            json.set("details", matjson::Value::object());
            json.set("blur", matjson::Value::object());
            json.set("other", matjson::Value::object());
            json.set("colors", matjson::Value::object());
            detailsPtr = &json["details"];
            blurPtr = &json["blur"];
            otherPtr = &json["other"];
            colorsPtr = &json["colors"];
        }

        auto& details = *detailsPtr;
        auto& blur = *blurPtr;
        auto& other = *otherPtr;
        auto& colors = *colorsPtr;

        details["name"] = m_themeName;
        details["description"] = m_themeDescription;
        details["author"] = m_themeAuthor;
        details["renderer"] = static_cast<int>(m_renderer);
        details["layout"] = static_cast<int>(m_layoutMode);
        details["style"] = static_cast<int>(m_componentTheme);
        details["schema"] = m_schemaVersion;

        blur["blurEnabled"] = m_enableBlur;
        blur["blurSpeed"] = m_blurSpeed;
        blur["blurRadius"] = m_blurRadius;

        other["uiScale"] = m_uiScale;
        other["font"] = m_selectedFont;
        other["fontSize"] = m_fontSize;
        other["borderSize"] = m_borderSize;
        other["framePadding"] = m_framePadding;
        other["frameRounding"] = m_frameRounding;
        other["windowMargin"] = m_windowMargin;
        other["windowRounding"] = m_windowRounding;
        other["windowPadding"] = m_windowPadding;
        other["verticalSpacing"] = m_verticalSpacing;
        other["horizontalSpacing"] = m_horizontalSpacing;
        other["verticalInnerSpacing"] = m_verticalInnerSpacing;
        other["horizontalInnerSpacing"] = m_horizontalInnerSpacing;
        other["indentSpacing"] = m_indentSpacing;

        colors["backgroundColor"] = m_backgroundColor;
        colors["frameBackground"] = m_frameBackground;
        colors["foregroundColor"] = m_foregroundColor;
        colors["disabledColor"] = m_disabledColor;
        colors["searchedColor"] = m_searchedColor;
        colors["borderColor"] = m_borderColor;
        colors["titleBackgroundColor"] = m_titleBackgroundColor;
        colors["titleForegroundColor"] = m_titleForegroundColor;
        colors["checkboxBackgroundColor"] = m_checkboxBackgroundColor;
        colors["checkboxCheckmarkColor"] = m_checkboxCheckmarkColor;
        colors["checkboxForegroundColor"] = m_checkboxForegroundColor;
        colors["buttonBackgroundColor"] = m_buttonBackgroundColor;
        colors["buttonForegroundColor"] = m_buttonForegroundColor;
        colors["buttonDisabledColor"] = m_buttonDisabledColor;
        colors["buttonDisabledForeground"] = m_buttonDisabledForeground;
        colors["buttonHoveredColor"] = m_buttonHoveredColor;
        colors["buttonHoveredForeground"] = m_buttonHoveredForeground;
        colors["buttonActivatedColor"] = m_buttonActivatedColor;
        colors["buttonActiveForeground"] = m_buttonActiveForeground;

        if (flatten) { // flatten is only ever used for temp config
            json["accent"] = m_titleBackgroundColor;
            json["background"] = m_backgroundColor;
        }
    }

    bool ThemeManager::importTheme(asp::fs::PathView path) {
        return false;
    }

    void ThemeManager::exportTheme(asp::fs::PathView path) {}

    float ThemeManager::getGlobalScale() const {
        auto ret = m_uiScale * imgui::DEFAULT_SCALE;
#ifdef GEODE_IS_ANDROID
        // Android PC View should remain readable even when the optional DPI setting is off.
        // The responsive ui.scale value is calculated by ImGuiRenderer::draw() each frame.
        ret *= config::getTemp<"ui.scale", double>(1.15);
#else
        if (config::get<"interface.dpi-scaling", bool>()) {
            ret *= config::getTemp<"ui.scale", double>(1.f);
        } else {
            GEODE_MACOS(ret /= geode::utils::getDisplayFactor();)
        }
#endif
        return ret;
    }

    std::optional<ThemeMeta> ThemeManager::checkTheme(asp::fs::PathView path) {
        auto res = geode::utils::file::readJson(path);
        if (res.isErr()) {
            return std::nullopt;
        }

        auto json = res.unwrap();
        auto details = json["details"];
        auto name = json_try_get<std::string>(details, "name");
        if (!name) return std::nullopt;

        return ThemeMeta{std::move(name).value(), path};
    }

    std::vector<ThemeMeta> ThemeManager::listAvailableThemes() {
        std::vector<ThemeMeta> themes;

        auto addTheme = [&](asp::fs::PathView path) {
            auto theme = checkTheme(path);
            if (!theme) return;

            // Avoid duplicates when the directory scan finds a built-in theme
            // that was already added from the stable built-in list below.
            for (auto const& existing : themes) {
                if (existing.path == theme->path) return;
            }
            themes.push_back(std::move(*theme));
        };

        auto const resourceThemes = geode::Mod::get()->getResourcesDir() / "Themes";

        // Add bundled themes explicitly first. Directory iteration is not guaranteed
        // to return a stable order on Android, but the saved themeIndex depends on it.
        // Checking each file directly also keeps the selector populated on platforms
        // where iterating the packaged resources directory is unreliable.
        static constexpr char const* BUILT_IN_THEMES[] = {
            "catppuccinmacchiato.json",
            "gruvbox.json",
            "megahack.json",
            "megaoverlay.json",
            "openhack.json"
        };
        for (auto const* filename : BUILT_IN_THEMES) {
            addTheme(resourceThemes / filename);
        }

        auto globThemes = [&](asp::fs::PathView path) {
            auto res = asp::fs::createDirAll(path);
            if (res.isErr()) {
                geode::log::warn("Failed to create themes directory {}: {}", path, res.unwrapErr());
                return;
            }

            auto iterRes = asp::fs::iterDir(path);
            if (!iterRes) {
                geode::log::warn("Failed to list themes in {}: {}", path, iterRes.unwrapErr());
                return;
            }

            for (auto entry : iterRes.unwrap()) {
                if (entry.isErr()) continue;
                auto const& entryPath = entry.unwrap().path;
                if (entryPath.extension() != "json") continue;
                addTheme(entryPath);
            }
        };

        // Include any additional bundled themes and user-imported themes.
        globThemes(resourceThemes);
        globThemes(geode::Mod::get()->getConfigDir() / "themes");

        return themes;
    }

    void ThemeManager::applyAccentColor(Color const& color) {
        auto isDark = color.luminance() < 0.5f;
        auto foreground = isDark ? Colors::WHITE : Colors::BLACK;

        m_disabledColor = isDark ? foreground.darken(0.4f) : foreground.lighten(0.4f);
        m_titleBackgroundColor = color;
        m_titleForegroundColor = foreground;
        // m_checkboxCheckmarkColor = color;
        m_buttonBackgroundColor = color;
        m_buttonForegroundColor = foreground;
        m_buttonDisabledColor = isDark ? color.lighten(0.3f) : color.darken(0.3f);
        m_buttonDisabledForeground = isDark ? foreground.darken(0.3f) : foreground.lighten(0.3f);
        m_buttonHoveredColor = isDark ? color.lighten(0.1f) : color.darken(0.1f);
        m_buttonHoveredForeground = foreground;
        m_buttonActivatedColor = isDark ? color.lighten(0.2f) : color.darken(0.2f);
        m_buttonActiveForeground = foreground;
    }

    void ThemeManager::applyBackgroundColor(Color const& color) {
        auto isDark = color.luminance() < 0.5f;
        auto foreground = isDark ? Colors::WHITE : Colors::BLACK;

        m_backgroundColor = color;
        m_frameBackground = isDark ? color.lighten(0.1f) : color.darken(0.1f);
        m_borderColor = color.lighten(0.2f);
        m_foregroundColor = foreground;
        m_checkboxForegroundColor = foreground;
        m_checkboxBackgroundColor = color.lighten(0.1f);
    }

    void ThemeManager::setRenderer(RendererType renderer) {
        auto& engine = Engine::get();
        if (engine.isInitialized()) {
            engine.setRenderer(renderer);
        }
        m_renderer = renderer;
    }

    void ThemeManager::setLayoutMode(imgui::LayoutMode mode) {
        if (auto imgui = imgui::ImGuiRenderer::get()) {
            geode::log::debug("ThemeManager::setLayoutMode - setting new layout");
            imgui->setLayoutMode(mode);
        }
        m_layoutMode = mode;
    }

    void ThemeManager::setComponentTheme(imgui::ComponentTheme theme) {
        if (auto imgui = imgui::ImGuiRenderer::get()) {
            imgui->setComponentTheme(theme);
        }
        m_componentTheme = theme;
    }

    void ThemeManager::setSelectedFont(std::string value) {
        if (auto imgui = imgui::ImGuiRenderer::get()) {
            imgui->getFontManager().setFont(value);
        }
        m_selectedFont = std::move(value);
    }

    void ThemeManager::setSelectedFont(int index) {
        auto fonts = getFontNames();
        if (fonts.size() <= index) return;
        setSelectedFont(fonts[index]);
    }

    std::vector<std::string> ThemeManager::getFontNames() {
        auto fonts = imgui::FontManager::fetchAvailableFonts();
        std::vector<std::string> result;
        result.reserve(fonts.size());
        for (auto& font : fonts) {
            result.emplace_back(font.getName());
        }
        return result;
    }

    void ThemeManager::setFontSize(float value) {
        m_fontSize = value;
    }

    void ThemeManager::setBlurEnabled(bool value) {
        m_enableBlur = value;
        blur::toggle(value);
    }
}
