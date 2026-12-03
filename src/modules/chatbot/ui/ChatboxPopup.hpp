#pragma once
#include <Geode/ui/Button.hpp>
#include <Geode/utils/web.hpp>

#include <string>
#include <utility>
#include <vector>

#include "MessageBubble.hpp"
#include "ThinkingIndicator.hpp"
#include "../ai/Chatbot.hpp"

namespace eclipse::ai {
    class ChatboxPopup : public geode::Popup {
    public:
        static ChatboxPopup* create();

        void addMessage(geode::ZStringView text, bool isMine);

    protected:
        bool init() override;
        void submitMessage(geode::ZStringView text);
        void generateResponse(std::string prompt);
        void showResponse(std::string reply);
        void requestRemoteReply(std::string prompt);
        void addBubble(MessageBubble* bubble, bool isMine);
        void scrollToBottom();

        void lockUI();
        void unlockUI();

    private:
        Chatbot m_chatbot;
        geode::async::TaskHolder<geode::utils::web::WebResponse> m_aiRequest;

        std::vector<geode::Ref<MessageBubble>> m_messages;
        // Recent remote conversation turns, sent to Gemini for context.
        std::vector<std::pair<std::string, std::string>> m_conversationHistory;

        geode::TextInput* m_input = nullptr;
        geode::Button* m_sendButton = nullptr;
        geode::Scrollbar* m_scrollbar = nullptr;
        geode::ScrollLayer* m_chatHistory = nullptr;
        ThinkingIndicator* m_thinkingIndicator = nullptr;

        bool m_isGenerating = false;
    };
}
