#include <modules/config/config.hpp>
#include <modules/gui/gui.hpp>
#include <modules/gui/components/toggle.hpp>
#include <modules/hack/hack.hpp>

#include <Geode/modify/GameLevelManager.hpp>

namespace eclipse::hacks::Creator {
    class $hack(ResetPercentOnSave) {
        void init() override {
            auto tab = gui::MenuTab::find("tab.creator");
            tab->addToggle("creator.resetpercentonsave")->handleKeybinds()->setDescription();
        }

        [[nodiscard]] const char* getId() const override { return "Reset Percent on Save"; }
    };

    REGISTER_HACK(ResetPercentOnSave)


    class $modify(ResetPercentGLMHook, GameLevelManager) {
        ADD_HOOKS_DELEGATE("creator.resetpercentonsave")
        void saveLevel(GJGameLevel* level) {
            if (level->m_levelType == GJLevelType::Editor) {
                level->m_normalPercent = 0;
            }

            GameLevelManager::saveLevel(level);
        }
    };
}
