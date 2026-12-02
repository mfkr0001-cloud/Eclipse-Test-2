#include "ChatboxPopup.hpp"

using namespace geode::prelude;

namespace eclipse::ai {
    ChatboxPopup* ChatboxPopup::create() {
        auto ret = new ChatboxPopup();
        if (ret->init()) {
            ret->autorelease();
            return ret;
        }
        delete ret;
        return nullptr;
    }

    void ChatboxPopup::addMessage(ZStringView text, bool isMine) {
        auto bubble = MessageBubble::create(text, isMine);
        if (!bubble) return;
        this->addBubble(bubble, isMine);
    }

    void ChatboxPopup::addBubble(MessageBubble* bubble, bool isMine) {
        if (!bubble || !m_chatHistory) return;

        auto row = CCNode::create();
        if (!row) return;

        // Every message gets a full-width row. This keeps assistant bubbles on
        // the left and user bubbles on the right without changing vertical order.
        auto rowWidth = m_chatHistory->getContentSize().width;
        auto bubbleSize = bubble->getContentSize();
        row->setContentSize({rowWidth, bubbleSize.height});

        bubble->setAnchorPoint(isMine ? CCPoint{1.f, 0.f} : CCPoint{0.f, 0.f});
        bubble->setPosition(isMine
            ? CCPoint{rowWidth - 4.f, 0.f}
            : CCPoint{4.f, 0.f});
        row->addChild(bubble);

        m_messages.push_back(bubble);
        m_chatHistory->m_contentLayer->addChild(row);
        this->scrollToBottom();
    }

    void ChatboxPopup::scrollToBottom() {
        if (!m_chatHistory || !m_chatHistory->m_contentLayer) return;
        m_chatHistory->m_contentLayer->updateLayout();
        // Keep the newest messages visible when the history is taller than the viewport.
        // Short histories are centered by the layout below.
        m_chatHistory->m_contentLayer->setPositionY(0.f);
    }

    bool ChatboxPopup::init() {
        if (!Popup::init(200.f, 260.f, "geode.loader/GE_square03.png")) {
            return false;
        }

        this->setID("chatbox-popup"_spr);

        m_input = TextInput::create(150.f, "Напиши сообщение...", "clipsyFont.fnt"_spr);
        if (!m_input) return false;

        m_chatHistory = ScrollLayer::create({170.f, 205.f});
        if (!m_chatHistory) return false;

        m_scrollbar = Scrollbar::create(m_chatHistory);
        if (!m_scrollbar) return false;

        auto sendButtonIcon = CCSprite::createWithSpriteFrameName("d_sign_img_02_001.png");
        if (!sendButtonIcon) return false;

        sendButtonIcon->setRotation(-90.f);
        auto sendButtonBase = EditorButtonSprite::create(sendButtonIcon, EditorBaseColor::Green, EditorBaseSize::Normal);
        if (!sendButtonBase) return false;

        sendButtonBase->setScale(0.8f);
        sendButtonIcon->setScale(1.f);

        m_sendButton = Button::createWithNode(sendButtonBase, [this](Button*) {
            this->submitMessage(m_input->getString());
        });
        if (!m_sendButton) return false;

        // Text allows regular punctuation and UTF-8 input; the custom font
        // provides the Cyrillic glyphs used by the chat.
        m_input->setCommonFilter(CommonFilter::Text);
        this->addEventListener(KeyboardInputEvent(KEY_Enter), [this](KeyboardInputData& event) {
            if (event.action == KeyboardInputData::Action::Release && m_input->isFocused()) {
                this->submitMessage(m_input->getString());
                m_input->unfocus();
            }
        });

        m_input->setAnchorPoint({0.f, 0.f});
        m_scrollbar->setAnchorPoint({1.f, 1.f});

        m_thinkingIndicator = ThinkingIndicator::create();
        if (!m_thinkingIndicator) return false;
        m_thinkingIndicator->setZOrder(10);
        m_chatHistory->m_contentLayer->addChild(m_thinkingIndicator);

        m_chatHistory->m_contentLayer->setLayout(
            SimpleAxisLayout::create(Axis::Column)
                ->setGap(6.f)
                ->ignoreInvisibleChildren(false)
                // Center the message stack while it fits in the chat window.
                // Grow keeps the full history scrollable once it becomes taller than the window.
                ->setMainAxisAlignment(MainAxisAlignment::Center)
                ->setMainAxisScaling(AxisScaling::Grow)
                ->setCrossAxisAlignment(CrossAxisAlignment::Start)
        );

        m_input->setID("input-box");
        m_chatHistory->setID("chat-history");
        m_scrollbar->setID("scrollbar");
        m_sendButton->setID("send-button");
        m_thinkingIndicator->setID("thinking-indicator");

        m_mainLayer->addChildAtPosition(m_input, Anchor::BottomLeft, {10.f, 10.f});
        m_mainLayer->addChildAtPosition(m_chatHistory, Anchor::BottomLeft, {10.f, 45.f});
        m_mainLayer->addChildAtPosition(m_scrollbar, Anchor::TopRight, {-8.f, -10.f});
        m_mainLayer->addChildAtPosition(m_sendButton, Anchor::BottomRight, {-22.5f, 25.f});

        // chatbot.json is downloaded asynchronously by updater.cpp. Do not
        // prevent the popup from opening while the first download is pending.
        auto configResult = m_chatbot.loadConfig(Mod::get()->getSaveDir() / "chatbot.json");
        if (!configResult) {
            log::warn("Clipsy config is not ready; using local conversation mode: {}", configResult.unwrapErr());
        }

        this->addMessage(
            "Привет! Я Clipsy. Можешь просто написать мне или попросить управлять меню Eclipse.",
            false
        );

        return true;
    }

    void ChatboxPopup::submitMessage(ZStringView text) {
        if (m_isGenerating || text.empty()) return;

        // Retry after the asynchronous configuration download has had time to finish.
        if (!m_chatbot.isConfigured()) {
            auto configResult = m_chatbot.loadConfig(Mod::get()->getSaveDir() / "chatbot.json");
            if (!configResult) {
                log::debug("Clipsy is still using local conversation mode: {}", configResult.unwrapErr());
            }
        }

        auto message = std::string(text);
        this->addMessage(message, true);

        this->lockUI();
        m_thinkingIndicator->setEnabled(true);
        this->scrollToBottom();

        this->runAction(CCSequence::create(
            CCDelayTime::create(random::generate(0.25f, 0.45f)),
            CallFuncExt::create([this, msg = std::move(message)]() mutable {
                m_thinkingIndicator->setEnabled(false);
                this->generateResponse(std::move(msg));
            }),
            nullptr
        ));

        m_input->setString("");
    }

    void ChatboxPopup::generateResponse(std::string prompt) {
        auto reply = m_chatbot.process(prompt);
        auto bubble = MessageBubble::createAnimated(std::move(reply), false, [this] {
            this->scrollToBottom();
            this->unlockUI();
        });

        if (!bubble) {
            this->unlockUI();
            return;
        }

        this->addBubble(bubble, false);
    }

    void ChatboxPopup::lockUI() {
        m_isGenerating = true;
        m_input->setEnabled(false);
        m_sendButton->setEnabled(false);
    }

    void ChatboxPopup::unlockUI() {
        m_isGenerating = false;
        m_input->setEnabled(true);
        m_sendButton->setEnabled(true);
    }
}
