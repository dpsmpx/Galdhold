#!/usr/bin/env bash
# ============================================================
# Настоящий Vulkan на хосте: те же .spv, тот же конвейер и тот же
# проход рендера, что в APK. Кадр рисуется программной реализацией
# Vulkan (lavapipe) в память, слой проверки включён.
#
#   ./tools/vkcheck/run.sh
#   ./tools/vkcheck/run.sh --pos 52.8 1.1 --out /tmp/a.ppm
# ============================================================
set -eu

PROJ="$(cd "$(dirname "$0")/../.." && pwd)"
OUT="$PROJ/build/vkcheck"
TP="$PROJ/third_party"
SRC="$PROJ/app/src/main/cpp/src"
CXX="${CXX:-clang++}"

command -v "$CXX" >/dev/null 2>&1 || { echo "vkcheck: не найден $CXX"; exit 1; }
[ -d "$TP/glm/glm" ] || { echo "vkcheck: нет third_party/glm — сначала ./tools/hostcheck/run.sh"; exit 1; }

# Программная реализация Vulkan. Без неё на машине сборки нет ни
# одного устройства, и проверять нечем.
for icd in /usr/share/vulkan/icd.d/lvp_icd.json \
           /usr/share/vulkan/icd.d/lvp_icd.x86_64.json; do
    [ -f "$icd" ] && export VK_ICD_FILENAMES="$icd" && break
done
if [ -z "${VK_ICD_FILENAMES:-}" ]; then
    echo "vkcheck: не найден программный драйвер Vulkan (mesa-vulkan-drivers, lavapipe)"
    echo "         установите: apt-get install -y mesa-vulkan-drivers vulkan-validationlayers"
    exit 1
fi

mkdir -p "$OUT"

. "$PROJ/tools/glsl-cc.sh"
glsl_find || { echo "vkcheck: $(glsl_hint)"; exit 1; }

# Сборка — только если что-то поменялось: hostcheck зовёт инструмент
# десяток раз подряд (погода, дождь, ночь, крапчатость, режимы
# графики), и пересобирать одно и то же каждый раз — минуты впустую.
# Признак — метка сборки новее всех исходников, шейдеров и самого
# сценария. VKCHECK_REBUILD=1 — собрать заново в любом случае.
FLAGS=(-std=c++20 -O1 -g
       -D__ANDROID__ -DGLM_FORCE_DEPTH_ZERO_TO_ONE -DGLM_ENABLE_EXPERIMENTAL -DHOSTCHECK=1
       -DVK_USE_PLATFORM_ANDROID_KHR
       -I "$SRC" -I "$PROJ/tools/hostcheck/include" -isystem "$TP/glm"
       -isystem "$TP/Vulkan-Headers/include" -isystem "$TP/entt/include" -isystem "$TP/tomlplusplus/include")
# Отпечаток флагов и компилятора: смена флагов делает объекты
# устаревшими сама, без VKCHECK_REBUILD (хвосты #181).
FLAGS_ID="$(printf '%s\n' "${CXX:-}" "${FLAGS[@]}" | sha1sum | cut -c1-16)"
STAMP="$OUT/.built"
FRESH=""
if [ -z "${VKCHECK_REBUILD:-}" ] && [ -x "$OUT/vkcheck" ] && [ -f "$STAMP" ] &&
   [ "$(cat "$OUT/.flags" 2>/dev/null)" = "$FLAGS_ID" ] &&
   [ -z "$(find "$SRC" "$PROJ/tools/vkcheck" "$PROJ/tools/presentstate" "$PROJ/app/src/main/cpp/shaders" \
                "$PROJ/tools/hostcheck/include" -newer "$STAMP" -type f 2>/dev/null | head -1)" ]; then
    FRESH=1
fi

if [ -z "$FRESH" ]; then
echo "==> Шейдеры ($GLSL_CC)..."
# Собираются в каталог ИНСТРУМЕНТА, а не в app/src/main/assets.
#
# Раньше — прямо в поставку, откуда gradle пакует APK. Этого хватило,
# чтобы отправить на устройство APK со старым voxel.frag: прогон A/B
# оставил там шейдеры из git stash, gradle их и упаковал, а замер на
# устройстве молча повторил прежние числа. Инструмент не имеет права
# писать в поставку — ни файлов, ни своих.
mkdir -p "$OUT/assets/shaders"
for f in "$PROJ"/app/src/main/cpp/shaders/*.vert "$PROJ"/app/src/main/cpp/shaders/*.frag; do
    [ -e "$f" ] || continue
    base="$(basename "$f")"
    glsl_compile "$f" "$OUT/assets/shaders/$base.spv" >/dev/null
done

# Отладочные фрагментные шейдеры инструмента: вершинный при этом
# остаётся настоящим, игровым.
for m in 0 1 2 3 4 5; do
    glsl_compile "$PROJ/tools/vkcheck/debug.frag" \
                 "$OUT/assets/shaders/debug$m.frag.spv" "-DMODE=$m" >/dev/null
done

echo "==> Сборка..."
# По объекту на исходник и параллельно, как quick.sh: одним вызовом
# компилятора на все шесть десятков файлов любая правка стоила минут
# десять в Termux. Объект устарел — новее его сам исходник или любой
# заголовок из его списка зависимостей (-MMD).
SRCS=(
    "$PROJ/tools/vkcheck/vkcheck.cpp"
    "$SRC"/vk/{vk_buffer,vk_pipeline,vk_shader,vk_descriptors,vk_renderpass,vk_scene_target}.cpp
    "$SRC"/platform/dir_assets.cpp "$SRC"/data/toml.cpp
    "$SRC"/render/{mesh_builder,voxel_pipeline,voxel_model,flora_models,flora_batch,flora_catalog,creature_models,cube_mesh,precip_instances,shadow_map,shadow_cascades,composite,outline_mesh}.cpp
    "$SRC"/entity/{part_models,mob_rigs,beast_rig,humanoid_rig,showcase}.cpp
    "$SRC"/npc/{npc_rig,npc_def}.cpp "$SRC"/player/player_rig.cpp "$SRC"/mobs/mob_def.cpp
    "$SRC"/present/{scene,script}.cpp "$SRC"/combat/weapon.cpp
    "$SRC"/items/{item_def,item_models}.cpp "$SRC"/config/{localization,settings,graphics}.cpp "$SRC"/i18n/dictionary.cpp
    "$SRC"/world/{chunk,block_light,voxel_layers,block,block_types,flora_kinds,terrain,biome,noise,features,earthworks,building_plan,dungeon,interiors,slice,story_sites,hydrology,landform,flora,spawn,start_marker}.cpp
    "$SRC"/core/crashlog.cpp "$SRC"/core/debug_metrics.cpp "$SRC"/core/det_math.cpp "$SRC"/core/log_ring.cpp
    "$SRC"/core/shared_dir.cpp
    "$SRC"/core/file_io.cpp
)
OBJ_DIR="$OUT/obj"
mkdir -p "$OBJ_DIR"
if [ -n "${VKCHECK_REBUILD:-}" ] || [ "$(cat "$OBJ_DIR/.flags" 2>/dev/null)" != "$FLAGS_ID" ]; then
    rm -f "$OBJ_DIR"/*.o "$OBJ_DIR"/*.d
fi
echo "$FLAGS_ID" > "$OBJ_DIR/.flags"
stale() {
    local obj="$1" dep="${1%.o}.d" f
    [ -f "$obj" ] && [ -f "$dep" ] || return 0
    for f in $(sed -e 's/\\$//' -e 's/^[^:]*://' "$dep"); do
        [ "$f" -nt "$obj" ] && return 0
    done
    return 1
}
JOBS="$(nproc 2>/dev/null || echo 4)"
OBJS=()
running=0
built=0
rm -f "$OBJ_DIR"/*.failed
for src in "${SRCS[@]}"; do
    obj="$OBJ_DIR/$(echo "${src#"$PROJ"/}" | tr '/' '_' | sed 's/\.cpp$/.o/')"
    OBJS+=("$obj")
    stale "$obj" || continue
    built=$((built + 1))
    ( "$CXX" "${FLAGS[@]}" -MMD -MF "${obj%.o}.d" -c -o "$obj" "$src" 2> "${obj%.o}.err" ||
      { rm -f "$obj"; touch "${obj%.o}.failed"; } ) &
    running=$((running + 1))
    if [ "$running" -ge "$JOBS" ]; then wait -n || true; running=$((running - 1)); fi
done
wait
for o in "${OBJS[@]}"; do [ -s "${o%.o}.err" ] && cat "${o%.o}.err"; done
if ls "$OBJ_DIR"/*.failed >/dev/null 2>&1; then
    echo "vkcheck: не собрались: $(ls "$OBJ_DIR"/*.failed | sed 's|.*/||; s|\.failed$|.cpp|' | tr '\n' ' ')"
    exit 1
fi
echo "    пересобрано $built из ${#OBJS[@]} файлов (-j$JOBS)"
"$CXX" "${FLAGS[@]}" -o "$OUT/vkcheck" "${OBJS[@]}" -lvulkan -ldl -lpthread
echo "$FLAGS_ID" > "$OUT/.flags"
touch "$STAMP"
else
echo "==> Сборка: без изменений, берём готовую"
fi

echo "==> Кадр..."
cd "$PROJ"
"$OUT/vkcheck" --out "$OUT/frame.ppm" --assets "$OUT/assets" \
              --debug-assets "$OUT/assets" "$@" || rc=$?
rc=${rc:-0}

# PPM в PNG — своими руками, без Pillow.
#
# Раньше здесь звался Pillow под защитой "import PIL". Защита
# оказалась не той: сам пакет PIL импортируется, а нужный ему
# PIL.Image тянет бинарный модуль, и вот его может не быть в системе
# (или он собран под другую версию python — ровно так и вышло).
# Питон падал, а при set -e вместе с ним падала ВСЯ проверка графики,
# хотя кадр к тому времени был отрисован и проверен, и слой проверки
# не сказал ни слова.
#
# Картинка нужна человеку, а не проверке, поэтому её отсутствие не
# может ронять проверку. Кодировщик PNG без внешних пакетов влезает в
# два десятка строк стандартной библиотеки — зависимость того не стоила.
if command -v python3 >/dev/null 2>&1; then
    python3 "$PROJ/tools/vkcheck/ppm2png.py" "$OUT/frame.ppm" "$OUT/frame.png" \
        || echo "vkcheck: png не сделан (кадр в .ppm на месте)"
fi
exit $rc
