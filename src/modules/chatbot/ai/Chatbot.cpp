#include "Chatbot.hpp"
#include "Utf8.hpp"

#include <rift.hpp>
#include <modules/config/config.hpp>
#include <modules/gui/gui.hpp>
#include <modules/gui/cocos/components/ToggleComponent.hpp>

#include <initializer_list>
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

    geode::Result<> Chatbot::loadConfig(asp::fs::PathView path) {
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

    std::string Chatbot::process(std::string const& input) {
        m_russianMode = utf8::isCyrillic(input);
        auto normalizedInput = utf8::lowercase(input);

        if (m_russianMode) {
            if (normalizedInput.find("не включи") != std::string::npos ||
                normalizedInput.find("не включай") != std::string::npos ||
                normalizedInput.find("не выключи") != std::string::npos ||
                normalizedInput.find("не выключай") != std::string::npos ||
                normalizedInput.find("не отключай") != std::string::npos) {
                return "Понял. Не буду менять эту настройку.";
            }
            if (normalizedInput.find("привет") != std::string::npos ||
                normalizedInput.find("здравствуй") != std::string::npos ||
                normalizedInput.find("добрый день") != std::string::npos) {
                return "Привет! Я Clipsy. Могу помочь с настройками Eclipse и простыми вычислениями.";
            }
            if (normalizedInput.find("как дела") != std::string::npos) {
                return "Всё в порядке, я готов помочь с настройками Eclipse.";
            }
            if (normalizedInput.find("спасибо") != std::string::npos) {
                return "Пожалуйста! Обращайся, если понадобится помощь.";
            }
            if (normalizedInput.find("кто ты") != std::string::npos) {
                return "Я Clipsy — встроенный помощник Eclipse.";
            }
            if (normalizedInput.find("что умеешь") != std::string::npos ||
                normalizedInput.find("что ты умеешь") != std::string::npos) {
                return "Я могу вычислять простые примеры, включать и выключать известные настройки Eclipse, а также сообщать их состояние.";
            }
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

        if (reply.empty()) {
            reply = m_templateEngine.generate(Intent::INVALID, emotion, fatigueLevel);
        }

        if (m_russianMode && !usedAction) {
            if (usedCombo) {
                reply = "Я распознал несколько команд, но пока не умею объединять их в одном сообщении на русском.";
            } else if (fillResult.status == SlotFillStatus::AWAITING_SLOT) {
                // The prompt was localized above.
            } else if (m_complaintIntent && intent == m_complaintIntent) {
                reply = "Понял. Опиши, что именно не работает, и я попробую помочь.";
            } else if (m_mathQueryIntent && intent == m_mathQueryIntent) {
                reply = "Напиши пример, например: 12 * (4 + 2).";
            } else {
                reply = "Я пока не умею вести свободный диалог, но понимаю основные команды на русском. Можешь попросить меня включить или выключить настройку Eclipse либо вычислить пример.";
            }
        }

        return reply;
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
