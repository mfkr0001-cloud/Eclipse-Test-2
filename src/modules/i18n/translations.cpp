#include "translations.hpp"

#include <Geode/utils/web.hpp>
#include <modules/config/config.hpp>
#include <modules/labels/setting.hpp>
#include <utils.hpp>
#include <asp/fs/fs.hpp>

namespace eclipse::i18n {
    using Map = geode::utils::StringMap<std::string>;
    Map g_fallback = {{"language-code", "null"}};
    Map g_translations = {{"language-code", "en_US"}, {"language-name", "English"}};

    geode::ZStringView get(geode::ZStringView key) {
        auto it = g_translations.find(key);
        if (it != g_translations.end()) {
            return it->second;
        }
        auto fallbackIt = g_fallback.find(key);
        if (fallbackIt != g_fallback.end()) {
            return fallbackIt->second;
        }
        return key;
    }

    std::string const& get_(geode::ZStringView key) {
        auto it = g_translations.find(key);
        if (it != g_translations.end()) {
            return it->second;
        }
        auto fallbackIt = g_fallback.find(key);
        if (fallbackIt != g_fallback.end()) {
            return fallbackIt->second;
        }
        static std::string keyStr;
        keyStr = key;
        return keyStr;
    }

    static std::string stringExtension(asp::fs::PathView filename) {
        // turns "en_US.lang.json" into "en_US"
        auto pos = filename.view().find_first_of('.');
        return std::string(filename.view().substr(0, pos));
    }

    static void updateLanguageCode(Map& json, asp::fs::PathView filename) {
        json.insert_or_assign("language-code", stringExtension(filename));
    }

    // Dirty hack to refresh constant strings
    void refreshStaticArrays() {
        labels::alignmentNames[0] = get("labels.alignment.top-left").data();
        labels::alignmentNames[1] = get("labels.alignment.top-center").data();
        labels::alignmentNames[2] = get("labels.alignment.top-right").data();
        labels::alignmentNames[3] = get("labels.alignment.middle-left").data();
        labels::alignmentNames[4] = get("labels.alignment.middle-center").data();
        labels::alignmentNames[5] = get("labels.alignment.middle-right").data();
        labels::alignmentNames[6] = get("labels.alignment.bottom-left").data();
        labels::alignmentNames[7] = get("labels.alignment.bottom-center").data();
        labels::alignmentNames[8] = get("labels.alignment.bottom-right").data();

        labels::fontAlignmentNames[0] = get("labels.font-alignment.left").data();
        labels::fontAlignmentNames[1] = get("labels.font-alignment.center").data();
        labels::fontAlignmentNames[2] = get("labels.font-alignment.right").data();

        for (size_t i = 0; i < labels::eventNames.size(); ++i) {
            labels::eventNames[i] = get(fmt::format("labels.events.types.{}", i)).data();
        }

        for (size_t i = 0; i < labels::visibleNames.size(); ++i) {
            labels::visibleNames[i] = get(fmt::format("labels.events.visible.{}", i)).data();
        }
    }

    void loadFallback(std::string_view code) {
        auto langs = fetchAvailableLanguages();
        auto it = std::ranges::find_if(langs, [&](auto const& lang) {
            return lang.code == code;
        });

        if (it == langs.end()) return;

        auto res = geode::utils::file::readJson(it->path);
        if (res.isErr()) return;

        auto res2 = res.unwrap().as<Map>();
        if (res2.isErr()) return;
        g_fallback = std::move(res2.unwrap());
        updateLanguageCode(g_fallback, it->path.filename().value_or(asp::fs::PathView{}));
    }

    bool setLanguage(std::string_view code) {
        auto langs = fetchAvailableLanguages();
        auto it = std::ranges::find_if(langs, [&](auto const& lang) {
            return lang.code == code;
        });

        if (it == langs.end()) return false;

        auto res = geode::utils::file::readJson(it->path);
        if (res.isErr()) return false;
        auto map = res.unwrap().as<Map>();
        if (map.isErr()) return false;

        g_translations = std::move(map.unwrap());
        updateLanguageCode(g_translations, it->path.filename().value_or(asp::fs::PathView{}));
        config::setTemp<uint64_t>("language.index", std::distance(langs.begin(), it));

        // check if current fallback is the same as the new language
        if (g_fallback["language-code"] != it->fallback)
            loadFallback(it->fallback);

        refreshStaticArrays();
        return true;
    }

    void init() {
        auto language = config::get<std::string_view>("language", DEFAULT_LANGUAGE);
        if (!setLanguage(language)) {
            // fallback to English
            setLanguage(DEFAULT_LANGUAGE);
        }

        downloadLanguages();
    }

    inline time_t getLastCheckTimestamp() {
        return geode::Mod::get()->getSavedValue<int64_t>("last-language-check", ECLIPSE_TRANSLATION_TIMESTAMP);
    }

    inline void setLastCheckTimestamp(time_t timestamp = utils::getTimestamp<utils::seconds>()) {
        geode::Mod::get()->setSavedValue<int64_t>("last-language-check", timestamp);
    }

    std::string getCurrentLanguage() {
        if (!g_translations.contains("language-code")) {
            return DEFAULT_LANGUAGE;
        }
        return g_translations["language-code"];
    }

    std::optional<LanguageMetadata> getLanguageName(asp::fs::PathView path) {
        auto res = geode::utils::file::readJson(path);
        if (res.isErr()) return std::nullopt;
        auto json = res.unwrap();

        if (!json.contains("language-name") || !json.contains("language-native")) return std::nullopt;

        auto fallback = json["language-fallback"].asString().unwrapOr(DEFAULT_LANGUAGE);
        auto charset = json["language-charset"].asString().unwrapOr("default");

        return LanguageMetadata{
            json["language-name"].asString().unwrapOrDefault(),
            stringExtension(path.filename().value_or(asp::fs::PathView{})),
            std::move(fallback),
            std::move(charset),
            path
        };
    }

    std::vector<LanguageMetadata> fetchAvailableLanguages() {
        static auto langsPath = geode::Mod::get()->getSaveDir() / "languages";
        static auto fallbackPath = geode::Mod::get()->getResourcesDir();

        std::vector<LanguageMetadata> result;
        auto globLangs = [&](asp::fs::PathView path) {

            auto res = asp::fs::createDirAll(path);
            if (!res) {
                geode::log::warn("Failed to create languages directory {}: {}", path, res.unwrapErr());
                return;
            }

            auto iter = asp::fs::iterDir(path);
            if (!iter) {
                geode::log::warn("Failed to list languages in {}: {}", path, iter.unwrapErr());
                return;
            }

            for (auto item : iter.unwrap()) {
                if (!item) continue;
                auto& entry = item.unwrap();

                auto filename = entry.path.filename().value_or(asp::fs::PathView{});
                if (filename.size() < 10 || filename.view().substr(filename.size() - 10) != ".lang.json") continue;

                auto code = filename.view().substr(0, filename.size() - 10);
                auto name = getLanguageName(entry.path);
                if (!name) continue;

                // filter out duplicates
                if (std::ranges::find_if(result, [&](auto const& lang) {
                    return lang.code == code;
                }) != result.end()) continue;

                result.push_back(std::move(*name));
            }
        };

        globLangs(langsPath);
        globLangs(fallbackPath);

        return result;
    }

    bool hasBitmapFont(std::string_view font) {
        if (font == "default") return true;

        static auto fontsPath = geode::Mod::get()->getConfigDir() / "bmfonts" / GEODE_MOD_ID;
        if (!fontsPath.join(fmt::format("font_{}.fnt", font)).exists())
            return false;

        return true;
    }

    void downloadLanguage(std::string code) {
        static auto langsPath = geode::Mod::get()->getSaveDir() / "languages";

        using namespace geode::utils;
        geode::async::runtime().spawn([](std::string code) -> arc::Future<> {
            auto res = co_await web::WebRequest()
                .get(fmt::format("https://raw.githubusercontent.com/EclipseMenu/translations/refs/heads/main/translations/{}.lang.json", code));

            if (!res.ok()) {
                co_return;
            }

            if (res.data().empty()) {
                geode::log::warn("Failed to download language file: {}", code);
                co_return;
            }

            auto res2 = asp::fs::createDirAll(langsPath);
            if (!res2) {
                geode::log::warn("Failed to create languages directory: {}", res2.unwrapErr());
                co_return;
            }

            auto path = langsPath / fmt::format("{}.lang.json", code);
            auto writeRes = res.into(path);
            if (writeRes.isErr()) {
                geode::log::warn("Failed to save language file: {}", path);
                co_return;
            }

            geode::log::debug("Downloaded language file: {}", code);
        }(std::move(code)));
    }

    geode::Result<> handleLanguageMetadata(matjson::Value metadata) {
        auto lastCheck = getLastCheckTimestamp();

        GEODE_UNWRAP_INTO(auto metadataTimestamp, metadata["timestamp"].asUInt());
        if (metadataTimestamp <= lastCheck) return geode::Ok();

        // languages is an array of locale names
        GEODE_UNWRAP_INTO(auto languages, metadata["languages"].asArray());
        for (auto const& lang : languages) {
            GEODE_UNWRAP_INTO(auto code, lang.asString());
            downloadLanguage(code);
        }

        setLastCheckTimestamp();
        return geode::Ok();
    }

    void downloadLanguages() {
        auto lastCheck = getLastCheckTimestamp();

        // our build timestamp is newer than the last check
        if (lastCheck <= ECLIPSE_TRANSLATION_TIMESTAMP) {
            // remove local languages (since they are outdated)
            geode::log::info("Removing outdated languages...");
            static auto langsPath = geode::Mod::get()->getSaveDir() / "languages";

            auto res = asp::fs::removeDirAll(langsPath);
            if (!res) {
                geode::log::warn("Failed to remove languages directory: {}", res.unwrapErr());
            }
            setLastCheckTimestamp();
            return;
        }

        // perform a check once per day
        auto now = utils::getTimestamp<utils::seconds>();
        constexpr auto day = 24 * 60 * 60;
        if (now - lastCheck < day) return;

        geode::log::info("Checking for language updates...");

        using namespace geode::utils;
        geode::async::runtime().spawn([]() -> arc::Future<> {
            auto res = co_await web::WebRequest()
                .get("https://raw.githubusercontent.com/EclipseMenu/translations/refs/heads/metadata/metadata.json");

            if (!res.ok()) {
                co_return;
            }

            auto jsonRes = res.json();
            if (jsonRes.isErr()) {
                geode::log::warn("Failed to parse language metadata");
                co_return;
            }

            (void) handleLanguageMetadata(std::move(jsonRes).unwrap());
        }());
    }

    size_t getLanguageIndex() {
        auto langs = fetchAvailableLanguages();
        auto it = std::ranges::find_if(langs, [&](auto const& lang) {
            return lang.code == config::get<std::string>("language", DEFAULT_LANGUAGE);
        });

        if (it == langs.end()) return 0;
        return std::distance(langs.begin(), it);
    }

    bool operator&(GlyphRange lhs, GlyphRange rhs) {
        return static_cast<int>(lhs) & static_cast<int>(rhs);
    }

    GlyphRange getRequiredGlyphRanges() {
        auto it = g_translations.find("language-charset");
        if (it == g_translations.end()) {
            return GlyphRange::Default;
        }

        auto& charset = it->second;
        if (charset == "greek") return GlyphRange::Greek;
        if (charset == "korean") return GlyphRange::Korean;
        if (charset == "japanese") return GlyphRange::Japanese;
        if (charset == "chinese-full") return GlyphRange::ChineseFull;
        if (charset == "chinese-simplified") return GlyphRange::ChineseSimplified;
        if (charset == "cyrillic") return GlyphRange::Cyrillic;
        if (charset == "thai") return GlyphRange::Thai;
        if (charset == "vietnamese") return GlyphRange::Vietnamese;

        return GlyphRange::Default;
    }

    std::string_view getRequiredGlyphRangesString() {
        auto it = g_translations.find("language-charset");
        if (it == g_translations.end()) {
            return "default";
        }
        return it->second;
    }

    std::vector<std::string> getAvailableLanguages() {
        auto langNames = fetchAvailableLanguages();
        auto currentLang = getCurrentLanguage();
        std::vector<std::string> langNamesVec;
        for (const auto& lang : langNames) {
            if (lang.code == currentLang) {
                langNamesVec.push_back(fmt::format("{} ({})", i18n::get("language-native"), lang.code));
                continue;
            }
            langNamesVec.push_back(fmt::format("{} ({})", lang.name, lang.code));
        }
        return langNamesVec;
    }
}
