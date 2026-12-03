#include "ChatboxPopup.hpp"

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
        // The ScrollLayer uses y = 0 for its bottom-most position.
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
                // Keep short conversations in the vertical center of the chat.
                // The content layer grows when the history exceeds the viewport.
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
                this->generateResponse(std::move(msg));
            }),
            nullptr
        ));

        m_input->setString("");
    }

    void ChatboxPopup::generateResponse(std::string prompt) {
        // Run local menu/settings commands first. Only ordinary conversation is
        // sent to the remote model, so AI text cannot directly execute game actions.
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
        payload["message"] = std::move(prompt);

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

                    // The server intentionally hides provider credentials/details,
                    // but its HTTP status still tells us which configuration to check.
                    log::warn(
                        "Clipsy AI request failed: HTTP {}, network error: '{}', response: '{}'",
                        status,
                        networkError,
                        responseBody
                    );

                    if (status == 503) {
                        this->showResponse("На сервере не настроен OPENAI_API_KEY. Проверь Environment в Render.");
                    } else if (status == 429) {
                        this->showResponse("Слишком много запросов к Clipsy. Подожди минуту и попробуй снова.");
                    } else if (status == 502) {
                        this->showResponse("Сервер запущен, но AI не ответил. Проверь секретный API-ключ и настройки модели на Render.");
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

                this->showResponse(std::move(reply));
            }
        );
    }

    void ChatboxPopup::showResponse(std::string reply) {
        m_thinkingIndicator->setEnabled(false);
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
