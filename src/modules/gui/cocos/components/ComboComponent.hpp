#pragma once
#include "BaseComponentNode.hpp"

#include <modules/gui/components/combo.hpp>
#include <modules/gui/theming/manager.hpp>

#include <modules/gui/cocos/popup/scroll-layer.hpp>

namespace eclipse::gui::cocos {
    class ComboComponentNode : public BaseComponentNode<ComboComponentNode, cocos2d::CCMenu, ComboComponent, float> {
    protected:
        TranslatedLabel* m_label = nullptr;
        CCMenuItemSpriteExtra* m_infoButton = nullptr;
        geode::NineSlice* m_background = nullptr;
        TranslatedLabel* m_valueLabel = nullptr;
        geode::Ref<CCMenuItemSpriteExtra> m_arrowButton = nullptr;
        geode::Ref<ScrollLayer> m_scrollLayer;

        static inline ComboComponentNode* s_activeCombo = nullptr;
        std::vector<TranslatedLabel*> m_labels;

    public:
        ~ComboComponentNode() override {
            if (s_activeCombo == this) {
                s_activeCombo = nullptr;
            }
        }

        void generateSelector() {
            auto const tm = ThemeManager::get();
            auto const& items = m_component->getItems();

            // Keep the popup in the same coordinate system as ScrollLayer. The old
            // implementation placed one CCMenu per row using layout helpers; on some
            // Android builds those nested menus were clipped out, leaving only the
            // background visible. A single menu with explicit item positions avoids
            // layout-dependent placement and keeps every option inside the scissor.
            constexpr float scale = 0.3f;
            constexpr float rowHeight = 80.f * scale;
            constexpr float listWidth = 365.f * scale;
            auto const visibleRows = std::min<float>(items.size(), 3.5f);
            auto const viewportHeight = visibleRows * rowHeight;
            auto const contentHeight = static_cast<float>(items.size()) * rowHeight;

            m_scrollLayer = ScrollLayer::create({listWidth, viewportHeight});
            m_scrollLayer->setID("scrollLayer");
            m_scrollLayer->setZOrder(2);
            m_scrollLayer->ignoreAnchorPointForPosition(false);

            auto scrollBackground = geode::NineSlice::create("square02b_001.png");
            scrollBackground->setID("scrollBackground");
            scrollBackground->setScale(scale);
            scrollBackground->setContentSize({365.f, visibleRows * 80.f});
            scrollBackground->setColor(tm->getFrameBackground().toCCColor3B());
            scrollBackground->setZOrder(-2);
            m_scrollLayer->addChildAtPosition(scrollBackground, geode::Anchor::Center);

            // GenericContentLayer is the scrollable area. Explicitly size it in the
            // same scaled units as the viewport and place the single menu at origin.
            m_scrollLayer->m_contentLayer->setAnchorPoint({0.f, 0.f});
            m_scrollLayer->m_contentLayer->setContentSize({listWidth, contentHeight});
            m_scrollLayer->m_contentLayer->setPosition({0.f, viewportHeight - contentHeight});
            m_scrollLayer->m_contentLayer->setVisible(true);

            auto listMenu = cocos2d::CCMenu::create();
            listMenu->setAnchorPoint({0.f, 0.f});
            listMenu->setPosition({0.f, 0.f});
            listMenu->setContentSize({listWidth, contentHeight});
            listMenu->setVisible(true);

            for (size_t i = 0; i < items.size(); ++i) {
                auto label = TranslatedLabel::createRaw(items[i]);
                if (!label) continue;
                label->setAnchorPoint({0.5f, 0.5f});
                label->limitLabelWidth(listWidth - 20.f, 0.75f, 0.25f);
                label->setOpacity(255);
                label->setVisible(true);
                if (m_component->getValue() == static_cast<int>(i)) {
                    label->setColor(tm->getButtonForegroundColor().toCCColor3B());
                } else {
                    label->setColor(tm->getButtonDisabledForeground().toCCColor3B());
                }
                m_labels.push_back(label);

                auto item = CCMenuItemSpriteExtra::create(
                    label, this, menu_selector(ComboComponentNode::selectItem)
                );
                item->setTag(static_cast<int>(i));
                item->setAnchorPoint({0.5f, 0.5f});
                item->setPosition({listWidth * 0.5f, contentHeight - (static_cast<float>(i) + 0.5f) * rowHeight});
                item->setZOrder(1);
                item->m_scaleMultiplier = 1.1f;
                listMenu->addChild(item);
            }

            m_scrollLayer->m_contentLayer->addChild(listMenu);
        }

        void updateLabel() const {
            int index = m_component->getValue();
            if (index < 0 || index >= m_component->getItems().size()) {
                m_valueLabel->setString("");
                return;
            }
            m_valueLabel->setString(m_component->getItems()[index]);
            m_valueLabel->limitLabelWidth(70.f, 1.5f, 0.25f);
        }

        void openSelector(CCObject* sender) {
            auto const backgroundBox = m_background->boundingBox();
            auto const globalTop = m_background->convertToWorldSpace(ccp(backgroundBox.getMidX(), backgroundBox.getMaxY()));
            auto const globalBottom = m_background->convertToWorldSpace(ccp(backgroundBox.getMidX(), backgroundBox.getMinY()));
            auto const winSize = cocos2d::CCDirector::get()->getWinSize();

            m_arrowButton->setRotation(270.f);
            m_arrowButton->setTarget(this, menu_selector(ComboComponentNode::closeSelector));

            if (!m_scrollLayer) {
                this->generateSelector();
            }

            if (s_activeCombo) {
                s_activeCombo->closeSelector(nullptr);
            }
            s_activeCombo = this;

            if (globalBottom.y > m_scrollLayer->getContentHeight() + 20.f) {
                m_scrollLayer->setAnchorPoint({0.5f, 1.f});
                auto const targetPos = ccp(this->getContentWidth() - 70.f, this->getContentHeight() / 2.f - backgroundBox.getMidY());
                if (auto parent = this->getParent(); parent) {
                    auto const parentPos = parent->convertToNodeSpace(this->convertToWorldSpace(targetPos));
                    parent->addChild(m_scrollLayer, 10);
                    m_scrollLayer->setPosition(parentPos);
                }
            } else {
                m_scrollLayer->setAnchorPoint({0.5f, 0.f});
                auto const targetPos = ccp(this->getContentWidth() - 70.f, this->getContentHeight() / 2.f + backgroundBox.getMidY());
                if (auto parent = this->getParent(); parent) {
                    auto const parentPos = parent->convertToNodeSpace(this->convertToWorldSpace(targetPos));
                    parent->addChild(m_scrollLayer, 10);
                    m_scrollLayer->setPosition(parentPos);
                }
            }
        }

        void closeSelector(CCObject* sender) {
            if (m_scrollLayer) m_scrollLayer->removeFromParent();
            m_arrowButton->setRotation(90.f);
            m_arrowButton->setTarget(this, menu_selector(ComboComponentNode::openSelector));
            s_activeCombo = nullptr;
        }

        void selectItem(CCObject* sender) {
            auto index = sender->getTag();
            if (index < 0 || index >= m_component->getItems().size()) return;
            m_component->setValue(index);
            m_component->triggerCallback(index);

            for (size_t i = 0; auto label : m_labels) {
                if (i == index) {
                    label->setColor(ThemeManager::get()->getButtonForegroundColor().toCCColor3B());
                } else {
                    label->setColor(ThemeManager::get()->getButtonDisabledForeground().toCCColor3B());
                }
                ++i;
            }

            this->updateLabel();
            this->closeSelector(nullptr);
        }

        bool init(float width) {
            if (!CCMenu::init()) return false;
            auto const tm = ThemeManager::get();

            this->setID(fmt::format("combo-{}"_spr, m_component->getId()));
            this->setContentSize({ width, 28.f });

            auto labelSize = (width * 0.6f) - 35.f;

            if (!m_component->getDescription().empty()) {
                auto spr = cocos2d::CCSprite::createWithSpriteFrameName("info.png"_spr);
                spr->setScale(0.35f);
                m_infoButton = CCMenuItemSpriteExtra::create(
                    spr, this,
                    menu_selector(BaseComponentNode::openDescriptionPopup)
                );
                m_infoButton->setAnchorPoint({ 0.5, 0.5f });
                m_infoButton->setColor(tm->getCheckboxCheckmarkColor().toCCColor3B());
                this->addChildAtPosition(m_infoButton, geode::Anchor::Right, { -10.f, 0.f });
                labelSize -= 15.f;
            }

            m_label = TranslatedLabel::create(m_component->getTitle());
            m_label->setColor(tm->getForegroundColor().toCCColor3B());
            m_label->setAnchorPoint({0, 0.5f});
            m_label->limitLabelWidth(labelSize, 1.f, 0.25f);
            this->addChildAtPosition(m_label, geode::Anchor::Left, { 15.f, 0.f });

            m_background = geode::NineSlice::create("square02b_001.png");
            m_background->setID("background");
            m_background->setAnchorPoint({ 0.5f, 0.5f });
            m_background->setScale(0.3f);
            m_background->setContentSize({365.f, 80.f});
            m_background->setColor(tm->getButtonBackgroundColor().toCCColor3B());
            m_background->setZOrder(-1);
            this->addChildAtPosition(m_background, geode::Anchor::Right, { -70.f, 0.f });

            auto spr = cocos2d::CCSprite::createWithSpriteFrameName("edit_rightBtn_001.png");
            spr->setScale(0.6f);

            m_arrowButton = CCMenuItemSpriteExtra::create(spr, this, menu_selector(ComboComponentNode::openSelector));
            m_arrowButton->setRotation(90.f);
            if (m_component->getItems().size() == 0) {
                m_arrowButton->setColor(tm->getButtonDisabledForeground().toCCColor3B());
                m_arrowButton->setEnabled(false);
            }
            this->addChildAtPosition(m_arrowButton, geode::Anchor::Right, { -25.f, 0.f });

            int index = m_component->getValue();
            if (index < 0 || index >= m_component->getItems().size()) {
                m_valueLabel = TranslatedLabel::createRaw("");
            } else {
                m_valueLabel = TranslatedLabel::createRaw(m_component->getItems().at(m_component->getValue()));
            }
            this->addChildAtPosition(m_valueLabel, geode::Anchor::Right, { -80.f, 0.f });
            updateLabel();

            return true;
        }
    };
}
