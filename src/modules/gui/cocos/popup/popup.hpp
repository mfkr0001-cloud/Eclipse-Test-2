#pragma once
#include <modules/gui/gui.hpp>

namespace eclipse::gui::cocos {
    class TabMenu;
    class ContentView;

    class Popup : public geode::Popup {
    protected:
        bool init(Tabs const& tabs);

    public:
        static Popup* create(Tabs const& tabs);

        ~Popup() override;

        void setActiveTab(int idx) const;
        void refreshPage() const;

        bool isAncestorOf(CCNode* node) const;

    protected:
        void onEnter() override;
        void update(float dt) override;

    private:
        /// Puts the existing close button at its fixed place inside the popup (top-left corner).
        /// The position is derived from the real node transforms, so it stays correct for any
        /// screen size, popup scale and menu layout.
        void updateCloseButton();

        TabMenu* m_tabMenu = nullptr;
        cocos2d::CCSize m_lastWinSize{0.f, 0.f};

        geode::NineSlice* m_contentBG = nullptr;
        ContentView* m_contentMenu = nullptr;
    };
}
