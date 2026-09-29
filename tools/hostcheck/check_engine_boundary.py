#!/usr/bin/env python3
"""Граница движка: движковые файлы не включают игровые.

Решение Р1 (docs/direction/DECISIONS.md): движок логически
самостоятелен и не зависит от VoxelRPG. Пока движок и игра лежат в
одном дереве исходников, граница проведена этой картой: каждый файл
`app/src/main/cpp/src` — движок, игра или «смешанный» (в нём сейчас и
то и другое; его предстоит разделить).

Проверка падает, если:
- движковый файл включает игровой или смешанный, и этого нет в списке
  KNOWN — долге, записанном на момент проведения границы;
- запись из KNOWN больше не нужна: нарушение устранено, а строка
  осталась. Список обязан только сокращаться, и сокращать его — сюда.

Новый файл в каталоге, целиком отданном движку (core/, vk/, …),
становится движковым сам. В смешанных каталогах новый файл по
умолчанию игровой: движковым его делает строка в ENGINE.
"""
import fnmatch
import os
import re
import sys

PROJ = os.path.normpath(os.path.join(os.path.dirname(__file__), "..", ".."))
SRC = os.path.join(PROJ, "app", "src", "main", "cpp", "src")

# Движок. Шаблоны относительно src/.
ENGINE = [
    "core/*",
    "ecs/entity.h", "ecs/registry.h", "ecs/components.h",
    "vk/*",
    "render/block_outline.*", "render/camera.h", "render/chunk_renderer.*",
    "render/composite.*", "render/cube_mesh.cpp", "render/flora_batch.*",
    "render/flora_pipeline.h", "render/flora_renderer.*",
    "render/frame_budget.*", "render/graphics_ubo.h", "render/instance_ring.h",
    "render/iso_*", "render/lights.*", "render/mesh_builder.*",
    "render/mesh_table.*", "render/outline_mesh.*", "render/pass_sweep.*",
    "render/precip_instances.*", "render/shadow_*", "render/skybox.*",
    "render/voxel_model*", "render/voxel_pipeline.*",
    "world/chunk.*", "world/chunk_manager.*", "world/noise.*",
    "world/particles.*", "world/precipitation.*", "world/day_cycle.h",
    "world/world_spec.*", "world/ai/*", "world/debug_scene.*",
    "physics/*",
    "input/touch.*",
    "audio/audio_engine.*", "audio/sound.h",
    "config/graphics.*",
    "save/zlib_util.*", "save/save_format.h", "save/save_slot.*",
    "save/world_delta.*", "save/save_export.*",
    "ui/ui_context.*", "ui/ui_renderer.*", "ui/scroll.*", "ui/slider.*",
    "ui/text_entry.*", "ui/font_data.h", "ui/ui_types.h",
    "ui/preview_atlas.*",
    "entity/rig.h", "entity/locomotion.h", "entity/part_models.*",
    "entity/humanoid_rig.*", "entity/beast_rig.*",
]

# Смешанные: движковое и игровое в одном файле. Разделить.
MIXED = [
    "world/block.*",            # реестр блоков (движок) + блоки VoxelRPG
    "render/render_system.*",   # кадр движка + рендеры существ, предметов
    "audio/audio_types.h",      # типы звука + перечень звуков игры
    "config/localization.*",    # механизм перевода + ключи интерфейса игры
    "config/settings.*",        # графика и отладка + настройки игры
    "save/save_manager.*",      # слоты и файл + состав сохранения игры
    "ui/ui_atlas.*",            # шрифт + значки предметов
    "main.cpp",                 # цикл кадра + склейка игры + Android
]

# Нарушения на момент проведения границы: (движковый файл, что включает).
KNOWN = {
    ("audio/audio_engine.cpp", "audio/sound_registry.h"),
    ("audio/audio_engine.h", "audio/audio_types.h"),
    ("physics/character_controller.cpp", "world/block.h"),
    ("physics/collision.cpp", "world/block.h"),
    ("physics/creature_motion.cpp", "world/block.h"),
    ("physics/impact.h", "world/block.h"),
    ("physics/raycast.cpp", "world/block.h"),
    ("render/cube_mesh.cpp", "render/mob_renderer.h"),
    ("render/flora_batch.cpp", "render/flora_models.h"),
    ("render/flora_batch.h", "world/flora_types.h"),
    ("render/flora_renderer.cpp", "render/flora_models.h"),
    ("render/iso_snapshot.cpp", "world/block.h"),
    ("render/iso_snapshot.cpp", "world/flora.h"),
    ("render/iso_snapshot.h", "render/flora_models.h"),
    ("render/lights.cpp", "world/block.h"),
    ("render/lights.h", "world/block.h"),
    ("render/mesh_builder.cpp", "world/block.h"),
    ("render/outline_mesh.cpp", "render/mob_renderer.h"),
    ("render/precip_instances.h", "render/mob_renderer.h"),
    ("render/voxel_model_renderer.cpp", "render/mob_renderer.h"),
    ("save/world_delta.cpp", "world/block.h"),
    ("ui/slider.cpp", "ui/ui_theme.h"),
    ("ui/slider.cpp", "config/localization.h"),
    ("ui/ui_context.cpp", "ui/ui_atlas.h"),
    ("ui/ui_context.cpp", "ui/ui_theme.h"),
    ("ui/ui_context.h", "config/localization.h"),
    ("ui/ui_renderer.cpp", "ui/ui_atlas.h"),
    ("world/ai/pathfinding.cpp", "world/block.h"),
    ("world/chunk.cpp", "world/terrain.h"),
    ("world/chunk.h", "world/block.h"),
    ("world/chunk.h", "world/flora_types.h"),
    ("world/chunk_manager.cpp", "world/flora.h"),
    ("world/chunk_manager.cpp", "config/settings.h"),
    ("world/chunk_manager.h", "world/terrain.h"),
    ("world/chunk_manager.h", "world/features.h"),
    ("world/debug_scene.cpp", "world/block.h"),
    ("world/particles.cpp", "world/block.h"),
    ("world/precipitation.cpp", "world/block.h"),
}

INCLUDE = re.compile(r'^\s*#\s*include\s+"([^"]+)"', re.M)


def classify(rel):
    if any(fnmatch.fnmatch(rel, p) for p in ENGINE):
        return "engine"
    if any(fnmatch.fnmatch(rel, p) for p in MIXED):
        return "mixed"
    return "game"


def resolve(rel_file, inc):
    """Путь включения относительно src/ или None, если это не наш файл."""
    cand = os.path.normpath(os.path.join(os.path.dirname(rel_file), inc))
    if os.path.isfile(os.path.join(SRC, cand)):
        return cand.replace(os.sep, "/")
    if os.path.isfile(os.path.join(SRC, inc)):
        return os.path.normpath(inc).replace(os.sep, "/")
    return None


def main():
    files = []
    for root, _, names in os.walk(SRC):
        for n in names:
            if n.endswith((".h", ".cpp")):
                files.append(os.path.relpath(os.path.join(root, n), SRC).replace(os.sep, "/"))
    files.sort()

    ok = True
    # Шаблон, которому не соответствует ни один файл, — след
    # переименования: граница молча перестала бы охватывать файл.
    for pat in ENGINE + MIXED:
        if not any(fnmatch.fnmatch(f, pat) for f in files):
            print(f"✗ шаблон границы ни к чему не относится: {pat}")
            ok = False

    found = set()
    for f in files:
        if classify(f) != "engine":
            continue
        with open(os.path.join(SRC, f), encoding="utf-8") as fh:
            text = fh.read()
        for m in INCLUDE.finditer(text):
            tgt = resolve(f, m.group(1))
            if tgt and classify(tgt) != "engine":
                found.add((f, tgt))

    new = sorted(found - KNOWN)
    gone = sorted(KNOWN - found)
    for f, t in new:
        print(f"✗ движок включает игру: {f} → {t} ({classify(t)})")
    for f, t in gone:
        print(f"✗ нарушение устранено, уберите его из KNOWN: {f} → {t}")
    ok = ok and not new and not gone

    counts = {"engine": 0, "mixed": 0, "game": 0}
    for f in files:
        counts[classify(f)] += 1
    print(f"  файлов: движок {counts['engine']}, смешанных {counts['mixed']}, "
          f"игра {counts['game']}; известных нарушений {len(found & KNOWN)}")
    if ok:
        print("✓ Граница движка: новых зависимостей движка от игры нет")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
