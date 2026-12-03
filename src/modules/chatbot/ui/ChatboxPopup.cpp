#include "ChatboxPopup.hpp"

#include <algorithm>
#include <chrono>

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

        // Every bubble lives in its own full-width row. Rows and bubbles are
        // positioned only by relayoutMessages(), never by an automatic layout,
        // so nothing can end up outside of the chat window.
        row->setAnchorPoint({0.f, 0.f});
        bubble->setAnchorPoint({0.f, 0.f});
        row->addChild(bubble);

        bubble->setOnSizeChanged([this] {
            this->relayoutMessages();
        });

        m_messages.push_back({row, bubble, isMine});
        m_chatHistory->m_contentLayer->addChild(row);
        this->relayoutMessages(true);
    }

    void ChatboxPopup::relayoutMessages(bool forceBottom) {
        if (!m_chatHistory || !m_chatHistory->m_contentLayer) return;

        constexpr float kPadding = 4.f;   // space between the window edge and a bubble
        constexpr float kGap = 6.f;       // space between two rows

        auto content = m_chatHistory->m_contentLayer;
        auto const view = m_chatHistory->getContentSize();

        auto const oldHeight = content->getContentSize().height;
        auto const oldY = content->getPositionY();

        // The row width is always the visible width of the chat window.
        auto const rowWidth = view.width;
        auto const maxBubbleWidth = std::max(1.f, rowWidth - kPadding * 2.f);

        // 1. Measure. Bubbles wider than the window are scaled down to fit.
        struct Measured { MessageRow* item; float width; float height; };
        std::vector<Measured> measured;
        measured.reserve(m_messages.size());

        float totalHeight = kPadding * 2.f;
        for (auto& item : m_messages) {
            if (!item.row || !item.bubble) continue;
            auto const size = item.bubble->getContentSize();
            float scale = 1.f;
            if (size.width > maxBubbleWidth && size.width > 0.f) {
                scale = maxBubbleWidth / size.width;
            }
            item.bubble->setScale(scale);
            auto const width = size.width * scale;
            auto const height = size.height * scale;
            measured.push_back({&item, width, height});
            totalHeight += height + (measured.size() > 1 ? kGap : 0.f);
        }

        auto const indicatorVisible = m_thinkingIndicator && m_thinkingIndicator->isEnabled();
        float indicatorHeight = 0.f;
        if (indicatorVisible) {
            indicatorHeight = m_thinkingIndicator->getContentSize().height;
            totalHeight += indicatorHeight + (measured.empty() ? 0.f : kGap);
        }

        // 2. The content layer is never smaller than the visible area, so the
        //    ScrollLayer range is [view.height - contentHeight, 0].
        auto const contentHeight = std::max(view.height, totalHeight);
        content->setContentSize({rowWidth, contentHeight});
        content->setPositionX(0.f);

        // 3. Place rows from the top of the content downwards.
        float y = contentHeight - kPadding;
        for (auto const& m : measured) {
            y -= m.height;
            m.item->row->setContentSize({rowWidth, m.height});
            m.item->row->setPosition({0.f, y});

            auto const x = m.item->isMine ? rowWidth - kPadding - m.width : kPadding;
            m.item->bubble->setPosition({x, 0.f});

            y -= kGap;
        }

        if (m_thinkingIndicator) {
            if (indicatorVisible) {
                m_thinkingIndicator->setAnchorPoint({0.f, 0.f});
                m_thinkingIndicator->setPosition({kPadding + 2.f, y - indicatorHeight});
            } else {
                m_thinkingIndicator->setPosition({kPadding + 2.f, 0.f});
            }
        }

        // 4. Scroll position: y = 0 is the bottom-most position of a ScrollLayer.
        auto const minY = view.height - contentHeight;
        if (forceBottom) {
            content->setPositionY(0.f);
        } else {
            // Keep what the user is looking at stable when the content grows.
            auto const newY = oldY - (contentHeight - oldHeight);
            content->setPositionY(std::clamp(newY, std::min(minY, 0.f), 0.f));
        }
    }

    void ChatboxPopup::scrollToBottom() {
        this->relayoutMessages(true);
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

        // Messages are positioned manually by relayoutMessages(); no automatic layout.

        m_input->setID("input-box");
        m_chatHistory->setID("chat-history");
        m_scrollbar->setID("scrollbar");
        m_sendButton->setID("send-button");
        m_thinkingIndicator->setID("thinking-indicator");

        m_mainLayer->addChildAtPosition(m_input, Anchor::BottomLeft, {10.f, 10.f});
        m_mainLayer->addChildAtPosition(m_chatHistory, Anchor::BottomLeft, {10.f, 45.f});
        m_mainLayer->addChildAtPosition(m_scrollbar, Anchor::TopRight, {-8.f, -10.f});
        m_mainLayer->addChildAtPosition(m_sendButton, Anchor::BottomRight, {-22.5f, 25.f});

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
        this->relayoutMessages(true);

        this->runAction(CCSequence::create(
            CCDelayTime::create(random::generate(0.25f, 0.45f)),
            CallFuncExt::create([this, msg = std::move(message)]() mutable {
                this->generateResponse(std::move(msg));
            }),
            nullptr
        ));

        m_input->setString("");
    }

    void ChatboxPopup::generateResponse(std::string prompt) {
        // Local commands still run first and cannot be triggered by AI text.
        auto localReply = m_chatbot.process(prompt);
        if (m_chatbot.wasLastCommandLocal()) {
            this->showResponse(std::move(localReply));
            return;
        }

        this->requestRemoteReply(std::move(prompt));
    }

    void ChatboxPopup::requestRemoteReply(std::string prompt) {
        constexpr auto endpoint = "https://eclipse-test-2.onrender.com/chat";

        matjson::Value payload = matjson::Value::object();
        payload["message"] = prompt;

        auto history = matjson::Value::array();
        for (auto const& [role, content] : m_conversationHistory) {
            matjson::Value turn = matjson::Value::object();
            turn["role"] = role;
            turn["text"] = content;
            history.push(turn);
        }
        payload["history"] = std::move(history);

        m_conversationHistory.emplace_back("user", prompt);
        while (m_conversationHistory.size() > 12) {
            m_conversationHistory.erase(m_conversationHistory.begin());
        }

        m_aiRequest.spawn(
            web::WebRequest()
                .bodyJSON(payload)
                .header("Accept", "application/json")
                .header("Content-Type", "application/json")
                .timeout(asp::Duration::fromSecs(90))
                .post(endpoint),
            [this](web::WebResponse response) {
                if (!response.ok()) {
                    auto status = response.code();
                    auto networkError = std::string(response.errorMessage());
                    auto bodyResult = response.string();
                    auto responseBody = bodyResult.isOk() ? bodyResult.unwrap() : std::string{};

                    log::warn(
                        "Clipsy AI request failed: HTTP {}, network error: '{}', response: '{}'",
                        status,
                        networkError,
                        responseBody
                    );

                    if (status == 503) {
                        this->showResponse("На сервере не настроен GEMINI_API_KEY. Проверь Environment в Render.");
                    } else if (status == 429) {
                        this->showResponse("Слишком много запросов к Clipsy. Подожди минуту и попробуй снова.");
                    } else if (status == 502) {
                        this->showResponse("Сервер запущен, но Gemini не ответил. Проверь API-ключ и настройки модели на Render.");
                    } else if (status > 0) {
                        this->showResponse(fmt::format("AI-сервер вернул ошибку HTTP {}. Подробности есть в логе Geode.", status));
                    } else {
                        this->showResponse("Не удалось подключиться к AI-серверу. Проверь интернет-соединение.");
                    }
                    return;
                }

                auto json = response.json();
                if (json.isErr()) {
                    log::warn("Clipsy AI returned invalid JSON");
                    this->showResponse("Сервер вернул некорректный ответ. Попробуй ещё раз.");
                    return;
                }

                auto parsed = std::move(json).unwrap();
                auto replyResult = parsed["reply"].as<std::string>();
                if (replyResult.isErr()) {
                    log::warn("Clipsy AI response did not contain a reply");
                    this->showResponse("AI-сервер не вернул текстовый ответ.");
                    return;
                }

                auto reply = replyResult.unwrap();
                if (reply.empty()) {
                    log::warn("Clipsy AI returned an empty reply");
                    this->showResponse("AI-сервер не вернул текстовый ответ.");
                    return;
                }

                m_conversationHistory.emplace_back("model", reply);
                while (m_conversationHistory.size() > 12) {
                    m_conversationHistory.erase(m_conversationHistory.begin());
                }

                this->showResponse(std::move(reply));
            }
        );
    }

    void ChatboxPopup::showResponse(std::string reply) {
        m_thinkingIndicator->setEnabled(false);
        auto bubble = MessageBubble::createAnimated(std::move(reply), false, [this] {
            this->relayoutMessages();
            this->unlockUI();
        });

        if (!bubble) {
            this->relayoutMessages();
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
