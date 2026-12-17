#!/usr/bin/env python3
"""Apply the Android ARM64 TPS and ImGui scaling fixes to Eclipse-Test-2."""
from __future__ import annotations

import argparse
from pathlib import Path
import shutil
import sys


def replace_between(source: str, start_marker: str, end_marker: str, replacement: str, label: str) -> str:
    start = source.find(start_marker)
    if start < 0:
        raise RuntimeError(f"Не найдено начало блока: {label}")
    end = source.find(end_marker, start)
    if end < 0:
        raise RuntimeError(f"Не найден конец блока: {label}")
    return source[:start] + replacement + source[end:]


def transform_tps(source: str) -> str:
    if "#include <chrono>" not in source:
        source = source.replace(
            "#include <modules/config/config.hpp>\n",
            "#include <modules/config/config.hpp>\n#include <algorithm>\n#include <chrono>\n#include <cmath>\n#include <cstddef>\n",
            1,
        )

    # Android64 no longer depends on an unverified binary signature from older GD builds.
    if "#ifndef GEODE_IS_ANDROID64\n            auto base = reinterpret_cast<uint8_t*>(geode::base::get());" not in source:
        start = "            auto base = reinterpret_cast<uint8_t*>(geode::base::get());"
        end = "            #ifdef GEODE_IS_IOS\n            } // closes the `if (geode::Loader::get()->isPatchless()) { ... } else {` block\n            #endif"
        i = source.find(start)
        j = source.find(end, i if i >= 0 else 0)
        if i < 0 or j < 0:
            raise RuntimeError("Не удалось выделить блок машинного патча TPS")
        patch_block = source[i:j]
        wrapped = (
            "#ifndef GEODE_IS_ANDROID64\n" + patch_block +
            "#else\n"
            "            // Android64 uses the hook-based update loop below. This avoids\n"
            "            // relying on a code signature that is not verified for GD 2.2091.\n"
            "            geode::log::info(\"TPS Bypass: using hook-based Android64 update path\");\n"
            "#endif\n\n"
        )
        source = source[:i] + wrapped + source[j:]

    # Keep the existing machine-patch path on other targets, but run Android64 physics
    # updates as individual fixed-size steps, with a frame-time budget and remainder.
    fn_start = "        void update(float dt) override {"
    fn_end = "\n        }\n    };\n\n    inline TPSBypassGJBGLHook::Fields*"
    start = source.find(fn_start)
    end = source.find(fn_end, start)
    if start < 0 or end < 0:
        raise RuntimeError("Не найдена функция TPSBypassGJBGLHook::update")
    old_fn = source[start:end + len("\n        }")]
    if "auto const enabled = config::get<bool>(\"global.tpsbypass.toggle\", false);" in old_fn:
        new_fn = old_fn
    else:
        fields_line = "            auto fields = m_fields.self();\n"
        fields_pos = old_fn.find(fields_line)
        closing_pos = old_fn.rfind("\n        }")
        if fields_pos < 0 or closing_pos < 0:
            raise RuntimeError("Не удалось разобрать тело TPSBypassGJBGLHook::update")
        original_body = old_fn[fields_pos + len(fields_line):closing_pos]

        new_fn = (
            "        void update(float dt) override {\n"
            + fields_line
            + "#if defined(GEODE_IS_ANDROID64)\n"
            + "            auto const enabled = config::get<bool>(\"global.tpsbypass.toggle\", false);\n"
            + "            auto const tps = config::get<\"global.tpsbypass\", double>(240.0);\n"
            + "            if (!enabled || !std::isfinite(tps) || tps <= 0.0 || tps == 240.0 || !PlayLayer::get()) {\n"
            + "                fields->m_extraDelta = 0.0;\n"
            + "                GJBaseGameLayer::update(dt);\n"
            + "                return;\n"
            + "            }\n"
            + "\n"
            + "            auto const step = 1.0 / tps;\n"
            + "            auto const accumulated = static_cast<double>(dt) + fields->m_extraDelta;\n"
            + "            if (!std::isfinite(accumulated) || accumulated <= 0.0) {\n"
            + "                fields->m_extraDelta = 0.0;\n"
            + "                GJBaseGameLayer::update(dt);\n"
            + "                return;\n"
            + "            }\n"
            + "\n"
            + "            auto const steps = static_cast<std::size_t>(accumulated / step);\n"
            + "            if (steps == 0) {\n"
            + "                fields->m_extraDelta = accumulated;\n"
            + "                return;\n"
            + "            }\n"
            + "\n"
            + "            auto const started = std::chrono::steady_clock::now();\n"
            + "            std::size_t completed = 0;\n"
            + "            for (; completed < steps; ++completed) {\n"
            + "                GJBaseGameLayer::update(static_cast<float>(step));\n"
            + "                auto const elapsed = std::chrono::duration<double, std::milli>(\n"
            + "                    std::chrono::steady_clock::now() - started\n"
            + "                ).count();\n"
            + "                if (elapsed >= 16.666) {\n"
            + "                    ++completed;\n"
            + "                    break;\n"
            + "                }\n"
            + "            }\n"
            + "            fields->m_extraDelta = accumulated - (static_cast<double>(completed) * step);\n"
            + "#else\n"
            + original_body
            + "\n#endif\n"
            + "        }"
        )
    source = source[:start] + new_fn + source[end + len("\n        }"):]

    # Guard the custom delta calculation if the configured TPS value is zero or invalid.
    old_delta = (
        "            #else\n"
        "            return getCustomDelta(dt, config::get<\"global.tpsbypass\", double>(240.f));\n"
        "            #endif"
    )
    new_delta = (
        "            #else\n"
        "            auto const tps = config::get<\"global.tpsbypass\", double>(240.f);\n"
        "            if (!std::isfinite(tps) || tps <= 0.0) return GJBaseGameLayer::getModifiedDelta(dt);\n"
        "            return getCustomDelta(dt, tps);\n"
        "            #endif"
    )
    if old_delta in source:
        source = source.replace(old_delta, new_delta, 1)
    elif new_delta not in source:
        raise RuntimeError("Не найдено место для проверки значения TPS в getModifiedDelta")

    return source


def transform_imgui(source: str) -> str:
    old = "auto scale = std::clamp(shortSide / 900.f, 0.85f, 1.15f);"
    new = "auto scale = std::clamp(shortSide / 720.f, 1.0f, 1.25f);"
    if old in source:
        return source.replace(old, new, 1)
    if new in source:
        return source
    raise RuntimeError("Не найдена строка Android-масштаба в imgui.cpp")


def transform_manager(source: str) -> str:
    old = '''    float ThemeManager::getGlobalScale() const {
        auto ret = m_uiScale * imgui::DEFAULT_SCALE;
        if (config::get<"interface.dpi-scaling", bool>()) {
            ret *= config::getTemp<"ui.scale", double>(1.f);
        } else {
            GEODE_MACOS(ret /= geode::utils::getDisplayFactor();)
        }
        return ret;
    }'''
    new = '''    float ThemeManager::getGlobalScale() const {
        auto ret = m_uiScale * imgui::DEFAULT_SCALE;
#ifdef GEODE_IS_ANDROID
        // Android menu sizes follow the display scale calculated by ImGuiRenderer.
        ret *= config::getTemp<"ui.scale", double>(1.f);
#else
        if (config::get<"interface.dpi-scaling", bool>()) {
            ret *= config::getTemp<"ui.scale", double>(1.f);
        } else {
            GEODE_MACOS(ret /= geode::utils::getDisplayFactor();)
        }
#endif
        return ret;
    }'''
    if old in source:
        return source.replace(old, new, 1)
    if new in source:
        return source
    raise RuntimeError("Не найдена функция ThemeManager::getGlobalScale")


def main() -> int:
    parser = argparse.ArgumentParser(description="Apply Eclipse Android ARM64 fixes")
    parser.add_argument("repo", nargs="?", default=".", help="Путь к корню Eclipse-Test-2")
    args = parser.parse_args()
    root = Path(args.repo).resolve()

    targets = {
        Path("src/hacks/Global/TPSBypass.cpp"): transform_tps,
        Path("src/modules/gui/imgui/imgui.cpp"): transform_imgui,
        Path("src/modules/gui/theming/manager.cpp"): transform_manager,
    }

    updated: dict[Path, str] = {}
    for relative, transform in targets.items():
        path = root / relative
        if not path.is_file():
            raise RuntimeError(f"Файл не найден: {path}")
        original = path.read_text(encoding="utf-8")
        updated[path] = transform(original)

    for path, content in updated.items():
        backup = path.with_suffix(path.suffix + ".bak")
        if not backup.exists():
            shutil.copy2(path, backup)
        path.write_text(content, encoding="utf-8", newline="\n")
        print(f"Обновлён: {path.relative_to(root)}")
        print(f"Резервная копия: {backup.relative_to(root)}")

    print("Готово. Изменены только три исходных файла.")
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except Exception as exc:
        print(f"Ошибка: {exc}", file=sys.stderr)
        raise SystemExit(1)
