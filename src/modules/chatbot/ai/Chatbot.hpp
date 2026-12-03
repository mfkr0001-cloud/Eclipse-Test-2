#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <Geode/Result.hpp>

#include "Context.hpp"
#include "Emotions.hpp"
#include "Entities.hpp"
#include "Fatigue.hpp"
#include "Intents.hpp"
#include "Slots.hpp"
#include "Templates.hpp"

namespace eclipse::ai {
    class Chatbot {
    public:
        Chatbot();

        geode::Result<> loadConfig(asp::fs::PathView path);
        std::string process(std::string const& input);
        [[nodiscard]] bool isConfigured() const { return m_configLoaded; }
        [[nodiscard]] bool wasLastCommandLocal() const { return m_lastWasLocalCommand; }

        void setupActions();

    private:
        [[nodiscard]] Intent resolveIntent(Intent intent, std::span<Entity const> entities) const;
        [[nodiscard]] std::string processFreeChat(std::string const& input, std::string const& normalized) const;

    private:
        IntentRegistry m_intentRegistry;
        IntentEngine m_intentEngine;

        EmotionRegistry m_emotionRegistry;
        EmotionModel m_emotionModel;

        Context m_context;
        EntityExtractor m_entityExtractor;
        ActionRegistry m_actionRegistry;
        FatigueTracker m_fatigueTracker;
        TemplateEngine m_templateEngine;
        ComboDetector m_comboDetector;

        SlotRegistry m_slotRegistry;
        SlotFiller m_slotFiller;

        geode::utils::StringMap<std::string> m_settingNameMap;
        geode::utils::StringMap<std::string> m_settingActualNames;

        float m_emotionDecay = 0.05f;
        Intent m_mathQueryIntent = Intent::INVALID;
        Intent m_enableSettingIntent = Intent::INVALID;
        Intent m_disableSettingIntent = Intent::INVALID;
        Intent m_checkSettingStateIntent = Intent::INVALID;
        Intent m_complaintIntent = Intent::INVALID;
        bool m_russianMode = false;
        bool m_configLoaded = false;
        bool m_lastWasLocalCommand = false;
        std::string m_lastUserMessage;
        std::string m_lastAssistantMessage;
    };
}
