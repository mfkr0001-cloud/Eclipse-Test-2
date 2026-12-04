#include "Chatbot.hpp"
#include "Utf8.hpp"
#include "LevelCreator.hpp"

#include <rift.hpp>
#include <asp/fs/fs.hpp>
#include <modules/config/config.hpp>
#include <modules/gui/gui.hpp>
#include <modules/gui/theming/manager.hpp>
#include <modules/gui/cocos/components/ToggleComponent.hpp>

#include <cctype>
#include <cmath>
#include <cstdlib>
#include <initializer_list>
#include <optional>
#include <sstream>
#include <string_view>

namespace eclipse::ai {
    Chatbot::Chatbot() : m_slotFiller(m_slotRegistry) {}

    static geode::Result<EntityType> entityTypeFromString(std::string_view value) {
        if (value == "NUMBER") return geode::Ok(EntityType::NUMBER);
        if (value == "MATH_EXPRESSION") return geode::Ok(EntityType::MATH_EXPRESSION);
        if (value == "SETTING_NAME") return geode::Ok(EntityType::SETTING_NAME);
        if (value == "QUOTED_STRING") return geode::Ok(EntityType::QUOTED_STRING);
        if (value == "GENERIC_TERM") return geode::Ok(EntityType::GENERIC_TERM);
        return geode::Err(fmt::format("Unknown entity_type '{}'", value));
    }

    static std::optional<std::string> resolveSettingID(
        EntityMap const& slots,
        geode::utils::StringMap<std::string> const& settingNameMap
    ) {
        auto it = slots.find("setting");
        if (it == slots.end()) {
            return std::nullopt;
        }

        std::string setting = it->second.raw;
        auto value = std::get_if<std::string>(&it->second.value);
        if (value && !value->empty()) {
            setting = *value;
        }

        auto mapIt = settingNameMap.find(setting);
        if (mapIt == settingNameMap.end()) {
            return std::nullopt;
        }

        return mapIt->second;
    }

    static std::string resolveSettingDisplayName(
        std::string const& id,
        geode::utils::StringMap<std::string> const& settingActualNames,
        geode::utils::StringMap<std::string> const& settingNameMap,
        bool russian
    ) {
        if (russian) {
            for (auto const& [alias, mappedID] : settingNameMap) {
                if (mappedID == id && utf8::isCyrillic(alias)) {
                    return alias;
                }
            }
        }

        auto actualIt = settingActualNames.find(id);
        return actualIt != settingActualNames.end() ? actualIt->second : id;
    }

    static bool containsAny(std::string_view text, std::initializer_list<std::string_view> phrases) {
        for (auto phrase : phrases) {
            if (!phrase.empty() && text.find(phrase) != std::string_view::npos) {
                return true;
            }
        }
        return false;
    }


    // Handles explicit Speedhack value commands locally. This must run before
    // the remote/free-chat fallback so Clipsy never claims success without
    // changing Eclipse's real configuration.
    static std::optional<std::string> applyClipsySpeedhack(std::string_view text, bool russian) {
        const bool mentionsSpeedhack = containsAny(text, {
            "speedhack", "speed hack", "спидхак", "спид хак"
        });
        if (!mentionsSpeedhack) return std::nullopt;

        const bool isCommand = containsAny(text, {
            "поставь", "установи", "задай", "измени", "сделай", "включи",
            "set", "change", "put", "make", "enable"
        });
        if (!isCommand) return std::nullopt;

        // Accept decimal comma as well as decimal point.
        std::string numericText(text);
        for (char& ch : numericText) {
            if (ch == ',') ch = '.';
        }

        char* end = nullptr;
        float speed = 0.f;
        bool foundNumber = false;
        for (size_t i = 0; i < numericText.size(); ++i) {
            const char ch = numericText[i];
            const bool canStartNumber = (ch >= '0' && ch <= '9') ||
                (ch == '.' && i + 1 < numericText.size() &&
                 numericText[i + 1] >= '0' && numericText[i + 1] <= '9');
            if (!canStartNumber) continue;

            speed = std::strtof(numericText.c_str() + i, &end);
            if (end != numericText.c_str() + i) {
                foundNumber = true;
                break;
            }
        }

        if (!foundNumber) {
            return russian
                ? "Укажи значение Speedhack, например: «поставь Speedhack на 1.5»."
                : "Please provide a Speedhack value, for example: “set Speedhack to 1.5”.";
        }

        if (!std::isfinite(speed) || speed < 0.0001f || speed > 1000.f) {
            return russian
                ? "Допустимое значение Speedhack — от 0.0001 до 1000."
                : "The allowed Speedhack range is 0.0001 to 1000.";
        }

        // Speedhack reads this value from Eclipse config every scheduler update.
        // Enable its hook for non-normal speed; return to 1x disables it.
        config::set("global.speedhack", static_cast<double>(speed));
        config::set("global.speedhack.toggle", speed != 1.f);
        config::save();

        return russian
            ? fmt::format("Готово! Speedhack установлен на {}x.", speed)
            : fmt::format("Done! Speedhack is set to {}x.", speed);
    }


    struct ClipsyThemePreset {
        std::string_view name;
        gui::Color accent;
        gui::Color background;
        bool glass = false;
        bool neon = false;
    };

    static std::optional<ClipsyThemePreset> resolveClipsyTheme(std::string_view text) {
        if (containsAny(text, {"стандартную тему", "тему по умолчанию", "верни стандарт", "сбрось тему",
            "default theme", "standard theme", "reset theme", "restore default"})) {
            return ClipsyThemePreset{"__default__", {}, {}};
        }

        if (containsAny(text, {"cyberpunk", "киберпанк"})) {
            return ClipsyThemePreset{"Cyberpunk", {0.96f, 0.12f, 0.62f}, {0.075f, 0.025f, 0.105f}, false, true};
        }
        if (containsAny(text, {"neon", "неон"})) {
            return ClipsyThemePreset{"Neon", {0.08f, 0.92f, 0.88f}, {0.025f, 0.045f, 0.085f}, false, true};
        }
        if (containsAny(text, {"стеклян", "glass", "glassmorphism"})) {
            return ClipsyThemePreset{"Glass", {0.30f, 0.66f, 0.98f}, {0.055f, 0.085f, 0.14f}, true, false};
        }
        if (containsAny(text, {"тёмн", "темн", "dark theme", "dark mode"})) {
            return ClipsyThemePreset{"Dark", {0.38f, 0.48f, 0.68f}, {0.045f, 0.05f, 0.065f}};
        }
        if (containsAny(text, {"красн", "red"})) {
            return ClipsyThemePreset{"Ruby", {0.91f, 0.12f, 0.19f}, {0.085f, 0.025f, 0.035f}};
        }
        if (containsAny(text, {"син", "blue"})) {
            return ClipsyThemePreset{"Ocean", {0.12f, 0.43f, 0.96f}, {0.025f, 0.045f, 0.095f}};
        }
        if (containsAny(text, {"зелён", "зелен", "green"})) {
            return ClipsyThemePreset{"Emerald", {0.10f, 0.72f, 0.39f}, {0.025f, 0.075f, 0.055f}};
        }
        if (containsAny(text, {"фиолет", "purple", "violet"})) {
            return ClipsyThemePreset{"Amethyst", {0.60f, 0.30f, 0.95f}, {0.055f, 0.03f, 0.09f}};
        }
        if (containsAny(text, {"оранж", "orange"})) {
            return ClipsyThemePreset{"Ember", {0.98f, 0.42f, 0.10f}, {0.09f, 0.045f, 0.02f}};
        }
        return std::nullopt;
    }

    static bool isThemeChangeRequest(std::string_view text) {
        return containsAny(text, {
            "сделай", "сделать", "поставь", "установи", "включи", "верни", "сбрось", "измени", "переключи",
            "make", "set", "switch", "enable", "change", "restore", "reset"
        });
    }

    static std::string applyClipsyTheme(std::string_view normalized, bool russian) {
        auto preset = resolveClipsyTheme(normalized);
        if (!preset || (!isThemeChangeRequest(normalized) &&
            !containsAny(normalized, {"верни стандартную тему", "restore default theme", "reset theme"}))) {
            return {};
        }

        auto manager = gui::ThemeManager::get();
        if (!manager) {
            return russian ? "Не удалось получить менеджер тем Eclipse." : "Could not access the Eclipse theme manager.";
        }

        if (preset->name == "__default__") {
            auto savedThemePath = geode::Mod::get()->getSaveDir() / "theme.json";
            if (savedThemePath.exists()) {
                auto removeResult = asp::fs::remove(savedThemePath);
                if (removeResult.isErr()) {
                    geode::log::error("Clipsy could not remove the saved theme: {}", removeResult.unwrapErr());
                    return russian ? "Не удалось сбросить сохранённую тему Eclipse." : "Could not reset the saved Eclipse theme.";
                }
            }

            auto themes = gui::ThemeManager::listAvailableThemes();
            #if defined(GEODE_IS_DESKTOP) || defined(GEODE_IS_ANDROID)
            auto defaultPath = geode::Mod::get()->getResourcesDir() / "Themes" / "megaoverlay.json";
            #else
            auto defaultPath = geode::Mod::get()->getResourcesDir() / "Themes" / "catppuccinmacchiato.json";
            #endif
            for (size_t i = 0; i < themes.size(); ++i) {
                if (themes[i].path == defaultPath) {
                    config::set("themeIndex", static_cast<int>(i));
                    break;
                }
            }
            manager->reloadTheme();
            return russian ? "Стандартная тема Eclipse восстановлена." : "The default Eclipse theme has been restored.";
        }

        manager->applyAccentColor(preset->accent);
        manager->applyBackgroundColor(preset->background);
        manager->setThemeName(std::string(preset->name));
        manager->setThemeDescription("Applied by Clipsy Design Control");
        manager->setThemeAuthor("Clipsy");

        if (preset->glass) {
            manager->setBlurEnabled(true);
            manager->setBlurRadius(1.6f);
            manager->setWindowRounding(12.f);
            manager->setFrameRounding(8.f);
        } else {
            manager->setWindowRounding(6.f);
            manager->setFrameRounding(5.f);
        }

        manager->saveTheme();
        return russian
            ? fmt::format("Готово! Применил тему «{}» и сохранил её. Она останется после перезапуска Geometry Dash.", preset->name)
            : fmt::format("Done! Applied the '{}' theme and saved it. It will remain after Geometry Dash restarts.", preset->name);
    }

    geode::Result<> Chatbot::loadConfig(asp::fs::PathView path) {
        m_configLoaded = false;
        m_actionRegistry.clear();
        m_settingNameMap.clear();
        m_settingActualNames.clear();

        GEODE_UNWRAP_INTO(auto json, geode::utils::file::readJson(path));

        m_mathQueryIntent = Intent::INVALID;
        m_enableSettingIntent = Intent::INVALID;
        m_disableSettingIntent = Intent::INVALID;
        m_checkSettingStateIntent = Intent::INVALID;
        m_complaintIntent = Intent::INVALID;

        // == Bot == //
        if (!json["bot"].isNull()) {
            GEODE_UNWRAP_INTO(auto baseline, json["bot"]["vad_baseline"].as<VAD>());
            GEODE_UNWRAP_INTO(auto decay, json["bot"]["vad_decay"].as<float>());
            m_emotionModel.setBaseline(baseline);
            m_emotionDecay = decay;
        }

        // == Emotions == //
        m_emotionRegistry.clear();
        m_emotionModel.clear();
        for (auto const& emotion : json["emotions"]) {
            GEODE_UNWRAP_INTO(auto name, emotion["name"].as<std::string>());
            GEODE_UNWRAP_INTO(auto vad, emotion["centroid"].as<VAD>());
            m_emotionModel.addEmotionCentroid(m_emotionRegistry.intern(name), vad);
        }

        // == Intents == //
        m_intentRegistry.clear();
        m_intentEngine.clear();
        for (auto const& intent : json["intents"]) {
            GEODE_UNWRAP_INTO(auto name, intent["name"].as<std::string>());
            GEODE_UNWRAP_INTO(auto vad, intent["vad"].as<VAD>());

            std::vector<KeywordEntry> keywordEntries;
            for (auto const& kw : intent["keywords"]) {
                GEODE_UNWRAP_INTO(auto phrases, kw["phrase"].as<std::vector<std::string>>());
                GEODE_UNWRAP_INTO(auto weight, kw["weight"].as<float>());
                keywordEntries.emplace_back(std::move(phrases), weight);
            }

            auto intentID = m_intentRegistry.intern(name);
            m_intentEngine.addIntent(intentID, std::move(keywordEntries));
            m_emotionModel.setIntentVAD(intentID, vad);

            if (name == "MATH_QUERY") m_mathQueryIntent = intentID;
            else if (name == "ENABLE_SETTING") m_enableSettingIntent = intentID;
            else if (name == "DISABLE_SETTING") m_disableSettingIntent = intentID;
            else if (name == "CHECK_SETTING_STATE") m_checkSettingStateIntent = intentID;
            else if (name == "COMPLAINT") m_complaintIntent = intentID;
        }

        // Add a small built-in Russian vocabulary. The remote config remains
        // responsible for the original English behavior, while these phrases
        // make the core actions usable without a separately translated config.
        auto addRussianKeywords = [this](Intent intent, std::initializer_list<std::string_view> phrases, float weight = 1.25f) {
            if (!intent) return;
            for (auto phrase : phrases) {
                std::vector<std::string> tokens;
                std::istringstream stream{std::string(phrase)};
                std::string token;
                while (stream >> token) tokens.push_back(utf8::lowercase(token));
                if (!tokens.empty()) {
                    m_intentEngine.addKeyword(intent, KeywordEntry::phraseOf(std::move(tokens), weight));
                }
            }
        };

        addRussianKeywords(m_mathQueryIntent, {
            "посчитай", "вычисли", "реши пример", "сколько будет", "чему равно"
        });
        addRussianKeywords(m_enableSettingIntent, {
            "включи", "включить", "включай", "активируй", "запусти", "вруби", "сделай активным"
        });
        addRussianKeywords(m_disableSettingIntent, {
            "выключи", "выключить", "выключай", "отключи", "деактивируй", "останови", "выруби"
        });
        addRussianKeywords(m_checkSettingStateIntent, {
            "включен ли", "включена ли", "включено ли", "включён ли",
            "выключен ли", "выключена ли", "выключено ли", "работает ли", "активен ли",
            "активна ли", "включен", "включена", "включено", "включён",
            "выключен", "выключена", "выключено", "выключён",
            "какое состояние", "проверь состояние", "статус"
        });
        addRussianKeywords(m_complaintIntent, {
            "не работает", "сломалось", "работает неправильно", "есть ошибка", "ошибка"
        });

        // == Slot Schemas == //
        m_slotFiller.reset();
        m_slotRegistry.clear();
        for (auto const& schemaJson : json["slot_schemas"]) {
            GEODE_UNWRAP_INTO(auto intentName, schemaJson["intent"].as<std::string>());
            GEODE_UNWRAP_INTO(auto slots, schemaJson["slots"].as<std::vector<matjson::Value>>());

            SlotSchema schema;
            schema.intent = m_intentRegistry.intern(intentName);

            for (auto const& slotJson : slots) {
                GEODE_UNWRAP_INTO(auto slotName, slotJson["name"].as<std::string>());
                GEODE_UNWRAP_INTO(auto entityTypeName, slotJson["entity_type"].as<std::string>());
                GEODE_UNWRAP_INTO(auto required, slotJson["required"].as<std::optional<bool>>());
                GEODE_UNWRAP_INTO(auto expectedType, entityTypeFromString(entityTypeName));

                std::vector<std::string> prompts;
                auto promptValue = slotJson["prompt"];
                if (promptValue.isString()) {
                    GEODE_UNWRAP_INTO(auto prompt, promptValue.as<std::string>());
                    prompts.push_back(std::move(prompt));
                } else if (promptValue.isArray()) {
                    GEODE_UNWRAP_INTO(prompts, promptValue.as<std::vector<std::string>>());
                } else {
                    return geode::Err(fmt::format(
                        "Slot schema for intent '{}' slot '{}' has invalid prompt type",
                        intentName,
                        slotName
                    ));
                }

                if (prompts.empty()) {
                    prompts.push_back(fmt::format("Could you provide '{}' ?", slotName));
                }

                schema.slots.push_back({
                    .name = std::move(slotName),
                    .prompts = std::move(prompts),
                    .expectedType = expectedType,
                    .required = required.value_or(true),
                });
            }

            m_slotRegistry.registerSchema(std::move(schema));
        }

        // == Repetition == //
        if (!json["repetition"].isNull()) {
            GEODE_UNWRAP_INTO(auto decay, json["repetition"]["decay"].as<float>());
            GEODE_UNWRAP_INTO(auto historyLength, json["repetition"]["history_length"].as<size_t>());
            m_fatigueTracker = FatigueTracker(decay, historyLength);
        }

        // == Combos == //
        m_comboDetector.clear();
        for (auto const& combo : json["combos"]) {
            GEODE_UNWRAP_INTO(auto intents, combo["intents"].as<std::vector<std::string>>());
            GEODE_UNWRAP_INTO(auto vadOverride, combo["vad_override"].as<std::optional<std::string>>());
            auto tag = fmt::format("{}", fmt::join(intents, "+"));

            std::vector<Intent> intentIDs;
            for (auto const& intentName : intents) {
                intentIDs.push_back(m_intentRegistry.intern(intentName));
            }

            m_comboDetector.registerCombo({
                .key = { .intents = std::move(intentIDs) },
                .templateTag = std::move(tag),
                .vadOverride = vadOverride ? std::make_optional(m_intentRegistry.intern(*vadOverride)) : std::nullopt
            });
        }

        // == Templates == //
        m_templateEngine.clear();
        for (auto const& [key, slot] : json["slots"]) {
            SlotPool pool;

            for (auto const& entry : slot) {
                GEODE_UNWRAP_INTO(auto emotion, entry["emotion"].as<std::string>());
                GEODE_UNWRAP_INTO(auto fatigue, entry["fatigue"].as<std::string>());
                GEODE_UNWRAP_INTO(auto words, entry["words"].as<std::vector<std::string>>());

                auto emotionID = emotion == "*" ? Emotion(Emotion::INVALID) : m_emotionRegistry.intern(emotion);
                if (fatigue == "*") {
                    pool.add(emotionID, std::move(words));
                } else {
                    auto fatigueLevel = fatigueFromString(fatigue);
                    pool.add(emotionID, fatigueLevel, std::move(words));
                }
            }

            m_templateEngine.addSlot(key, std::move(pool));
        }

        for (auto const& [key, tmplt] : json["templates"]) {
            auto intent = m_intentRegistry.intern(key);
            for (auto const& entry : tmplt) {
                GEODE_UNWRAP_INTO(auto emotion, entry["emotion"].as<std::string>());
                GEODE_UNWRAP_INTO(auto fatigue, entry["fatigue"].as<std::string>());
                GEODE_UNWRAP_INTO(auto templates, entry["templates"].as<std::vector<std::string>>());

                auto emotionID = emotion == "*" ? Emotion(Emotion::INVALID) : m_emotionRegistry.intern(emotion);
                if (fatigue == "*") {
                    m_templateEngine.addTemplate(intent, emotionID, std::move(templates));
                } else {
                    auto fatigueLevel = fatigueFromString(fatigue);
                    m_templateEngine.addTemplate(intent, emotionID, fatigueLevel, std::move(templates));
                }
            }
        }

        for (auto const& [key, tmplt] : json["combo_templates"]) {
            for (auto const& entry : tmplt) {
                GEODE_UNWRAP_INTO(auto fatigue, entry["fatigue"].as<std::string>());
                GEODE_UNWRAP_INTO(auto templates, entry["templates"].as<std::vector<std::string>>());

                auto fatigueLevel = fatigueFromString(fatigue);
                m_templateEngine.addComboTemplate(key, fatigueLevel, std::move(templates));
            }
        }

        // == Settings == //
        m_settingNameMap.clear();
        m_settingActualNames.clear();
        m_entityExtractor.setSettings({});
        auto addSettingAlias = [this](std::string alias, std::string id) {
            alias = utf8::lowercase(alias);
            m_entityExtractor.addSetting(alias);
            m_settingNameMap.insert_or_assign(std::move(alias), std::move(id));
        };

        for (auto const& [name, value] : json["known_settings"]) {
            if (value.isString()) {
                GEODE_UNWRAP_INTO(auto id, value.as<std::string>());
                addSettingAlias(name, std::move(id));
                continue;
            }

            if (value.isArray()) {
                GEODE_UNWRAP_INTO(auto aliases, value.as<std::vector<std::string>>());
                addSettingAlias(name, name);
                for (auto const& alias : aliases) {
                    addSettingAlias(alias, name);
                }
                continue;
            }

            return geode::Err(fmt::format("Invalid setting entry for '{}'", name));
        }

        GEODE_UNWRAP_INTO(m_settingActualNames, json["setting_names"].as<geode::utils::StringMap<std::string>>());

        // Common Russian names for settings whose English aliases are known.
        // Work on a copy because adding aliases mutates the underlying map.
        std::vector<std::pair<std::string, std::string>> knownAliases;
        knownAliases.reserve(m_settingNameMap.size());
        for (auto const& [alias, id] : m_settingNameMap) {
            knownAliases.emplace_back(alias, id);
        }

        for (auto const& [alias, id] : knownAliases) {
            auto normalized = utf8::lowercase(alias);
            if (normalized.find("speedhack") != std::string::npos || normalized.find("speed hack") != std::string::npos) {
                addSettingAlias("спидхак", id);
            } else if (normalized.find("noclip") != std::string::npos || normalized.find("no clip") != std::string::npos) {
                addSettingAlias("ноклип", id);
            } else if (normalized.find("jump hack") != std::string::npos || normalized.find("jumphack") != std::string::npos) {
                addSettingAlias("джампхак", id);
            } else if (normalized.find("hitbox") != std::string::npos) {
                addSettingAlias("хитбоксы", id);
            } else if (normalized.find("practice mode") != std::string::npos) {
                addSettingAlias("режим практики", id);
            }
        }

        this->setupActions();
        m_configLoaded = true;

        return geode::Ok();
    }

    static bool looksLikeStateCheck(std::string_view input) {
        auto lower = utf8::lowercase(input);

        bool queryLike = lower.find('?') != std::string::npos ||
            lower.rfind("is ", 0) == 0 ||
            lower.rfind("are ", 0) == 0 ||
            lower.find(" status") != std::string::npos ||
            lower.find(" state") != std::string::npos ||
            lower.find("currently") != std::string::npos ||
            lower.find("работает ли") != std::string::npos ||
            lower.find("активен ли") != std::string::npos ||
            lower.find("активна ли") != std::string::npos ||
            lower.find("включен") != std::string::npos ||
            lower.find("включена") != std::string::npos ||
            lower.find("включено") != std::string::npos ||
            lower.find("включён") != std::string::npos ||
            lower.find("выключен") != std::string::npos ||
            lower.find("выключена") != std::string::npos ||
            lower.find("выключено") != std::string::npos ||
            lower.find("выключён") != std::string::npos ||
            lower.find("какое состояние") != std::string::npos ||
            lower.find("проверь состояние") != std::string::npos;

        bool stateTerm = lower.find("enabled") != std::string::npos ||
            lower.find("disabled") != std::string::npos ||
            lower.find(" on") != std::string::npos ||
            lower.find(" off") != std::string::npos ||
            lower.find("status") != std::string::npos ||
            lower.find("state") != std::string::npos ||
            lower.find("включен") != std::string::npos ||
            lower.find("включена") != std::string::npos ||
            lower.find("включено") != std::string::npos ||
            lower.find("включён") != std::string::npos ||
            lower.find("выключен") != std::string::npos ||
            lower.find("выключён") != std::string::npos ||
            lower.find("выключена") != std::string::npos ||
            lower.find("выключено") != std::string::npos ||
            lower.find("работает") != std::string::npos ||
            lower.find("состояние") != std::string::npos ||
            lower.find("статус") != std::string::npos ||
            lower.find("активен") != std::string::npos ||
            lower.find("активна") != std::string::npos;

        return queryLike && stateTerm;
    }

    std::string Chatbot::processFreeChat(std::string const& input, std::string const& normalized) const {
        if (m_russianMode) {
            if (containsAny(normalized, {"привет", "здравствуй", "доброе утро", "добрый день", "добрый вечер", "хай"})) {
                return "Привет! Рад снова поболтать. Что сегодня обсудим?";
            }
            if (containsAny(normalized, {"как дела", "как ты", "как настроение", "ты в порядке"})) {
                return "У меня всё нормально: Clipsy запущен и готов работать. А у тебя как дела?";
            }
            if (containsAny(normalized, {"кто ты", "как тебя зовут", "расскажи о себе", "что ты такое"})) {
                return "Я Clipsy — встроенный помощник Eclipse. Могу общаться в пределах локального сценария и выполнять команды меню и настроек.";
            }
            if (containsAny(normalized, {"что умеешь", "что ты умеешь", "помоги", "какие команды", "что можешь"})) {
                if (m_configLoaded) {
                    return "Можем просто поговорить. Ещё я умею открывать и закрывать меню Eclipse, включать и выключать распознанные настройки, проверять их состояние и считать примеры. Например: «открой меню», «включи спидхак», «проверь ноклип».";
                }
                return "Можем поговорить. Я также могу открыть или закрыть меню Eclipse. Команды включения функций появятся после загрузки списка настроек.";
            }
            if (containsAny(normalized, {"спасибо", "благодарю", "спс"})) {
                return "Пожалуйста! Пиши, когда понадобится помощь.";
            }
            if (containsAny(normalized, {"пока", "до встречи", "увидимся", "до свидания"})) {
                return "До встречи! Я останусь доступен в Clipsy.";
            }
            if (containsAny(normalized, {"поболтаем", "давай поговорим", "поговорим", "о чём поговорить", "о чем поговорить"})) {
                return "Давай. Можем поговорить про Geometry Dash, моды, программирование или любую другую тему. С чего начнём?";
            }
            if (containsAny(normalized, {"мне скучно", "скучно", "нечего делать"})) {
                return "Тогда давай найдём тему. Хочешь обсудить Geometry Dash, идеи для модов или разработку своей игры?";
            }
            if (containsAny(normalized, {"анекдот", "шутку", "рассмеши"})) {
                return "Почему куб в Geometry Dash не опаздывает? Потому что всегда движется по расписанию уровня.";
            }
            if (containsAny(normalized, {"помнишь", "что я говорил", "о чём мы говорили", "о чем мы говорили"})) {
                if (!m_lastUserMessage.empty()) {
                    return fmt::format("Последнее сообщение от тебя было: «{}».", m_lastUserMessage);
                }
                return "Пока мы ещё ничего не успели обсудить в этой сессии.";
            }
            if (containsAny(normalized, {"почему", "расскажи подробнее", "продолжай", "и что дальше", "а дальше"})) {
                if (!m_lastAssistantMessage.empty()) {
                    return fmt::format("Могу продолжить тему. Уточни, какую часть моего ответа «{}» разобрать подробнее.", m_lastAssistantMessage);
                }
                return "Уточни, к чему относится вопрос, и я постараюсь ответить.";
            }
            if (containsAny(normalized, {"geometry dash", "геометрия даш", "геометри даш", "уровень geometry", "демон"})) {
                return "Geometry Dash — одна из тем, с которыми я связан через Eclipse. Могу помочь с функциями мода, настройками или идеями для уровня.";
            }
            if (containsAny(normalized, {"код", "программирован", "с++", "c++", "javascript", "разработка", "мод"})) {
                return "Можем обсудить разработку. Я могу помочь разобрать идею, код или ошибку, но для точного исправления лучше прислать исходный файл или лог.";
            }
            auto shortReply = normalized;
            std::erase_if(shortReply, [](unsigned char c) {
                return c < 0x80 && std::ispunct(c);
            });
            if ((shortReply == "да" || shortReply == "ага" || shortReply == "ок" ||
                shortReply == "ладно" || shortReply == "нет" || shortReply == "неа") &&
                !m_lastUserMessage.empty()) {
                return "Понял. Это ответ на предыдущую тему? Напиши пару слов, чтобы я правильно продолжил.";
            }

            return fmt::format(
                "Я прочитал: «{}». Пока я работаю без генеративной онлайн-модели, поэтому не могу отвечать на любую тему так же свободно, как ChatGPT. Но могу поддержать простой разговор и выполнять команды Eclipse.",
                input
            );
        }

        if (containsAny(normalized, {"hello", "hi", "hey", "good morning", "good evening"})) {
            return "Hey! I'm Clipsy. What would you like to talk about?";
        }
        if (containsAny(normalized, {"how are you", "how are things", "how is it going"})) {
            return "I'm running normally and ready to help. How are you doing?";
        }
        if (containsAny(normalized, {"who are you", "your name", "tell me about yourself"})) {
            return "I'm Clipsy, the assistant built into Eclipse. I can handle supported menu commands and have a limited local conversation.";
        }
        if (containsAny(normalized, {"what can you do", "help", "commands"})) {
            return "I can open or close the Eclipse menu, toggle supported settings, check their state and calculate expressions. I can also handle basic conversation.";
        }
        if (containsAny(normalized, {"thank you", "thanks"})) {
            return "You're welcome!";
        }
        if (containsAny(normalized, {"bye", "goodbye", "see you"})) {
            return "See you later!";
        }
        if (containsAny(normalized, {"tell me a joke", "make me laugh"})) {
            return "Why did the Geometry Dash cube cross the level? It was following the path of least resistance.";
        }
        if (containsAny(normalized, {"remember", "what did i say"}) && !m_lastUserMessage.empty()) {
            return fmt::format("Your previous message was: \"{}\".", m_lastUserMessage);
        }

        return fmt::format(
            "I read: \"{}\". This build is using a local dialogue system rather than a generative online model, so my open-ended answers are limited. I can still help with Eclipse menu commands and supported settings.",
            input
        );
    }

    std::string Chatbot::process(std::string const& input) {
        m_lastWasLocalCommand = false;
        m_russianMode = utf8::isCyrillic(input);
        auto normalizedInput = utf8::lowercase(input);

        auto remember = [this, &input](std::string reply) {
            m_lastUserMessage = input;
            m_lastAssistantMessage = reply;
            return reply;
        };

        if (input.empty()) {
            return remember(m_russianMode ? "Напиши сообщение, и я отвечу." : "Type a message and I'll reply.");
        }

        // A negative request must never trigger a menu action.
        if (containsAny(normalizedInput, {
            "не открывай меню", "не открывай настройки", "не закрывай меню",
            "не переключай меню", "не меняй тему", "не меняй дизайн", "не включай тему",
            "don't open menu", "do not open menu", "don't close menu", "do not close menu",
            "don't change theme", "do not change theme", "don't apply theme", "do not apply theme"
        })) {
            m_lastWasLocalCommand = true;
            return remember(m_russianMode ? "Понял. Не буду менять состояние меню." : "Understood. I won't change the menu state.");
        }


        // Apply direct Speedhack value commands locally through Eclipse config.
        if (auto speedhackReply = applyClipsySpeedhack(normalizedInput, m_russianMode)) {
            m_lastWasLocalCommand = true;
            return remember(std::move(*speedhackReply));
        }

        // Level Creator commands are processed locally and only mutate an open editor.
        if (auto creatorReply = processLevelCreatorCommand(normalizedInput, m_russianMode)) {
            m_lastWasLocalCommand = true;
            return remember(std::move(*creatorReply));
        }

        // Theme requests are local native commands: Gemini text can never apply a theme.
        if (auto themeReply = applyClipsyTheme(normalizedInput, m_russianMode); !themeReply.empty()) {
            m_lastWasLocalCommand = true;
            return remember(std::move(themeReply));
        }

        auto& engine = gui::Engine::get();
        bool checkMenuState = containsAny(normalizedInput, {
            "меню открыто", "меню закрыто", "состояние меню", "menu open", "menu status"
        });
        if (checkMenuState) {
            m_lastWasLocalCommand = true;
            if (!engine.isInitialized()) {
                return remember(m_russianMode ? "Меню Eclipse ещё не инициализировано." : "The Eclipse menu is not initialized yet.");
            }
            return remember(m_russianMode
                ? fmt::format("Меню Eclipse сейчас {}.", engine.isToggled() ? "открыто" : "закрыто")
                : fmt::format("The Eclipse menu is currently {}.", engine.isToggled() ? "open" : "closed"));
        }

        bool openMenu = containsAny(normalizedInput, {
            "открой меню", "открой мне меню", "открыть меню", "покажи меню", "покажи мне меню", "открой настройки",
            "открыть настройки", "покажи настройки", "open menu", "show menu",
            "open settings", "show settings"
        });
        bool closeMenu = containsAny(normalizedInput, {
            "закрой меню", "закрыть меню", "скрой меню", "сверни меню",
            "закрой настройки", "close menu", "hide menu", "close settings"
        });
        bool toggleMenu = containsAny(normalizedInput, {"переключи меню", "переключить меню", "toggle menu"});

        if (openMenu || closeMenu || toggleMenu) {
            m_lastWasLocalCommand = true;
            if (!engine.isInitialized()) {
                return remember(m_russianMode ? "Интерфейс Eclipse ещё не готов, поэтому я не могу управлять меню." : "The Eclipse interface is not ready, so I can't control the menu yet.");
            }

            if (toggleMenu) {
                engine.toggle();
                return remember(m_russianMode ? "Переключил состояние меню Eclipse." : "Toggled the Eclipse menu.");
            }

            bool shouldOpen = openMenu;
            if (engine.isToggled() != shouldOpen) {
                engine.toggle();
            }
            return remember(m_russianMode
                ? (shouldOpen ? "Открыл меню Eclipse." : "Закрыл меню Eclipse.")
                : (shouldOpen ? "Opened the Eclipse menu." : "Closed the Eclipse menu."));
        }

        if (m_russianMode && containsAny(normalizedInput, {
            "не включи", "не включай", "не выключи", "не выключай", "не отключай"
        })) {
            m_lastWasLocalCommand = true;
            return remember("Понял. Не буду менять эту настройку.");
        }

        // The download of chatbot.json is asynchronous. Keep Clipsy usable while
        // the first request is still in flight, then retry loading on later input.
        if (!m_configLoaded) {
            return remember(this->processFreeChat(input, normalizedInput));
        }

        auto entities = m_entityExtractor.extract(input);

        auto results = m_intentEngine.classify(input);
        Intent intent = Intent::INVALID;
        float conf = 0.f;
        if (!results.empty()) {
            intent = results[0].intent;
            conf = results[0].confidence;
        }

        for (auto const& e : entities) {
            if (e.type == EntityType::MATH_EXPRESSION) {
                intent = m_mathQueryIntent;
                conf = std::max(conf, 0.85f);
                break;
            }
        }

        if (
            m_checkSettingStateIntent &&
            looksLikeStateCheck(input) &&
            std::ranges::any_of(entities, [](Entity const& e) {
                return e.type == EntityType::SETTING_NAME;
            })
        ) {
            intent = m_checkSettingStateIntent;
            conf = std::max(conf, 0.9f);
        }

        intent = this->resolveIntent(intent, entities);

        auto hasSettingEntity = [&entities]() {
            return std::ranges::any_of(entities, [](Entity const& e) {
                return e.type == EntityType::SETTING_NAME;
            });
        };

        auto isSettingIntent = [this](Intent i) {
            return (m_enableSettingIntent && i == m_enableSettingIntent) ||
                (m_disableSettingIntent && i == m_disableSettingIntent) ||
                (m_checkSettingStateIntent && i == m_checkSettingStateIntent);
        };

        if (isSettingIntent(intent) && !hasSettingEntity()) {
            if (auto recent = m_context.findRecentEntity(EntityType::SETTING_NAME, 4)) {
                entities.push_back(*recent);
            }
        }

        auto fatigueLevel = m_fatigueTracker.record(intent, input);

        m_emotionModel.applyIntent(intent, conf);
        auto vadDelta = FatigueTracker::fatigueVadDelta(fatigueLevel);
        m_emotionModel.nudge(vadDelta);
        Emotion emotion = m_emotionModel.currentEmotion();

        SlotFillResult fillResult;
        if (m_slotFiller.isActive() && intent && intent != m_slotFiller.activeIntent()) {
            fillResult = m_slotFiller.begin(intent, entities);
        } else if (m_slotFiller.isActive()) {
            fillResult = m_slotFiller.continueFill(entities);
        } else {
            fillResult = m_slotFiller.begin(intent, entities);
        }

        std::string reply;
        bool usedCombo = false;
        bool usedAction = false;

        if (auto combo = m_comboDetector.detect(results, 0.15f)) {
            usedCombo = true;
            if (combo->get().vadOverride) {
                m_emotionModel.applyIntent(*combo->get().vadOverride, 1.0f);
            }
            reply = m_templateEngine.generateCombo(combo->get().templateTag, emotion, fatigueLevel);
        } else if (fillResult.status == SlotFillStatus::AWAITING_SLOT) {
            reply = fillResult.nextPrompt;
            if (m_russianMode) {
                if (m_slotFiller.activeIntent() == m_enableSettingIntent) reply = "Какую настройку включить?";
                else if (m_slotFiller.activeIntent() == m_disableSettingIntent) reply = "Какую настройку выключить?";
                else if (m_slotFiller.activeIntent() == m_checkSettingStateIntent) reply = "Состояние какой настройки проверить?";
                else if (m_slotFiller.activeIntent() == m_mathQueryIntent) reply = "Какой пример нужно вычислить?";
            }
        } else if (fillResult.status == SlotFillStatus::COMPLETE) {
            m_slotFiller.reset();

            if (auto actionResult = m_actionRegistry.dispatch(fillResult.intent, fillResult.filled)) {
                usedAction = true;
                reply = actionResult->response;
                if (!actionResult->success) {
                    m_emotionModel.applyIntent(m_complaintIntent, 0.5f);
                }
            } else {
                reply = m_templateEngine.generate(intent, emotion, fatigueLevel);
            }
        }

        m_context.addEntry({ input, entities, intent });
        m_emotionModel.decay(m_emotionDecay);
        m_fatigueTracker.decay();

        if (!usedAction && fillResult.status != SlotFillStatus::AWAITING_SLOT) {
            if (usedCombo) {
                reply = m_russianMode
                    ? "Я распознал несколько команд. Пока выполняй команды по одной."
                    : "I recognized multiple commands. For now, please send one command at a time.";
            } else {
                reply = this->processFreeChat(input, normalizedInput);
            }
        } else if (reply.empty()) {
            reply = this->processFreeChat(input, normalizedInput);
        }

        m_lastWasLocalCommand = usedAction || fillResult.status == SlotFillStatus::AWAITING_SLOT || usedCombo;
        return remember(std::move(reply));
    }

    void Chatbot::setupActions() {
        if (m_mathQueryIntent) {
            m_actionRegistry.registerAction(m_mathQueryIntent, [this](EntityMap const& slots) -> ActionResult {
                auto it = slots.find("expression");
                if (it == slots.end()) {
                    return { m_russianMode ? "Мне нужно выражение, которое нужно вычислить." : "I still need the expression to evaluate.", false };
                }

                auto res = rift::evaluate(it->second.raw);
                if (!res) {
                    return { m_russianMode ? "Не получилось вычислить это выражение." : "Sorry, I'm bad at math", false };
                }

                return { m_russianMode ? fmt::format("Ответ: {}.", *res) : fmt::format("The answer is {}.", *res), true };
            });
        }

        if (m_enableSettingIntent) {
            m_actionRegistry.registerAction(
                m_enableSettingIntent,
                [this](EntityMap const& slots) -> ActionResult {
                    auto setting = resolveSettingID(slots, m_settingNameMap);
                    if (!setting) {
                        return { m_russianMode ? "Какую настройку включить?" : "What setting would you like to enable?", false };
                    }

                    std::string actualName = resolveSettingDisplayName(
                        *setting, m_settingActualNames, m_settingNameMap, m_russianMode
                    );

                    if (config::get<bool>(*setting, false)) {
                        return { m_russianMode ? fmt::format("{} уже включена.", actualName) : fmt::format("{} is already enabled.", actualName), true };
                    }

                    config::set(*setting, true);

                    return { m_russianMode ? fmt::format("{} включена.", actualName) : fmt::format("{} enabled.", actualName), true };
                }
            );
        }

        if (m_disableSettingIntent) {
            m_actionRegistry.registerAction(
                m_disableSettingIntent,
                [this](EntityMap const& slots) -> ActionResult {
                    auto setting = resolveSettingID(slots, m_settingNameMap);
                    if (!setting) {
                        return { m_russianMode ? "Какую настройку выключить?" : "What setting would you like to disable?", false };
                    }

                    std::string actualName = resolveSettingDisplayName(
                        *setting, m_settingActualNames, m_settingNameMap, m_russianMode
                    );

                    if (!config::get<bool>(*setting, false)) {
                        return { m_russianMode ? fmt::format("{} уже выключена.", actualName) : fmt::format("{} is already disabled.", actualName), true };
                    }

                    config::set(*setting, false);

                    return { m_russianMode ? fmt::format("{} выключена.", actualName) : fmt::format("{} disabled.", actualName), true };
                }
            );
        }

        if (m_checkSettingStateIntent) {
            m_actionRegistry.registerAction(
                m_checkSettingStateIntent,
                [this](EntityMap const& slots) -> ActionResult {
                    auto setting = resolveSettingID(slots, m_settingNameMap);
                    if (!setting) {
                        return { m_russianMode ? "Состояние какой настройки проверить?" : "Which setting's state would you like to check?", false };
                    }

                    std::string actualName = resolveSettingDisplayName(
                        *setting, m_settingActualNames, m_settingNameMap, m_russianMode
                    );

                    bool enabled = config::get<bool>(*setting, false);
                    return { m_russianMode
                        ? fmt::format("{} сейчас {}.", actualName, enabled ? "включена" : "выключена")
                        : fmt::format("{} is currently {}.", actualName, enabled ? "enabled" : "disabled"), true };
                }
            );
        }
    }

    Intent Chatbot::resolveIntent(Intent intent, std::span<Entity const> entities) const {
        if (
            m_mathQueryIntent == Intent::INVALID &&
            m_enableSettingIntent == Intent::INVALID &&
            m_disableSettingIntent == Intent::INVALID &&
            m_checkSettingStateIntent == Intent::INVALID
        ) {
            return intent;
        }

        if (intent) {
            return intent;
        }

        auto hasEntityType = [entities](EntityType type) {
            return std::ranges::any_of(entities, [type](Entity const& e) {
                return e.type == type;
            });
        };

        bool hasMathExpression = hasEntityType(EntityType::MATH_EXPRESSION);
        bool hasSettingName = hasEntityType(EntityType::SETTING_NAME);

        auto resolveSettingFromRecentIntent = [this, hasSettingName](Intent intent) -> Intent {
            if (!hasSettingName || !intent || !m_context.containsIntent(intent, 2)) {
                return Intent::INVALID;
            }
            if (m_checkSettingStateIntent) {
                return m_checkSettingStateIntent;
            }
            return intent;
        };

        if (m_mathQueryIntent && hasMathExpression && m_context.containsIntent(m_mathQueryIntent, 2)) {
            return m_mathQueryIntent;
        }

        if (Intent resolvedEnable = resolveSettingFromRecentIntent(m_enableSettingIntent)) {
            return resolvedEnable;
        }

        if (Intent resolvedDisable = resolveSettingFromRecentIntent(m_disableSettingIntent)) {
            return resolvedDisable;
        }

        if (m_checkSettingStateIntent && hasSettingName) {
            return m_checkSettingStateIntent;
        }

        return intent;
    }
}
