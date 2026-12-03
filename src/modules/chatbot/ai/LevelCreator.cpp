#include "LevelCreator.hpp"
#include "Utf8.hpp"

#include <Geode/binding/CCMenuItemSpriteExtra.hpp>
#include <Geode/binding/EditorUI.hpp>
#include <Geode/binding/GameObject.hpp>
#include <Geode/binding/LevelEditorLayer.hpp>
#include <fmt/format.h>

#include <algorithm>
#include <cstddef>
#include <initializer_list>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace eclipse::ai {
    namespace {
        struct Placement {
            int objectID = 1;
            float x = 0.f;
            float y = 105.f;
        };

        struct PendingBuild {
            std::vector<Placement> placements;
            EditorUI* editor = nullptr;
            LevelEditorLayer* layer = nullptr;
            bool russian = true;
            bool append = false;
        };

        struct LastBuild {
            EditorUI* editor = nullptr;
            LevelEditorLayer* layer = nullptr;
            std::size_t undoSteps = 0;
            std::size_t undoCountAfter = 0;
            cocos2d::CCObject* topUndoAfter = nullptr;
        };

        std::optional<PendingBuild> s_pending;
        std::optional<LastBuild> s_lastBuild;

        bool hasAny(std::string_view text, std::initializer_list<std::string_view> phrases) {
            for (auto phrase : phrases) {
                if (!phrase.empty() && text.find(phrase) != std::string_view::npos)
                    return true;
            }
            return false;
        }

        bool isConfirm(std::string_view text) {
            return text == "да" || text == "yes" || hasAny(text, {
                "подтверждаю", "да, создавай", "да создавай", "создавай", "подтвердить",
                "confirm", "yes, create", "yes create", "generate it", "do it"
            });
        }

        bool isCancel(std::string_view text) {
            return text == "нет" || text == "no" || hasAny(text, {
                "отмена", "отмени", "не надо", "не создавай", "откажись",
                "cancel", "stop", "no, cancel", "don't create", "do not create"
            });
        }

        bool isUndo(std::string_view text) {
            return hasAny(text, {
                "отмени генерацию", "отменить генерацию", "отмени создание", "убери генерацию",
                "undo generation", "undo generated", "undo creator", "remove generated level"
            });
        }

        bool isDeleteSelected(std::string_view text) {
            return hasAny(text, {
                "удали выделенные", "удали выбранные", "удали выделенные объекты",
                "delete selected", "remove selected", "delete selection"
            });
        }

        bool isDuplicateSelected(std::string_view text) {
            return hasAny(text, {
                "дублируй выделенные", "дублируй выбранные", "скопируй выделенные",
                "duplicate selected", "copy selected", "duplicate selection"
            });
        }

        bool isObjectAddRequest(std::string_view text) {
            return hasAny(text, {
                "добавь шип", "добавить шип", "поставь шип", "add spike",
                "добавь блок", "добавить блок", "поставь блок", "add block",
                "добавь орб", "добавить орб", "поставь орб", "add orb",
                "добавь портал", "добавить портал", "поставь портал", "add portal",
                "добавь батут", "добавить батут", "поставь батут", "add pad",
                "добавь декор", "добавить декор", "add decoration"
            });
        }

        bool isGenerate(std::string_view text) {
            return hasAny(text, {
                "создай уровень", "сгенерируй уровень", "построй уровень", "сделай уровень",
                "создай новый уровень", "сгенерируй мне уровень", "создай мне уровень", "продолжи уровень",
                "дострой уровень", "добавь участок уровня", "сгенерируй участок",
                "generate level", "create level", "build a level", "make a level",
                "continue level", "extend level", "generate a section", "build a section"
            }) || isObjectAddRequest(text);
        }

        std::vector<GameObject*> getSelectedObjects(EditorUI* editor) {
            std::vector<GameObject*> selected;
            if (!editor)
                return selected;

            if (editor->m_selectedObjects) {
                const auto count = editor->m_selectedObjects->count();
                selected.reserve(count);
                for (unsigned int i = 0; i < count; ++i) {
                    if (auto* object = static_cast<GameObject*>(editor->m_selectedObjects->objectAtIndex(i)))
                        selected.push_back(object);
                }
            }

            if (selected.empty() && editor->m_selectedObject)
                selected.push_back(editor->m_selectedObject);

            return selected;
        }

        std::string deleteSelectedObjects(EditorUI* editor, LevelEditorLayer* layer, bool russian) {
            auto selected = getSelectedObjects(editor);
            if (selected.empty())
                return russian ? "Сначала выдели объекты в редакторе." : "Select objects in the editor first.";

            // Use the editor's native deletion path so each deletion is recorded in Undo.
            for (auto* object : selected) {
                editor->deselectObject(object);
                layer->removeObject(object, false);
            }

            return russian
                ? fmt::format("Удалено объектов: {}. Действие записано в Undo редактора.", selected.size())
                : fmt::format("Deleted {} objects. The editor recorded the action in Undo.", selected.size());
        }

        std::string duplicateSelectedObjects(EditorUI* editor, bool russian) {
            auto selected = getSelectedObjects(editor);
            if (selected.empty() || !editor->m_selectedObjects)
                return russian ? "Сначала выдели объекты в редакторе." : "Select objects in the editor first.";

            // Native copy/paste preserves object attributes and uses the editor's Undo system.
            auto serialized = editor->copyObjects(editor->m_selectedObjects, true, true);
            if (serialized.empty())
                return russian ? "Не удалось скопировать выделенные объекты." : "Could not copy the selected objects.";

            auto* pasted = editor->pasteObjects(serialized, true, false);
            const auto count = pasted ? pasted->count() : 0;
            return count > 0
                ? (russian
                    ? fmt::format("Создано копий: {}. Их можно отменить обычной кнопкой Undo.", count)
                    : fmt::format("Created {} copies. Use the editor's normal Undo button to revert.", count))
                : (russian ? "Редактор не смог вставить копии." : "The editor could not paste the copies.");
        }

        float findLevelEnd(LevelEditorLayer* layer) {
            if (!layer)
                return 120.f;

            float endX = 120.f;
            for (auto* object : layer->m_objectVector) {
                if (object)
                    endX = std::max(endX, object->getPositionX());
            }
            return endX;
        }

        void add(std::vector<Placement>& plan, int objectID, float x, float y) {
            plan.push_back({objectID, x, y});
        }

        std::vector<Placement> makePlan(std::string_view text, float startX) {
            std::vector<Placement> plan;

            // Single-object requests use the active level's end as their insertion point.
            if (isObjectAddRequest(text)) {
                int objectID = 1;
                if (hasAny(text, {"шип", "spike"}))
                    objectID = 8;
                else if (hasAny(text, {"орб", "orb"})) {
                    objectID = hasAny(text, {"розов", "pink"}) ? 84
                        : hasAny(text, {"син", "голуб", "blue"}) ? 141 : 36;
                }
                else if (hasAny(text, {"батут", "площад", "pad"}))
                    objectID = 35;
                else if (hasAny(text, {"портал", "portal"})) {
                    if (hasAny(text, {"кораб", "ship"})) objectID = 13;
                    else if (hasAny(text, {"шар", "ball"})) objectID = 47;
                    else if (hasAny(text, {"ufo", "нло"})) objectID = 111;
                    else if (hasAny(text, {"волна", "wave"})) objectID = 660;
                    else if (hasAny(text, {"робот", "robot"})) objectID = 745;
                    else if (hasAny(text, {"паук", "spider"})) objectID = 1331;
                    else if (hasAny(text, {"свинг", "swing"})) objectID = 1933;
                    else objectID = 13;
                }
                else if (hasAny(text, {"декор", "decoration"}))
                    objectID = 2;

                const int count = hasAny(text, {"ряд", "несколько", "x5", "5 штук", "five"}) ? 5 : 1;
                for (int i = 0; i < count; ++i)
                    add(plan, objectID, startX + static_cast<float>(i) * 30.f, 105.f);
                return plan;
            }

            const bool easy = hasAny(text, {"легкий", "лёгкий", "простой", "easy"});
            const bool hard = hasAny(text, {"сложный", "трудный", "hard"});
            const bool extreme = hasAny(text, {"экстрим", "демон", "extreme", "demon"});
            const int sections = hasAny(text, {"длинный", "длиннее", "long", "большой"}) ? 32
                : hasAny(text, {"короткий", "короткую", "short", "маленький"}) ? 12 : 24;
            constexpr float stepX = 90.f;
            constexpr float floorY = 105.f;

            // A simple obstacle-course layout on the 30-unit editor grid.
            for (int section = 0; section < sections; ++section) {
                const float x = startX + static_cast<float>(section) * stepX;
                add(plan, 1, x, floorY);
                add(plan, 1, x + 30.f, floorY);

                const bool addHazard = easy ? section % 3 == 0
                    : extreme ? section % 5 != 0
                    : hard ? section % 4 != 1
                    : section % 3 != 1;
                if (addHazard)
                    add(plan, 8, x + 60.f, floorY);
                if (extreme && section % 4 == 2)
                    add(plan, 8, x + 90.f, floorY);

                if (section % 5 == 2) {
                    add(plan, 1, x + 60.f, floorY + 30.f);
                    add(plan, 1, x + 90.f, floorY + 30.f);
                }

                if (section % 4 == 0)
                    add(plan, 36, x + 45.f, floorY + 75.f);
                else if (section % 4 == 2)
                    add(plan, 84, x + 45.f, floorY + 75.f);

                if (section % 7 == 3)
                    add(plan, 35, x + 60.f, floorY + 15.f);
            }

            // Optional game-mode portals.
            int modePortal = 0;
            if (hasAny(text, {"кораб", "ship"})) modePortal = 13;
            else if (hasAny(text, {"шар", "ball"})) modePortal = 47;
            else if (hasAny(text, {"ufo", "нло"})) modePortal = 111;
            else if (hasAny(text, {"волна", "wave"})) modePortal = 660;
            else if (hasAny(text, {"робот", "robot"})) modePortal = 745;
            else if (hasAny(text, {"паук", "spider"})) modePortal = 1331;
            else if (hasAny(text, {"свинг", "swing"})) modePortal = 1933;
            if (modePortal)
                add(plan, modePortal, startX + static_cast<float>(sections) * stepX - 90.f, floorY);

            // Optional speed portal.
            int speedPortal = 0;
            if (hasAny(text, {"медленно", "slow", "0.5x", "0,5x"})) speedPortal = 200;
            else if (hasAny(text, {"очень быстро", "faster", "3x", "3х"})) speedPortal = 203;
            else if (hasAny(text, {"быстро", "fast", "2x", "2х"})) speedPortal = 202;
            else if (hasAny(text, {"4x", "4х"})) speedPortal = 1334;
            if (speedPortal)
                add(plan, speedPortal, startX + 120.f, floorY);

            // Trigger objects can be positioned automatically; their group IDs
            // and effect values remain editable in the game's normal setup popup.
            if (hasAny(text, {"триггер", "trigger", "цвет", "color", "движение", "move"})) {
                add(plan, 899, startX + 180.f, floorY + 30.f);
                add(plan, 901, startX + 240.f, floorY + 30.f);
            }

            // Decorative block variants, only on an explicit decoration request.
            if (hasAny(text, {"декор", "декорац", "decoration", "decor"})) {
                add(plan, 2, startX + 150.f, floorY + 150.f);
                add(plan, 3, startX + 180.f, floorY + 180.f);
                add(plan, 2, startX + 210.f, floorY + 150.f);
            }

            // Keep insertion bounded for older mobile/desktop devices.
            if (plan.size() > 120)
                plan.resize(120);
            return plan;
        }

        std::string serializePlan(std::vector<Placement> const& plan) {
            std::string levelString;
            levelString.reserve(plan.size() * 36);
            for (auto const& placement : plan) {
                fmt::format_to(
                    std::back_inserter(levelString),
                    "1,{},2,{:.1f},3,{:.1f};",
                    placement.objectID,
                    placement.x,
                    placement.y
                );
            }
            return levelString;
        }

        std::string describePlan(PendingBuild const& pending) {
            return pending.russian
                ? fmt::format(
                    "Подготовил план: {} объектов. Начало по X = {:.0f} ({}). Напиши «подтверждаю», чтобы добавить их в редактор, или «отмена».",
                    pending.placements.size(),
                    pending.placements.empty() ? 0.f : pending.placements.front().x,
                    pending.append ? "продолжение текущего уровня" : "новый участок"
                )
                : fmt::format(
                    "Build preview: {} objects, starting at X = {:.0f} ({}). Reply 'confirm' to insert them into the editor, or 'cancel'.",
                    pending.placements.size(),
                    pending.placements.empty() ? 0.f : pending.placements.front().x,
                    pending.append ? "continuing the current level" : "a new section"
                );
        }

        std::string applyPendingBuild() {
            if (!s_pending)
                return "No pending level build.";

            auto pending = std::move(*s_pending);
            s_pending.reset();

            auto* editor = EditorUI::get();
            auto* layer = LevelEditorLayer::get();
            if (!editor || !layer || editor != pending.editor || layer != pending.layer)
                return pending.russian
                    ? "Редактор уровня изменился или закрыт. Открой редактор и отправь команду генерации ещё раз."
                    : "The editor was closed or changed. Open the level editor and request generation again.";

            auto const levelString = serializePlan(pending.placements);
            const auto undoBefore = layer->m_undoObjects ? layer->m_undoObjects->count() : 0;
            auto* topUndoBefore = layer->m_undoObjects && undoBefore > 0
                ? layer->m_undoObjects->objectAtIndex(static_cast<unsigned int>(undoBefore - 1))
                : nullptr;
            const auto objectsBefore = layer->m_objectVector.size();

            auto* inserted = layer->createObjectsFromString(levelString, false, true);
            const auto objectsAfter = layer->m_objectVector.size();
            const auto insertedCount = inserted ? inserted->count()
                : (objectsAfter > objectsBefore ? objectsAfter - objectsBefore : 0);
            const auto undoAfter = layer->m_undoObjects ? layer->m_undoObjects->count() : undoBefore;
            auto* topUndoAfter = layer->m_undoObjects && undoAfter > 0
                ? layer->m_undoObjects->objectAtIndex(static_cast<unsigned int>(undoAfter - 1))
                : nullptr;
            const auto undoSteps = undoAfter > undoBefore ? undoAfter - undoBefore : 0;

            if (insertedCount == 0) {
                return pending.russian
                    ? "Редактор не добавил объекты из подготовленного плана. Уровень не отмечен как изменённый."
                    : "The editor did not insert any objects from the prepared plan.";
            }

            if (undoSteps > 0) {
                s_lastBuild = LastBuild{editor, layer, undoSteps, undoAfter, topUndoAfter};
                return pending.russian
                    ? fmt::format("Готово: добавлено {} объектов. Напиши «отмени генерацию», чтобы отменить эту сборку, пока после неё не было других действий.", insertedCount)
                    : fmt::format("Done: inserted {} objects. Say 'undo generation' to revert this batch before making any other editor changes.", insertedCount);
            }

            s_lastBuild.reset();
            return pending.russian
                ? fmt::format("Добавлено {} объектов, но я не смог проверить новую запись Undo. Для отмены используй обычную кнопку Undo редактора.", insertedCount)
                : fmt::format("Inserted {} objects, but I could not verify a new Undo entry. Use the editor's normal Undo button to revert them.", insertedCount);
        }

        std::string undoLastBuild(bool russian) {
            if (!s_lastBuild)
                return russian ? "Нет сохранённой генерации, которую можно отменить." : "There is no generated batch to undo.";

            auto build = *s_lastBuild;
            auto* editor = EditorUI::get();
            auto* layer = LevelEditorLayer::get();
            if (!editor || !layer || editor != build.editor || layer != build.layer)
                return russian ? "Открой тот же редактор уровня, где была генерация." : "Open the same level editor where the batch was generated.";

            const auto currentUndoCount = layer->m_undoObjects ? layer->m_undoObjects->count() : 0;
            auto* currentTopUndo = layer->m_undoObjects && currentUndoCount > 0
                ? layer->m_undoObjects->objectAtIndex(static_cast<unsigned int>(currentUndoCount - 1))
                : nullptr;
            if (currentUndoCount != build.undoCountAfter || currentTopUndo != build.topUndoAfter || !editor->m_undoBtn) {
                s_lastBuild.reset();
                return russian
                    ? "После генерации уже были другие действия. Не буду отменять их вместо генерации — используй обычную кнопку Undo в редакторе."
                    : "Later editor actions were detected. I will not undo those by mistake; use the editor's normal Undo button.";
            }

            for (std::size_t i = 0; i < build.undoSteps; ++i)
                editor->m_undoBtn->activate();

            s_lastBuild.reset();
            return russian ? "Последняя генерация отменена штатной командой Undo редактора." : "The generated batch was reverted through the editor's native Undo command.";
        }
    }

    std::optional<std::string> processLevelCreatorCommand(std::string_view input, bool russian) {
        const auto normalized = utf8::lowercase(input);

        if (isUndo(normalized)) {
            s_pending.reset();
            return undoLastBuild(russian);
        }

        auto* editor = EditorUI::get();
        auto* layer = LevelEditorLayer::get();

        if (isDeleteSelected(normalized)) {
            if (!editor || !layer)
                return russian ? "Открой редактор уровня и выдели объекты." : "Open the level editor and select objects.";
            return deleteSelectedObjects(editor, layer, russian);
        }

        if (isDuplicateSelected(normalized)) {
            if (!editor || !layer)
                return russian ? "Открой редактор уровня и выдели объекты." : "Open the level editor and select objects.";
            return duplicateSelectedObjects(editor, russian);
        }

        if (s_pending) {
            if (isConfirm(normalized))
                return applyPendingBuild();
            if (isCancel(normalized)) {
                s_pending.reset();
                return russian ? "Генерацию отменил. В редактор ничего не добавлено." : "Generation cancelled. Nothing was inserted into the editor.";
            }
        }
        if (!isGenerate(normalized))
            return std::nullopt;

        if (!editor || !layer) {
            return russian
                ? "Level Creator работает только внутри открытого редактора Geometry Dash. Открой редактор уровня и повтори команду."
                : "Level Creator only works inside the Geometry Dash level editor. Open a level and try again.";
        }

        const bool append = hasAny(normalized, {"продолжи", "дострой", "continue", "extend"});
        const bool levelAlreadyHasObjects = !layer->m_objectVector.empty();
        const float startX = (append || levelAlreadyHasObjects) ? findLevelEnd(layer) + 120.f : 120.f;
        auto placements = makePlan(normalized, startX);
        if (placements.empty()) {
            return russian
                ? "Не получилось построить план для текущего редактора."
                : "No build plan could be made for the current editor.";
        }

        s_pending = PendingBuild{std::move(placements), editor, layer, russian, append};
        return describePlan(*s_pending);
    }
}
