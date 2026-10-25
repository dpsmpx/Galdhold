# ============================================================
# Исходники движка — цель voxel_engine (решение Р1,
# docs/direction/DECISIONS.md). Этот список общий: его включают сборка
# APK (app/src/main/cpp/CMakeLists.txt) и сборка для компьютера
# (tools/desktop/CMakeLists.txt). Пути — от app/src/main/cpp.
#
# Какой файл движковый, решает карта границы
# tools/hostcheck/check_engine_boundary.py; hostcheck сверяет с ней
# этот список: движковый файл вне списка или игровой в нём — ошибка.
# ============================================================

set(VOXEL_ENGINE_SOURCES
    # Ядро: такт, планировщик задач, журнал падений, замеры окна
    # отладки, буфер обмена
    src/core/clipboard.cpp
    src/core/crashlog.cpp
    src/core/debug_metrics.cpp
    src/core/det_math.cpp
    src/core/file_io.cpp
    src/core/fixed_step.cpp
    src/core/frame_pacer.cpp
    src/core/job_system.cpp
    src/core/log_ring.cpp
    src/core/shared_dir.cpp

    # Платформа: общее и запуск без окна
    src/platform/dir_assets.cpp
    src/platform/input.cpp
    src/platform/services.cpp
    src/platform/system_info.cpp
    src/platform/headless/headless_runner.cpp

    # Файлы данных (TOML, одна единица трансляции с toml++) и перевод
    src/data/toml.cpp
    src/i18n/dictionary.cpp

    # Настройки графики, касания
    src/config/graphics.cpp
    src/input/touch.cpp

    # Vulkan
    src/vk/vk_buffer.cpp
    src/vk/vk_context.cpp
    src/vk/vk_descriptors.cpp
    src/vk/vk_pipeline.cpp
    src/vk/vk_renderpass.cpp
    src/vk/vk_scene_target.cpp
    src/vk/vk_shader.cpp
    src/vk/vk_staging_pool.cpp
    src/vk/vk_texture.cpp

    # Мир: чанки, блоки, шум, навигация, частицы и осадки
    src/world/ai/pathfinding.cpp
    src/world/block.cpp
    src/world/block_light.cpp
    src/world/chunk.cpp
    src/world/flora_kinds.cpp
    src/world/noise.cpp
    src/world/particles.cpp
    src/world/precipitation.cpp
    src/world/voxel_layers.cpp
    src/world/voxel_world.cpp
    src/world/world_spec.cpp

    # Рендер: кадр, чанки, растения, тени, свет, модели и скелеты в
    # кадре, изометрия
    src/render/block_outline.cpp
    src/render/chunk_renderer.cpp
    src/render/composite.cpp
    src/render/creature_models.cpp
    src/render/cube_mesh.cpp
    src/render/flora_batch.cpp
    src/render/flora_catalog.cpp
    src/render/flora_renderer.cpp
    src/render/frame_budget.cpp
    src/render/iso_png.cpp
    src/render/iso_projection.cpp
    src/render/iso_save.cpp
    src/render/iso_snapshot.cpp
    src/render/ladder_look.cpp
    src/render/ladder_sweep.cpp
    src/render/lights.cpp
    src/render/mesh_builder.cpp
    src/render/mesh_table.cpp
    src/render/outline_mesh.cpp
    src/render/pass_sweep.cpp
    src/render/precip_instances.cpp
    src/render/render_system.cpp
    src/render/shadow_cascades.cpp
    src/render/shadow_map.cpp
    src/render/skybox.cpp
    src/render/voxel_model.cpp
    src/render/voxel_model_renderer.cpp
    src/render/voxel_pipeline.cpp

    # Физика
    src/physics/character_controller.cpp
    src/physics/collision.cpp
    src/physics/creature_motion.cpp
    src/physics/raycast.cpp

    # Скелеты тел
    src/entity/beast_rig.cpp
    src/entity/humanoid_rig.cpp
    src/entity/part_models.cpp

    # Интерфейс: контекст, рисование, атласы, прокрутка, ввод текста
    src/ui/preview_atlas.cpp
    src/ui/scroll.cpp
    src/ui/text_entry.cpp
    src/ui/ui_atlas.cpp
    src/ui/ui_context.cpp
    src/ui/ui_renderer.cpp

    # Звук: микшер и звуки
    src/audio/audio_engine.cpp
    src/audio/sound.cpp

    # Сохранения: файл, каталог мира, слоты, изменения мира, экспорт, сжатие
    src/save/save_export.cpp
    src/save/save_file.cpp
    src/save/save_slot.cpp
    src/save/world_catalog.cpp
    src/save/world_delta.cpp
    src/save/zlib_util.cpp
)

# Платформа Android — только в APK.
set(VOXEL_ENGINE_ANDROID_SOURCES
    src/platform/android/aaudio_output.cpp
    src/platform/android/android_assets.cpp
    src/platform/android/android_clipboard.cpp
    src/platform/android/android_file_picker.cpp
    src/platform/android/android_input.cpp
    src/platform/android/android_runner.cpp
    src/platform/android/android_services.cpp
    src/platform/android/android_window.cpp
)

# Платформа компьютера (SDL3) — только в tools/desktop.
set(VOXEL_ENGINE_SDL_SOURCES
    src/platform/sdl/sdl_platform.cpp
)
