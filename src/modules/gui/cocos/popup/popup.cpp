
#include "popup.hpp"
#include <modules/config/config.hpp>
#include <modules/gui/cocos/cocos.hpp>
#include <modules/gui/theming/manager.hpp>
#include <modules/utils/SingletonCache.hpp>

#include <cmath>
#include <utility>

#include "content-view.hpp"
#include "tab-menu.hpp"

namespace eclipse::gui::cocos {
    bool Popup::init(Tabs const& tabs) {
        if (!geode::Popup::init(480.f, 280.f)) {
            return false;
        }

        auto const tm = ThemeManager::get();
        auto winSize = utils::get<cocos2d::CCDirector>()->getWinSize();
        this->setTitle("");
        m_buttonMenu->setContentSize(winSize);

        // The close button keeps its place inside the popup. It is positioned in
        // updateCloseButton() (now, on enter and whenever the screen size changes)
        // instead of once with values that depend on the layout state during init.
        m_lastWinSize = winSize;
        this->updateCloseButton();

        m_bgSprite->removeMeAndCleanup();

        // The behind background for the entire popup to get the outline
        auto bgBehind = geode::NineSlice::create("square02b_001.png");
        bgBehind->setContentSize(m_mainLayer->getContentSize() * std::clamp(tm->getBorderSize(), 0.F, 1.F));
        bgBehind->setColor(tm->getBorderColor().toCCColor3B());
        bgBehind->setOpacity(tm->getBorderColor().getAlphaByte());
        bgBehind->setID("bg-behind"_spr);
        m_mainLayer->addChildAtPosition(bgBehind, geode::Anchor::Center);

        // Background for the entire popup
        m_bgSprite = geode::NineSlice::create("square02b_001.png");
        m_bgSprite->setContentSize(m_mainLayer->getContentSize() - 3);
        m_bgSprite->setColor(tm->getTitleBackgroundColor().toCCColor3B());
        m_bgSprite->setOpacity(tm->getTitleBackgroundColor().getAlphaByte());
        m_bgSprite->setID("main-bg"_spr);
        m_mainLayer->addChildAtPosition(m_bgSprite, geode::Anchor::Center);

        // Background for content
        m_contentBG = geode::NineSlice::create("square02b_001.png");
        m_contentBG->setAnchorPoint({0, 1});
        m_contentBG->setPosition(125.f, 270.f);
        m_contentBG->setColor(tm->getBackgroundColor().toCCColor3B());
        m_contentBG->setOpacity(tm->getBackgroundColor().getAlphaByte());
        m_contentBG->setContentSize({345.f, 260.f});
        m_contentBG->setID("content-bg"_spr);
        m_mainLayer->addChild(m_contentBG);

        // Tab menu BG
        auto bgTab = geode::NineSlice::create("square02b_001.png");
        bgTab->setAnchorPoint({0, 0.5});
        bgTab->setContentSize({115, 260});
        bgTab->setColor({155,155,155});
        bgTab->setColor(tm->getBackgroundColor().toCCColor3B());
        bgTab->setPosition(6.f, 140.f);
        bgTab->setID("tab-bg"_spr);
        m_mainLayer->addChild(bgTab);

        // Tab menu
        auto currentTab = config::get<int>("menu.current_tab", 0);
        currentTab = std::min(currentTab, static_cast<int>(tabs.size()) - 1);
        m_tabMenu = TabMenu::create(tabs, [this](int idx) {
            this->setActiveTab(idx);
        });
        m_tabMenu->setPosition(7.5f, 270.f);
        m_tabMenu->setActiveTab(currentTab);
        m_tabMenu->regenTabs();
        bgTab->addChildAtPosition(m_tabMenu, geode::Anchor::Center, {0, -20});

        // Content view
        m_contentMenu = ContentView::create({345.f, 260.f}, tabs[currentTab]);
        m_contentMenu->setAnchorPoint({0, 1});
        m_contentMenu->setPosition(125.f, 270.f);
        m_mainLayer->addChild(m_contentMenu, 1);

        this->updateCloseButton();
        this->scheduleUpdate();

        return true;
    }

    void Popup::updateCloseButton() {
        if (!m_closeBtn || !m_buttonMenu || !m_mainLayer) return;

        // Fixed spot inside the popup, in the popup's own coordinates.
        auto const popupSize = m_mainLayer->getContentSize();
        cocos2d::CCPoint const target{14.f, popupSize.height - 20.f};

        // Convert it into the button menu's space using the current transforms.
        // Scale and position of the popup cancel out, so this is correct while the
        // popup animates, on any resolution and in both PC / Mobile views.
        auto const local = m_buttonMenu->convertToNodeSpace(m_mainLayer->convertToWorldSpace(target));
        if (!std::isfinite(local.x) || !std::isfinite(local.y)) return;

        auto const current = m_closeBtn->getPosition();
        if (std::abs(current.x - local.x) > 0.01f || std::abs(current.y - local.y) > 0.01f) {
            m_closeBtn->setPosition(local);
        }
    }

    void Popup::onEnter() {
        geode::Popup::onEnter();
        this->updateCloseButton();
    }

    void Popup::update(float dt) {
        geode::Popup::update(dt);

        // Keep the button menu covering the screen after a window / resolution change.
        auto const winSize = utils::get<cocos2d::CCDirector>()->getWinSize();
        if (winSize.width != m_lastWinSize.width || winSize.height != m_lastWinSize.height) {
            m_lastWinSize = winSize;
            m_buttonMenu->setContentSize(winSize);
        }

        // Cheap check; only touches the button if a layout pass moved it.
        this->updateCloseButton();
    }

    Popup* Popup::create(Tabs const& tabs) {
        auto ret = new Popup;
        if (ret->init(tabs)) {
            ret->autorelease();
            return ret;
        }
        delete ret;
        return nullptr;
    }

    Popup::~Popup() {
        if (auto cocos = CocosRenderer::get())
            cocos->shutdown(true);
    }

    void Popup::setActiveTab(int idx) const {
        auto& tabs = Engine::get().getTabs();
        if (idx < 0 || idx >= tabs.size()) return;
        config::set("menu.current_tab", idx);
        m_contentMenu->setContent(tabs[idx]);
    }

    void Popup::refreshPage() const {
        auto& tabs = Engine::get().getTabs();
        auto idx = config::get<int>("menu.current_tab", 0);
        if (idx < 0 || idx >= tabs.size()) return;
        m_contentMenu->setContent(tabs[idx], false);
    }

    bool Popup::isAncestorOf(CCNode* node) const {
        while (node) {
            if (node == this) return true;
            node = node->getParent();
        }

        return false;
    }
}
