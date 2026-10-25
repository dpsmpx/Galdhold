#!/usr/bin/env python3
"""Граница движка: движковые файлы не включают игровые.

Решение Р1 (docs/direction/DECISIONS.md): движок логически
самостоятелен и не зависит от Galdhold. Движок и игра лежат в одном
дереве исходников, и граница проведена этой картой: каждый файл
`app/src/main/cpp/src` — движок или игра. Смешанных, где лежало и то
и другое, больше нет (шаг 1.8); новый такой файл делится сразу.

Проверка падает, если движковый файл включает игровой.
Исключений нет: долг, записанный при проведении границы (38 включений),
выплачен на этапе 1.2, и новый не заводится — зависимость движка от
игры решается интерфейсом или реестром движка, который игра наполняет.

Новый файл в каталоге, целиком отданном движку (core/, vk/, …),
становится движковым сам. В смешанных каталогах новый файл по
умолчанию игровой: движковым его делает строка в ENGINE.

Та же карта делит сборку (этап 1.8): движковые .cpp — ровно список
цели voxel_engine (app/src/main/cpp/cmake/engine_sources.cmake),
игровые — ровно список native-lib (app/src/main/cpp/CMakeLists.txt).
Проверки движка (tools/hostcheck/engine_tests.cpp) и полигон движка
(polygon/src) включают только движок: они собираются без игры.

С ключом --changed ФАЙЛ… печатает, что задевают изменённые файлы:
engine — движок (или то, что к игре не отнести), иначе game. По
этому CI решает, запускать ли проверки движка.
"""
import fnmatch
import os
import re
import sys

PROJ = os.path.normpath(os.path.join(os.path.dirname(__file__), "..", ".."))
CPP = os.path.join(PROJ, "app", "src", "main", "cpp")
SRC = os.path.join(CPP, "src")
ENGINE_CMAKE = os.path.join(CPP, "cmake", "engine_sources.cmake")
GAME_CMAKE = os.path.join(CPP, "CMakeLists.txt")
ENGINE_TESTS = os.path.join(PROJ, "tools", "hostcheck", "engine_tests.cpp")
POLYGON = os.path.join(PROJ, "polygon", "src")

# Движок. Шаблоны относительно src/.
ENGINE = [
    "core/*",
    "platform/*",
    "ecs/entity.h", "ecs/registry.h", "ecs/components.h", "ecs/interpolation.h",
    "ecs/stable_id.h", "sim/*", "data/*", "i18n/*",
    "vk/*",
    "render/block_outline.*", "render/box_instance.h", "render/camera.h",
    "render/render_system.*", "render/scene_layer.h",
    "render/chunk_renderer.*",
    "render/composite.*", "render/creature_models.*", "render/cube_mesh.cpp",
    "render/flora_batch.*",
    "render/flora_catalog.*",
    "render/flora_pipeline.h", "render/flora_renderer.*",
    "render/frame_budget.*", "render/graphics_ubo.h", "render/instance_ring.h",
    "render/live_water.h",
    "render/iso_*", "render/lights.*", "render/mesh_builder.*",
    "render/mesh_table.*", "render/outline_mesh.*", "render/pass_sweep.*",
    "render/ladder_look.*", "render/ladder_sweep.*",
    "render/precip_instances.*", "render/shadow_*", "render/skybox.*",
    "render/voxel_model*", "render/voxel_pipeline.*",
    "world/block.h", "world/block.cpp", "world/flora_kinds.*",
    "world/block_light.*", "world/chunk.*", "world/chunk_pool.h", "world/voxel_layers.*",
    "world/voxel_world.*", "world/world_source.h",
    "world/noise.*", "world/particles.*", "world/precipitation.*",
    "world/day_cycle.h", "world/world_spec.*", "world/ai/*",
    "physics/*",
    "input/touch.*",
    "audio/audio_engine.*", "audio/sound.*", "audio/voice.h",
    "config/graphics.*", "config/engine_settings.h",
    "save/zlib_util.*", "save/save_format.h", "save/save_slot.*", "save/save_file.*",
    "save/world_delta.*", "save/save_export.*", "save/world_catalog.*",
    "ui/ui_context.*", "ui/ui_renderer.*", "ui/scroll.*", "ui/ui_atlas.*",
    "ui/text_entry.*", "ui/font_data.h", "ui/ui_types.h",
    "ui/preview_atlas.*",
    "entity/rig.h", "entity/locomotion.h", "entity/part_models.*",
    "entity/humanoid_rig.*", "entity/beast_rig.*",
]

INCLUDE = re.compile(r'^\s*#\s*include\s+"([^"]+)"', re.M)


def classify(rel):
    return "engine" if any(fnmatch.fnmatch(rel, p) for p in ENGINE) else "game"


def resolve(rel_file, inc):
    """Путь включения относительно src/ или None, если это не наш файл."""
    cand = os.path.normpath(os.path.join(os.path.dirname(rel_file), inc))
    if os.path.isfile(os.path.join(SRC, cand)):
        return cand.replace(os.sep, "/")
    if os.path.isfile(os.path.join(SRC, inc)):
        return os.path.normpath(inc).replace(os.sep, "/")
    return None


def cmake_sources(path, block=None):
    """Файлы src/…cpp из CMake-файла: из всего или из блока `block(`…`)`."""
    with open(path, encoding="utf-8") as fh:
        text = re.sub(r"#[^\n]*", "", fh.read())
    if block is not None:
        at = text.find(block)
        if at < 0:
            return None
        text = text[at:text.find(")", at)]
    return [s[len("src/"):] for s in re.findall(r"src/[A-Za-z0-9_/.-]+\.cpp", text)]


def check_build_lists(files):
    """Списки сборки совпадают с картой: движок — в voxel_engine, игра — в native-lib."""
    ok = True
    cpp = [f for f in files if f.endswith(".cpp")]
    engine = cmake_sources(ENGINE_CMAKE)
    game = cmake_sources(GAME_CMAKE, "add_library(native-lib SHARED")
    if game is None:
        print("✗ в CMakeLists.txt нет цели native-lib")
        return False
    for name, listed, want, where in (
            ("движок", engine, "engine", "cmake/engine_sources.cmake"),
            ("игра", game, "game", "CMakeLists.txt (native-lib)")):
        for f in sorted(set(listed)):
            if f not in files:
                print(f"✗ {where}: нет такого файла: src/{f}")
                ok = False
            elif classify(f) != want:
                print(f"✗ {where}: src/{f} по карте границы — {classify(f)}, а не {name}")
                ok = False
        dup = sorted({f for f in listed if listed.count(f) > 1})
        for f in dup:
            print(f"✗ {where}: src/{f} перечислен дважды")
            ok = False
        for f in cpp:
            if classify(f) == want and f not in listed:
                print(f"✗ {where}: не перечислен src/{f} ({name})")
                ok = False
    return ok


def check_engine_tests():
    """Проверки движка включают только движок."""
    if not os.path.isfile(ENGINE_TESTS):
        print("✗ нет tools/hostcheck/engine_tests.cpp")
        return False
    with open(ENGINE_TESTS, encoding="utf-8") as fh:
        text = fh.read()
    ok = True
    here = os.path.dirname(ENGINE_TESTS)
    for m in INCLUDE.finditer(text):
        inc = m.group(1)
        if os.path.isfile(os.path.join(here, inc)):
            continue          # своё: общий каркас проверок
        tgt = inc if os.path.isfile(os.path.join(SRC, inc)) else None
        if tgt is None:
            print(f"✗ engine_tests.cpp: не найден {inc}")
            ok = False
        elif classify(tgt) != "engine":
            print(f"✗ проверки движка включают игру: {inc} ({classify(tgt)})")
            ok = False
    return ok


# Заголовки, которые пишет сборка, а не исходники: отпечаток коммита
# (app/src/main/cpp/cmake/build_sha.cmake). Ни движку, ни игре они не
# принадлежат, и в дереве исходников их нет.
GENERATED = {"build_sha.h"}


def check_polygon():
    """Полигон (решение Р5) включает только движок и свои файлы."""
    if not os.path.isdir(POLYGON):
        print("✗ нет polygon/src")
        return False
    ok = True
    for n in sorted(os.listdir(POLYGON)):
        if not n.endswith((".h", ".cpp")):
            continue
        with open(os.path.join(POLYGON, n), encoding="utf-8") as fh:
            text = fh.read()
        for m in INCLUDE.finditer(text):
            inc = m.group(1)
            if os.path.isfile(os.path.join(POLYGON, inc)):
                continue      # свой файл полигона
            if inc in GENERATED:
                continue
            if not os.path.isfile(os.path.join(SRC, inc)):
                print(f"✗ polygon/src/{n}: не найден {inc}")
                ok = False
            elif classify(inc) != "engine":
                print(f"✗ полигон включает игру: polygon/src/{n} → {inc}")
                ok = False
    return ok


def changed(paths):
    """engine, если изменение задевает движок или его не отнести к игре."""
    for p in paths:
        p = p.replace(os.sep, "/")
        if p.startswith("app/src/main/cpp/src/"):
            if classify(p[len("app/src/main/cpp/src/"):]) == "engine":
                return "engine"
            continue
        # Контент и документы игры движок не трогают. Всё прочее —
        # шейдеры, сборка, проверки, CI — может задеть и его.
        if p.startswith("app/src/main/data/") or p.startswith(("docs/", "ROADMAP/")) \
                or p.endswith(".md"):
            continue
        return "engine"
    return "game"


def main():
    if len(sys.argv) > 1 and sys.argv[1] == "--changed":
        print(changed(sys.argv[2:]))
        return 0

    files = []
    for root, _, names in os.walk(SRC):
        for n in names:
            if n.endswith((".h", ".cpp")):
                files.append(os.path.relpath(os.path.join(root, n), SRC).replace(os.sep, "/"))
    files.sort()

    ok = True
    # Шаблон, которому не соответствует ни один файл, — след
    # переименования: граница молча перестала бы охватывать файл.
    for pat in ENGINE:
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

    for f, t in sorted(found):
        print(f"✗ движок включает игру: {f} → {t}")
    ok = ok and not found

    ok = check_build_lists(files) and ok
    ok = check_engine_tests() and ok
    ok = check_polygon() and ok

    counts = {"engine": 0, "game": 0}
    for f in files:
        counts[classify(f)] += 1
    print(f"  файлов: движок {counts['engine']}, игра {counts['game']}")
    if ok:
        print("✓ Граница движка: движок от игры не зависит, сборка и проверки "
              "разделены по карте")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
