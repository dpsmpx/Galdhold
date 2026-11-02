cmake_minimum_required(VERSION 3.20)
project(galdhold C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# -ffast-math — но без -ffinite-math-only. Полный -ffast-math разрешает
# компилятору считать, что NaN и бесконечностей нет, и тогда проверки
# std::isfinite / std::isnan / x == x, на которых стоят спасение игрока
# с нечисловым положением, прокрутка, снаряды и настройки из файла,
# выбрасываются, а бесконечность «пути нет» в гидросети сравнивается
# как угодно. clang 18 предупреждает об этом (-Wnan-infinity-disabled);
# hostcheck собирает без -ffast-math и этого не видит — за флагом
# следит его проверка «сборка: NaN и бесконечность в release».
#
# LTO включается и на компиляции, и на линковке разделяемой библиотеки —
# native-lib собирается как SHARED, поэтому CMAKE_EXE_LINKER_FLAGS к ней
# не применяется. Выключается переключателем: линковка с LTO держит в
# памяти сразу весь модуль, и на машине с малым объёмом ОЗУ процесс
# убивает ядро — сборка обрывается без внятного сообщения.
option(VOXEL_LTO "Межмодульная оптимизация при сборке release" ON)

if(VOXEL_LTO)
    set(VOXEL_LTO_FLAG "-flto")
else()
    set(VOXEL_LTO_FLAG "")
    message(STATUS "LTO выключена (VOXEL_LTO=OFF)")
endif()

# -ffp-contract=off — без слияния a*b+c в одну операцию FMA. На ARM64
# FMA есть всегда, и -ffast-math сливал умножение со сложением там, где
# x86 считает их порознь: последний бит выходил другим, и мир по тому же
# зерну на телефоне отличался от мира на компьютере (DECISIONS Р2, «Один
# мир на всех платформах»). Файлы генератора к тому же строгие целиком
# (STRICT_FP_BEGIN, core/det_math.h); флаг здесь — чтобы и встроенные
# функции заголовков, общие у генератора с остальной игрой, были одни.
set(CMAKE_CXX_FLAGS_RELEASE "-O2 -ffast-math -fno-finite-math-only -ffp-contract=off -fno-exceptions -fno-rtti ${VOXEL_LTO_FLAG}")
# Отладочный тип — тоже -O2, как у APK полигона. Отладочный APK и есть
# то, что ставится на телефон: сборки для скачивания лежат в ветке
# apk-build (CLAUDE.md), release без своего ключа не собирают. С -O0 все числа процессора с телефона —
# логика по тактам, запись команд, генерация — мерили компилятор, а не
# игру. Отладчик по шагам на телефоне не применяется; символы остаются
# (-g) — по ним tools/symbolize.sh читает отчёт о падении. От release
# отличается только LTO: ради скорости сборки.
set(CMAKE_CXX_FLAGS_DEBUG   "-O2 -g -ffast-math -fno-finite-math-only -ffp-contract=off -fno-exceptions -fno-rtti")
set(CMAKE_SHARED_LINKER_FLAGS_RELEASE "${VOXEL_LTO_FLAG}")

add_compile_definitions(
    GLM_FORCE_DEPTH_ZERO_TO_ONE   # Vulkan: глубина в [0,1], а не [-1,1]
    GLM_FORCE_RADIANS
    VK_USE_PLATFORM_ANDROID_KHR   # открывает vkCreateAndroidSurfaceKHR
    ENTT_NO_ETO                   # EnTT хранит и пустые компоненты-теги
)

# ============================================================
# android_native_app_glue из NDK: реализует NativeActivity и
# вызывает android_main. Собственных копий в репозитории нет.
# ============================================================
if(DEFINED ANDROID_NDK)
    set(GLUE_DIR "${ANDROID_NDK}/sources/android/native_app_glue")
    if(NOT EXISTS "${GLUE_DIR}/android_native_app_glue.c")
        message(FATAL_ERROR
            "native_app_glue не найден в NDK: ${GLUE_DIR}. "
            "Проверьте ANDROID_NDK_HOME.")
    endif()
    add_library(native_app_glue STATIC "${GLUE_DIR}/android_native_app_glue.c")
    target_include_directories(native_app_glue PUBLIC "${GLUE_DIR}")
endif()

# Отпечаток сборки в журнале. Без него по логу с устройства нельзя
# сказать, какая именно версия установлена, и починенная ошибка
# выглядит как непочиненная.
#
# Считается на КАЖДУЮ сборку, а не при настройке CMake: настройка
# происходит однажды и переиспользуется, поэтому прежняя метка
# застревала и подписывала свежие сборки давнишним коммитом. Подробности
# и пометка «грязный» — в cmake/build_sha.cmake.
set(VOXEL_SHA_DIR ${CMAKE_CURRENT_BINARY_DIR}/generated)
set(VOXEL_SHA_H   ${VOXEL_SHA_DIR}/build_sha.h)
file(MAKE_DIRECTORY ${VOXEL_SHA_DIR})
add_custom_target(voxel_build_sha ALL
    COMMAND ${CMAKE_COMMAND}
            -DOUT=${VOXEL_SHA_H}
            -DSRC=${CMAKE_CURRENT_SOURCE_DIR}
            -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/build_sha.cmake
    BYPRODUCTS ${VOXEL_SHA_H}
    COMMENT "отпечаток сборки")

# ============================================================
# Движок — своя цель сборки (решение Р1): voxel_engine собирается
# только из движковых исходников (список — cmake/engine_sources.cmake,
# общий с tools/desktop) и не видит игры. Библиотека объектная: в
# libnative-lib.so входят все её объекты, как и раньше, когда
# исходники движка стояли в общем списке. Что движок линкуется сам,
# без игры, проверяет tools/hostcheck/run.sh --engine.
# ============================================================
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/engine_sources.cmake)

set(VOXEL_WARNINGS
    -Wall -Wextra
    -Wno-unused-parameter
    # Структуры Vulkan инициализируются как VkXxx{VK_STRUCTURE_TYPE_...}:
    # остальные поля зануляются, и предупреждение про pNext — шум.
    -Wno-missing-field-initializers
    -fvisibility=hidden
)

add_library(voxel_engine OBJECT
    ${VOXEL_ENGINE_SOURCES}
    ${VOXEL_ENGINE_ANDROID_SOURCES}
)

target_include_directories(voxel_engine PUBLIC src)

# Заголовочные зависимости: GLM, EnTT и toml++. Все скачивает
# tools/hostcheck/run.sh --deps в third_party/ (CI — своим шагом), в
# репозиторий они не коммитятся.
set(TP_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../../../third_party")

if(EXISTS "${TP_DIR}/glm/glm")
    target_include_directories(voxel_engine SYSTEM PUBLIC "${TP_DIR}/glm")
else()
    message(FATAL_ERROR
        "GLM не найден в third_party/glm. Запустите tools/hostcheck/run.sh --deps — он её скачает.")
endif()

# EnTT — ECS из ТЗ 3.2. Собирается без исключений и RTTI.
if(EXISTS "${TP_DIR}/entt/include/entt/entt.hpp")
    target_include_directories(voxel_engine SYSTEM PUBLIC "${TP_DIR}/entt/include")
else()
    message(FATAL_ERROR
        "EnTT не найден в third_party/entt. Запустите tools/hostcheck/run.sh --deps — он её скачает.")
endif()

# toml++ — разбор файлов контента (решение Р11). Заголовочная; её
# включает одна единица трансляции движка, src/data/toml.cpp, поэтому
# игре она не видна.
if(EXISTS "${TP_DIR}/tomlplusplus/include/toml++/toml.hpp")
    target_include_directories(voxel_engine SYSTEM PRIVATE "${TP_DIR}/tomlplusplus/include")
else()
    message(FATAL_ERROR
        "toml++ не найден в third_party/tomlplusplus. Запустите tools/hostcheck/run.sh --deps — он её скачает.")
endif()

target_compile_options(voxel_engine PRIVATE ${VOXEL_WARNINGS})

# Платформа Android движка стоит на android_native_app_glue.
if(TARGET native_app_glue)
    target_link_libraries(voxel_engine PUBLIC native_app_glue)
endif()

target_link_libraries(voxel_engine PUBLIC z)

# libaaudio намеренно НЕ линкуется: она появилась в API 26, а минимум
# по ТЗ — API 24. Запись DT_NEEDED на неё сделала бы .so незагружаемым
# на Android 7.0/7.1 — приложение не стартовало бы вообще, вместо того
# чтобы просто работать без звука. Символы берутся через dlopen в
# platform/android/aaudio_output.cpp.
target_link_libraries(voxel_engine PUBLIC
    android
    log
    vulkan
)

# ============================================================
# Galdhold: игра поверх движка.
# ============================================================
add_library(native-lib SHARED
    src/main.cpp
    src/content/content.cpp

    # Сеанс мира: состояние и один конвейер такта — для игры и проверок
    src/game/world_session.cpp

    # Окно отладки: страницы из снимка замеров (сбор — в движке)
    src/debug/debug_report.cpp

    # Настройки, строки игры, таймер игры
    src/config/localization.cpp
    src/config/playtime.cpp
    src/config/settings.cpp
    src/config/settings_sweep.cpp

    # Мир: генерация, поселения, погода, огонь
    src/world/biome.cpp
    src/world/block_types.cpp
    src/world/prop_catalog.cpp
    src/world/chunk_manager.cpp
    src/world/enchant_altar.cpp
    src/world/features.cpp
    src/world/earthworks.cpp
    src/world/building_plan.cpp
    src/world/dungeon.cpp
    src/world/interiors.cpp
    src/world/slice.cpp
    src/world/story_sites.cpp
    src/world/village_deeds.cpp
    src/world/hazards.cpp
    src/world/fire.cpp
    src/world/cues.cpp
    src/world/spawn.cpp
    src/world/start_marker.cpp
    src/world/hydrology.cpp
    src/world/landform.cpp
    src/world/flora.cpp
    src/world/gen_layers.cpp
    src/world/terrain.cpp
    src/world/weather.cpp

    # Рендер игры: слой сцены (существа, предметы, снаряды) и модели
    src/render/entity_layer.cpp
    src/render/item_renderer.cpp
    src/render/flora_models.cpp
    src/render/mob_renderer.cpp
    src/render/npc_renderer.cpp
    src/render/projectile_renderer.cpp

    # Игрок
    src/player/player.cpp
    src/player/player_rig.cpp
    src/player/screen_action.cpp

    # Управление: мышь и клавиатура на компьютере (К5, W3)
    src/controls/bindings.cpp
    src/controls/desktop_controls.cpp

    # Интерфейс
    src/ui/control_icons.cpp
    src/ui/logo_icon.cpp
    src/ui/drag_drop.cpp
    src/ui/slider.cpp
    src/ui/game_atlas.cpp
    src/ui/ui_system.cpp
    src/ui/ui_system_book.cpp
    src/ui/ui_system_button_layout.cpp
    src/ui/ui_system_craft.cpp
    src/ui/ui_system_hud.cpp
    src/ui/ui_system_map.cpp
    src/ui/ui_system_map_markers.cpp
    src/ui/ui_system_inventory.cpp
    src/ui/ui_system_menu.cpp
    src/ui/ui_system_pause.cpp
    src/ui/ui_system_presentation.cpp
    src/ui/ui_system_progression.cpp
    src/ui/ui_system_settings.cpp
    src/ui/ui_system_talk.cpp
    src/ui/settings_graphics.cpp
    src/ui/debug_window.cpp
    src/ui/loading_screen.cpp

    # Мобы
    src/mobs/mob_ai.cpp
    src/entity/creature_info.cpp
    src/entity/motion.cpp
    src/entity/mob_rigs.cpp
    src/entity/showcase.cpp
    src/mobs/mob_def.cpp
    src/mobs/spawner.cpp
    src/mobs/boss_profile.cpp

    # Бой
    src/combat/combat_controller.cpp
    src/combat/components.cpp
    src/combat/damage.cpp
    src/combat/enchantment.cpp
    src/combat/focus.cpp
    src/combat/hurt_marks.cpp
    src/combat/guard.cpp
    src/combat/hit_detection.cpp
    src/combat/projectile.cpp
    src/combat/resonance.cpp
    src/combat/spatial_hash.cpp
    src/combat/spells.cpp
    src/combat/status_effects.cpp
    src/combat/weapon.cpp

    # Прогрессия
    src/progression/abilities.cpp
    src/progression/attributes.cpp
    src/progression/progression.cpp
    src/progression/resource_regen.cpp
    src/progression/skill_tree.cpp

    # Фракции
    src/factions/faction.cpp

    # Квесты
    src/quests/quest.cpp
    src/quests/quest_def.cpp
    src/quests/quest_text.cpp
    src/quests/quest_generator.cpp
    src/quests/story.cpp
    src/quests/errands.cpp

    # NPC
    src/npc/dialogue.cpp
    src/npc/npc_ai.cpp
    src/npc/npc_rig.cpp
    src/npc/npc_def.cpp
    src/npc/npc_spawner.cpp
    src/npc/gather_world.cpp

    # Поселения: жители, склад, время
    src/settlement/profession.cpp
    src/settlement/settlement.cpp
    src/settlement/situation.cpp
    src/settlement/stocks.cpp
    src/settlement/memory.cpp

    # Презентация: ролик по отдельному миру
    src/present/autopilot.cpp
    src/present/director.cpp
    src/present/presentation.cpp
    src/present/scene.cpp
    src/present/script.cpp

    # Сохранения игры: что лежит в слоте
    src/save/save_inventory.cpp
    src/save/save_manager.cpp
    src/save/save_npc.cpp
    src/save/save_player.cpp

    # Предметы и инвентарь
    src/items/currency.cpp
    src/items/gathering.cpp
    src/items/inventory.cpp
    src/items/item_def.cpp
    src/items/tools.cpp
    src/items/item_models.cpp
    src/items/item_pickup.cpp
    src/items/item_stack.cpp
    src/items/item_use.cpp
    src/items/throwable.cpp
    src/items/loot_table.cpp

    # Крафт
    src/crafting/crafting.cpp
    src/crafting/recipe.cpp

    # Торговля
    src/trade/trade.cpp

    # Книги: общий класс книг (книга рецептов — первая)
    src/books/book.cpp

    # Карта участника: исследованная земля и открытые места (3.3.9); где
    # место — словами (3.3.4, шаг 6)
    src/map/known_map.cpp
    src/map/place_words.cpp

    # Звук игры: события, музыка, реестр звуков
    src/audio/audio_events.cpp
    src/audio/music.cpp
    src/audio/sound_registry.cpp
)

# Движок входит в библиотеку игры целиком и приносит с собой свои
# пути заголовков (src/, GLM, EnTT) и системные библиотеки.
target_link_libraries(native-lib PRIVATE voxel_engine)
target_compile_options(native-lib PRIVATE ${VOXEL_WARNINGS})

add_dependencies(native-lib voxel_build_sha)
target_include_directories(native-lib PRIVATE ${VOXEL_SHA_DIR})

if(TARGET native_app_glue)
    target_link_libraries(native-lib PRIVATE native_app_glue)

    # Без этой строки приложение падает мгновенно и без следа.
    #
    # native_app_glue — статическая библиотека, а из неё линковщик берёт
    # только те объекты, на чьи символы кто-то ссылается. На
    # ANativeActivity_onCreate не ссылается никто: его ищет система
    # через dlsym уже в рантайме. В результате glue не попадает в .so
    # вовсе, NativeActivity не находит точку входа и убивает процесс
    # ещё до первой нашей строки — ни логов, ни отчёта о падении.
    #
    # -u объявляет символ нужным, и объект вытягивается из архива.
    target_link_options(native-lib PRIVATE -u ANativeActivity_onCreate)
    # Страницы памяти 16 КБ (Google Play — для targetSdk 35 и выше):
    # сегменты LOAD выровнены на 16384. NDK r28+ делает это сам; флаги
    # здесь — чтобы смена NDK на старый не вернула 4 КБ молча.
    # Проверка — tools/hostcheck/check_android_api.py.
    target_link_options(native-lib PRIVATE "-Wl,-z,max-page-size=16384" "-Wl,-z,common-page-size=16384")
endif()
