# Technology Audit

> **2 октября 2026.** От разработки и сборки в Termux проект отказался:
> `build.sh`, `tools/termux-setup.sh`, `tools/termux-doctor.sh` и
> `tools/ndk-common.sh` удалены (код — в ветке `termux-support-code`),
> APK собирает только gradle. Разделы про Termux и `build.sh` (в том
> числе 28) описывают состояние на момент аудита.

## 1. Цель документа

Этот документ фиксирует фактический технологический стек VoxelRPG на текущей ветке \`main\` и оценивает каждое существенное технологическое решение с точки зрения:

- соответствия целям VoxelRPG;
- производительности на Android;
- стабильности и переносимости;
- сложности сопровождения;
- объёма собственного кода;
- наличия зрелых ближайших аналогов;
- стоимости возможной замены.

Аудит разделяет:

1. **runtime stack** — то, что работает внутри игры;
2. **Android/platform layer** — связь с ОС;
3. **build/toolchain** — сборка APK и native-кода;
4. **third-party libraries** — внешние библиотеки;
5. **developer tooling** — проверки, диагностика и CI;
6. **архитектурные решения** — собственные подсистемы, которым нет смысла искать библиотечную замену только ради самой замены.

Сведения о версиях и структуре ниже относятся к состоянию репозитория на момент аудита. Целевой runtime: **Android 7.0+ (API 24), ARM64, Vulkan 1.1**.

---

# 2. Сводка

## 2.1. Итоговая архитектура

VoxelRPG фактически представляет собой **собственный C++20 game engine**, а Android выступает платформенным слоем.

Упрощённая схема:

\`\`\`
Android / OS
    │
    ├── NativeActivity + android_native_app_glue
    ├── ANativeWindow / input / file picker bridge
    ├── Vulkan 1.1
    └── AAudio (динамически, API 26+)
            │
            ▼
      VoxelRPG Engine
            │
    ┌───────┼──────────────────────┐
    │       │                      │
    ▼       ▼                      ▼
  World    Gameplay              Rendering
  ECS      combat/progression    Vulkan renderer
  chunks   NPC/AI/items          voxel models/shadows
  terrain  quests/factions       UI/composite
    │       │                      │
    └───────┴──────────┬───────────┘
                       ▼
                  Save / Audio / UI
\`\`\`

Это не движок поверх Unity/Godot/Unreal и не framework-heavy приложение. Большая часть game-specific поведения, рендера и UI написана непосредственно в проекте.

## 2.2. Общая оценка

| Компонент | Текущее решение | Оценка |
|---|---|---|
| Язык | C++20 | **Оправдано** |
| Renderer | Vulkan 1.1 | **Оправдано** |
| Android native | NDK | **Оправдано** |
| Activity | NativeActivity | **Работает, но есть стратегический долг** |
| ECS | EnTT + тонкая собственная обёртка | **Оправдано** |
| Math | GLM | **Оправдано** |
| Audio | собственный слой + AAudio через \`dlopen/dlsym\` | **Оправдано для текущей цели, но Oboe — сильный аналог** |
| Save compression | zlib | **Оправдано** |
| UI | собственный renderer | **Оправдано** |
| World/voxel renderer | собственный | **Оправдано и фактически необходимо** |
| Build | Gradle + CMake + Ninja | **Оправдано** |
| Android packaging | Gradle + fallback ручной \`aapt2/d8/apksigner/zipalign\` | **Полезно, но избыточно как постоянная двойная система** |
| Shaders | GLSL → SPIR-V через glslc | **Оправдано** |
| Host validation | собственные hostcheck/vkcheck/isocheck/bench/soak | **Очень оправдано** |
| CI | GitHub Actions | **Оправдано** |
| Python | только инженерные/validation scripts | **Оправдано** |
| Bash/Termux | основной developer workflow | **Оправдано для текущего автора и платформы** |

Главный вывод:

> **Существующий стек в целом очень хорошо соответствует VoxelRPG. Сейчас нет компонента, который требовал бы срочной замены ради производительности или архитектурной чистоты. Основные потенциальные улучшения находятся не в смене библиотек, а в фиксации версий, унификации build-пути и будущем обновлении Android lifecycle layer.**

---

# 3. Runtime language: C++20

## Что используется

Основной код игры находится в:

\`app/src/main/cpp/\`

Используется:

- C++20;
- Clang из Android NDK;
- \`-fno-exceptions\`;
- \`-fno-rtti\`;
- \`-O2\`;
- \`-ffast-math\`;
- LTO в release, если позволяет память;
- ARM64;
- NEON.

Также C++20 установлен как обязательный стандарт в CMake.

## Почему это оправдано

Для VoxelRPG C++ подходит по трём причинам.

### 1. Renderer

Проект непосредственно работает с Vulkan:

- command buffers;
- descriptor sets;
- pipelines;
- render passes;
- buffers;
- images;
- synchronization;
- GPU timestamps.

Здесь C++ является естественным уровнем абстракции.

### 2. World generation

Terrain, hydrology, chunk meshing, pathfinding, voxel access и процедурные структуры создают значительную CPU-нагрузку.

C++ позволяет держать:

- плотные структуры данных;
- control over allocations;
- explicit threading;
- predictable lifetime;
- low-level SIMD/compiler optimizations.

### 3. Android native

Game loop, input, Vulkan и audio уже живут на native-уровне, поэтому перенос основной логики в Java/Kotlin не дал бы преимуществ.

## Почему не Rust

Rust — ближайшая современная альтернатива для engine-level C++.

Потенциальные преимущества Rust:

- memory safety;
- ownership model;
- отсутствие целого класса use-after-free/data-race bugs;
- хорошая пригодность для low-level code.

Недостатки именно для VoxelRPG:

- дополнительная стоимость миграции;
- Android/Vulkan ecosystem менее естественна для уже существующего C++ renderer;
- существенный rewrite практически всего engine layer;
- никакой гарантии увеличения FPS;
- риск сломать накопленную экосистему tooling и hostcheck.

**Вывод:** менять C++ на Rust сейчас не имеет инженерного смысла.

## Почему не C

C даёт минимальную абстракцию, но увеличил бы количество boilerplate и ручного управления структурами без реальной необходимости.

**Вывод:** C++20 остаётся наиболее естественным выбором.

---

# 4. Runtime graphics API: Vulkan 1.1

## Текущее решение

Репозиторий:

- требует Vulkan 1.1;
- создаёт instance с \`VK_API_VERSION_1_1\`;
- выбирает физическое устройство с API >= 1.1;
- использует классический Vulkan render-pass architecture;
- работает с двумя кадрами in-flight;
- имеет swapchain synchronization;
- GPU timestamp queries;
- отдельные paths для scene target, shadows и composite.

Манифест явно требует:

\`android.hardware.vulkan.version = 0x00401000\`.

## Ближайший аналог: OpenGL ES 3.2

### Vulkan

Плюсы:

- значительно больший контроль;
- явная synchronization;
- predictable resource management;
- хороший fit для собственного engine;
- проще строить современный low-level renderer;
- Android официально рассматривает Vulkan как основной low-level graphics API для собственных game engines.

Минусы:

- намного больше собственного кода;
- больше возможностей ошибиться;
- высокий debugging cost.

### OpenGL ES 3.2

Плюсы:

- существенно проще API;
- более высокий уровень абстракции;
- меньше boilerplate;
- легче переносить простые рендереры.

Минусы:

- меньше контроля;
- менее подходящая модель для сложного современного renderer;
- сложнее оптимизировать некоторые synchronization/resource paths;
- придётся либо переписывать renderer, либо заводить второй graphics backend.

**Вывод:** Vulkan 1.1 для VoxelRPG оправдан полностью.

## Почему не Vulkan 1.3

Сам переход версии не является источником гарантированного прироста FPS.

Vulkan 1.3 даёт полезные возможности:

- Dynamic Rendering;
- Synchronization2;
- Extended Dynamic State;
- другие modern features.

Но при текущем renderer это повлекло бы существенное изменение нескольких слоёв:

- render pass abstraction;
- pipeline descriptions;
- barriers;
- scene target;
- shadow maps;
- submission;
- host validation.

При этом Android compatibility сильно сузилась бы.

Для проекта, где Android является ключевой платформой, **Vulkan 1.1 следует сохранять как baseline**.

Приоритет: **не менять**.

---

# 5. Vulkan renderer: собственная реализация

## Что используется

Renderer не построен на:

- Unity;
- Unreal;
- Godot;
- bgfx;
- Ogre;
- Filament;
- SDL renderer.

Собственная Vulkan abstraction разделена на модули:

- \`vk_context\`;
- \`vk_renderpass\`;
- \`vk_pipeline\`;
- \`vk_shader\`;
- \`vk_descriptors\`;
- \`vk_buffer\`;
- \`vk_texture\`;
- \`vk_staging_pool\`;
- \`vk_scene_target\`.

Game render layer отдельно содержит:

- chunk renderer;
- flora renderer;
- voxel model renderer;
- mob renderer;
- NPC renderer;
- projectile renderer;
- shadows;
- sky;
- composite;
- block outline;
- iso snapshot.

## Ближайший аналог: bgfx

bgfx даёт:

- единый rendering API;
- несколько backend'ов;
- меньше platform-specific Vulkan code;
- готовую базовую abstraction.

Для VoxelRPG это имело бы преимущества, если бы целью было:

> один renderer на Vulkan / OpenGL / Metal / Direct3D.

Но текущая цель другая:

> максимально контролируемый Android-first voxel renderer.

bgfx потребовал бы адаптировать архитектуру VoxelRPG под собственную модель abstraction, а сложные game-specific features всё равно остались бы в проекте.

## Ближайший аналог: Godot renderer

Godot даёт:

- большую готовую экосистему;
- UI;
- scene graph;
- animation;
- asset pipeline;
- serialization;
- editor.

Цена — огромное количество abstractions, не нужных именно VoxelRPG.

**Вывод:** собственный renderer оправдан. Это одна из тех частей проекта, где сторонний engine скорее увеличил бы общую сложность, чем уменьшил её.

---

# 6. ECS: EnTT

## Текущее решение

EnTT подключается как header-only library.

Текущая версия, которую явно фиксирует \`build.sh\`:

**EnTT v3.13.2**.

Проект использует:

- \`entt::registry\`;
- \`entt::storage<T>\`;
- \`entt::view<...>\`;
- entity + generation;
- sparse-set based storage.

Поверх EnTT находится собственный:

\`ecs::Registry\`

Он адаптирует API под потребности игры.

## Почему это оправдано

EnTT:

- лёгкий;
- header-only;
- не требует runtime;
- не требует RTTI;
- хорошо подходит C++;
- предоставляет ECS без необходимости писать storage system самостоятельно.

При этом собственная обёртка даёт project-specific semantics:

- Entity с index + generation;
- ComponentPool;
- удобные \`get/has/add/remove\`;
- безопасные snapshots;
- совместимость с существующими subsystem APIs.

## Ближайший аналог: flecs

Flecs предлагает:

- ECS;
- queries;
- systems;
- relationships;
- более богатую ECS-модель;
- большую часть высокоуровневой инфраструктуры.

Для VoxelRPG это могло бы сократить часть собственного orchestration code, но добавило бы более тяжёлую концептуальную модель.

## Ближайший аналог: полностью собственный ECS

Плюс:

- абсолютный контроль;
- минимум внешней зависимости.

Минус:

- огромная стоимость реализации;
- lifecycle/iteration/storage bugs;
- unnecessary maintenance.

**Вывод:** EnTT — правильный компромисс.

### Но есть важное замечание

Собственная \`ecs::Registry\` местами повторяет часть интерфейса EnTT.

Это не проблема сейчас, потому что обёртка стабилизирует API игрового кода.

Не стоит, однако, постепенно превращать её в новый ECS поверх EnTT. Правильный принцип:

> **EnTT отвечает за storage/query mechanics, собственный слой — только за game-specific API.**

---

# 7. Math: GLM

## Текущее решение

Используется GLM как header-only math library.

Она применяется в большом числе world/render/physics/combat/UI компонентов:

- vec2/vec3/vec4;
- matrices;
- transforms;
- projection;
- quaternions;
- scalar/vector math.

Также задан:

\`GLM_FORCE_DEPTH_ZERO_TO_ONE\`

что соответствует Vulkan depth range.

## Ближайшие аналоги

### Eigen

Сильнее как универсальная numerical/matrix library:

- linear algebra;
- decompositions;
- scientific computing.

Для game graphics это избыточно.

### DirectXMath

Очень эффективна, но ориентирована прежде всего на Microsoft/DirectX ecosystem.

### Собственная math library

Не оправдана.

## Вывод

GLM является одним из наиболее подходящих компонентов стека.

### Единственный заметный техдолг

В отличие от EnTT, \`build.sh\` клонирует GLM через:

\`git clone --depth=1 ... https://github.com/g-truc/glm.git\`

без фиксации commit/tag.

Это означает:

> две сборки проекта в разные даты теоретически могут получить разные версии GLM.

Для воспроизводимости release-сборок это хуже, чем нужно.

**Рекомендация:** зафиксировать GLM на конкретном release/tag или commit SHA.

Приоритет: **средний**.

---

# 8. Audio: AAudio + собственный engine layer

## Текущее решение

Audio engine написан самостоятельно.

Используется:

- PCM float32;
- stereo;
- 48 kHz;
- low-latency output;
- lock-free voice pool;
- собственный mixer;
- fractional cursor / interpolation;
- music layers;
- crossfade.

AAudio берётся через:

\`dlopen("libaaudio.so", ...)\`

и \`dlsym\`.

Это сделано потому, что:

- AAudio появился только начиная с API 26;
- минимальный target проекта — API 24;
- прямое linking создало бы runtime dependency на старых Android.

На Android 7.x игра может работать без звука.

## Ближайший аналог: Oboe

Oboe — C++ audio library от Google для игр. Она:

- выбирает подходящий native audio backend;
- использует AAudio на новых Android;
- может использовать OpenSL ES на старых;
- скрывает часть device-specific audio quirks.

Google прямо рекомендует Oboe для high-performance audio в Android games.

### Чем Oboe лучше текущего решения

- меньше platform-specific audio code;
- больше compatibility logic;
- меньше ручного handling разных Android implementations.

### Чем текущий custom layer лучше

- нулевая дополнительная runtime library;
- полный контроль над mixer;
- текущая архитектура уже соответствует конкретной модели игры;
- нет необходимости поддерживать лишнюю abstraction, если API 24+ беззвучный режим приемлем.

## Вывод

**Срочно переходить на Oboe не нужно.**

Но если в будущем появятся:

- Android 7.x audio requirement;
- проблемы с отдельными vendor devices;
- сложнее audio routing;
- recording/input audio;
- multiple stream classes;

тогда Oboe будет первым кандидатом.

---

# 9. Android entry point: NativeActivity

## Текущее решение

Java-кода практически нет.

Есть:

\`MainActivity extends android.app.NativeActivity\`

Она используется прежде всего для:

- системного file picker;
- передачи результата обратно native-коду.

Основной игровой цикл находится в C++ через \`android_native_app_glue\`.

## Плюсы

- очень тонкий Java layer;
- почти весь engine остаётся native;
- минимум JNI surface;
- простая модель владения.

## Ближайший современный аналог: GameActivity

Google сейчас рекомендует **GameActivity** как основной entry point для native games. Он предназначен именно для game loop, lifecycle и input integration.

GameActivity также лучше соответствует современному Android Game Development Kit.

## Но переход не срочный

NativeActivity уже работает и покрывает текущую задачу.

Переход имеет смысл при появлении реальной потребности в:

- современных GameActivity APIs;
- более удобной обработке input;
- расширенном integration с Android lifecycle;
- Google game services;
- современных window/input features.

**Вывод:** это не аварийный долг, но это наиболее явный потенциальный platform migration в Android layer.

Приоритет: **низкий/средний**, пока текущая реализация стабильна.

---

# 10. Android NDK

## Текущее решение

В проекте закреплён:

**NDK 26.1.10909125**

Это используется для:

- C/C++;
- Android headers;
- \`android_native_app_glue\`;
- Clang;
- libc++;
- native libraries.

Build scripts дополнительно проверяют пригодность NDK для ARM64 Termux host.

## Почему это оправдано

Без NDK невозможно получить нужный уровень native integration без перехода к стороннему engine.

NDK — стандартный путь для native Android games.

## Ближайший аналог

Единой альтернативы NDK для такого проекта нет.

Можно использовать:

- Unity;
- Unreal;
- Godot;
- GameMaker;

но тогда изменится вся архитектура продукта.

**Вывод:** NDK — фундаментальный и оправданный компонент.

---

# 11. CMake

## Текущее решение

Native project собирается через:

- CMake;
- Android toolchain;
- Ninja.

В Gradle:

\`externalNativeBuild { cmake { ... } }\`

Версия, заданная в Android build configuration:

**CMake 3.22.1**.

## Почему CMake оправдан

Проект состоит из большого количества C++ translation units.

CMake предоставляет:

- source graph;
- Android toolchain integration;
- build configuration;
- IDE compatibility;
- Gradle integration.

Google рекомендует CMake как основной build tool для новых Android native projects.

## Ближайший аналог: ndk-build

\`ndk-build\` проще в некоторых Android-only сценариях.

Но он:

- сильнее привязан именно к Android;
- хуже подходит для host tooling;
- менее естественен для общего CMake-based проекта.

VoxelRPG уже имеет hostcheck, vkcheck, isocheck и другие native utilities.

**Вывод:** CMake — правильный выбор.

---

# 12. Ninja

Ninja используется как backend CMake.

Причина проста:

- быстрые incremental builds;
- хороший parallel build;
- простой dependency graph;
- подходит для Termux.

**Вывод:** менять его нет причин.

---

# 13. Gradle + Android Gradle Plugin

## Текущее состояние

- Gradle wrapper: **8.4**
- Android Gradle Plugin: **8.2.2**
- compileSdk: **34**
- targetSdk: **34**
- minSdk: **24**
- Java source/target: **17**

## Почему Gradle оправдан

Даже если основная игра — C++, Android application packaging остаётся Android application task.

Gradle отвечает за:

- manifest;
- Java class;
- resource processing;
- APK packaging;
- native integration;
- build variants;
- signing integration.

## Ближайший аналог

Полностью ручная цепочка:

\`aapt2 → d8 → zipalign → apksigner\`

уже существует как fallback в \`build.sh\`.

Но как основной production build path она хуже:

- больше ручного orchestration;
- больше edge cases;
- больше ответственности на собственных scripts;
- сложнее интеграция с Android ecosystem.

## Важное замечание

На текущую дату Google Play требует для **новых приложений и обновлений** target API 36 начиная с 31 августа 2026 года. Текущий \`targetSdk 34\` поэтому уже является будущим release blocker для публикации/обновления в Google Play. Это не связано с \`minSdk 24\`: повышение target API не означает отказ от старых Android API как minimum.

**Вывод:** Gradle/AGP оставлять; отдельно запланировать повышение compile/target SDK.

Приоритет: **высокий перед Google Play release**.

---

# 14. Java 17

В проекте Java нужен минимально:

- \`MainActivity\`;
- Android framework integration.

Java 17 задан в compileOptions.

Поскольку большая часть игры native, Android Java layer не должен быстро разрастаться.

**Вывод:** текущий Java 17 оправдан.

Переход на Kotlin сейчас не даст заметной архитектурной выгоды.

---

# 15. libc++ shared

Native library собирается с:

\`ANDROID_STL=c++_shared\`

и \`libc++_shared.so\` попадает в APK.

Это стандартный современный вариант для Android NDK C++.

Плюсы:

- совместное использование runtime;
- нормальная поддержка C++ standard library;
- меньший duplicate runtime footprint, чем static linkage при нескольких native libraries.

Для одной основной native library выгода не драматична, но решение стандартное и безопасное.

---

# 16. zlib

## Текущее применение

zlib используется для сжатия save data.

Сохранение содержит:

- header;
- world delta;
- player;
- NPC;
- state;
- CRC32;
- compressed body.

## Ближайшие аналоги

### zstd

Потенциально:

- выше скорость;
- часто лучше compression ratio;
- современный алгоритм.

Но добавляет ещё одну dependency и требует migration/test.

### miniz

Очень маленькая single-file альтернатива.

Но zlib уже:

- зрел;
- широко известен;
- прост;
- доступен на Android;
- удовлетворяет текущим требованиям save system.

**Вывод:** менять zlib без реального storage benchmark не следует.

---

# 17. Shader toolchain: GLSL → SPIR-V

## Текущее решение

Shader source хранится в:

\`app/src/main/cpp/shaders\`

В production path:

\`GLSL → glslc → SPIR-V\`

APK получает свежесобранные \`.spv\`.

На host validation допускается:

- \`glslc\`;
- \`glslangValidator\`.

## Почему это оправдано

GLSL естественно соответствует Vulkan shader ecosystem.

Главное достоинство текущего решения — **одна source of truth**:

source shader → build → SPIR-V → APK.

Это предотвращает ситуацию, когда нативный код обновлён, а старый \`.spv\` случайно уехал в APK.

## Ближайший аналог: HLSL

HLSL особенно удобен в DirectX ecosystem, но для Vulkan он потребует дополнительного toolchain layer.

Для текущего Android/Vulkan target GLSL остаётся простейшим вариантом.

---

# 18. Vulkan-Headers

## Текущее решение

Для host tooling используются **Vulkan-Headers v1.3.280**.

Это важно отличать от runtime target:

> headers 1.3.280 не означают, что игра требует Vulkan 1.3.

Они просто предоставляют declarations для компиляции.

## Почему это нормально

Использование newer headers при lower runtime target абсолютно нормально при условии, что runtime код использует только поддерживаемый API/features.

Также это удобно для host tooling.

## Рекомендация

Оставлять pinned version.

Если появится need for modern Vulkan validation/features, обновление headers делать отдельным контролируемым изменением.

---

# 19. UI: собственный renderer

## Текущее решение

UI построен самостоятельно:

- renderer;
- atlas;
- text renderer;
- scrolling;
- sliders;
- drag/drop;
- text entry;
- adaptive layout;
- control icons.

## Ближайшие аналоги

### Dear ImGui

Очень хороший general-purpose immediate-mode UI.

Плюсы:

- быстрый development;
- готовые widgets;
- много platform backends.

Минусы для VoxelRPG:

- editor/debug-tool philosophy;
- внешний visual language;
- потребность в серьёзной skinning;
- less suitable for tightly art-directed game UI.

### Android Views / Jetpack Compose

Для native app UI это естественно.

Для игрового framebuffer-oriented UI — наоборот, это добавило бы совершенно другой rendering model.

**Вывод:** собственный UI renderer оправдан.

---

# 20. World generation and simulation

Этот слой полностью собственный.

Он содержит, среди прочего:

- terrain;
- noise;
- landforms;
- biome;
- hydrology;
- rivers;
- flora;
- precipitation;
- weather;
- structures;
- villages;
- caves;
- spawning;
- AI;
- pathfinding.

Здесь использовать сторонний framework общего назначения практически бессмысленно.

Ближайшие аналоги — не библиотеки, а готовые engine/game architectures:

- Minecraft-like chunk engines;
- Veloren;
- Vintage Story;
- собственные engines survival sandbox games.

Но их архитектуру невозможно просто подключить в существующий VoxelRPG без фактической замены world model.

**Вывод:** собственный world simulation должен сохраняться.

---

# 21. Physics

Текущий physics layer — собственный:

- collision;
- raycast;
- character controller;
- creature motion;
- shared movement resolution.

## Ближайшие аналоги

### Bullet

Сильный общий physics engine.

### Box2D

Отличный 2D physics, но не подходит для world model VoxelRPG.

### Jolt Physics

Очень современный 3D physics engine.

### PhysX

Высокоразвитый 3D physics stack.

## Почему custom physics здесь оправдана

Текущая игровая физика по сути решает специализированную задачу:

- voxel terrain;
- block collision;
- character locomotion;
- creatures;
- slopes;
- step-up;
- head clearance.

Полная rigid-body simulation пока не является ядром игры.

Подключение большого physics engine ради существующей locomotion model скорее увеличит сложность.

Если позже появятся:

- ragdoll;
- rigid bodies;
- destructible physics;
- vehicles;
- physical objects;

тогда Jolt/Bullet станет более интересным кандидатом.

---

# 22. Pathfinding

Pathfinding также собственный.

Это оправдано, потому что граф строится из voxel terrain и game-specific traversal rules.

Потребность в общей navigation mesh library появится только при сильном расширении AI movement model.

---

# 23. Threading / Job System

Job system написан самостоятельно.

Есть:

- worker threads;
- work stealing;
- sleep/wake;
- chunk generation;
- mesh generation;
- asynchronous work queues.

Это особенно важно для Android.

## Ближайшие аналоги

- Intel TBB;
- enkiTS;
- taskflow;
- std::execution-based systems;
- bespoke engine job systems.

## Почему custom оправдан

У VoxelRPG относительно простой набор job types:

- chunk generation;
- meshing;
- background tasks.

Более тяжёлый general-purpose scheduler дал бы больше функций, но не обязательно больше производительности.

Текущий sleep-until-work подход — хороший fit для мобильного CPU.

---

# 24. Serialization / save format

Save system полностью собственный.

Используется:

- binary format;
- versioning;
- CRC32;
- zlib;
- delta chunks;
- explicit player/NPC/world state.

## Ближайшие аналоги

- MessagePack;
- FlatBuffers;
- Protocol Buffers;
- cereal;
- custom binary.

Для постоянного game save custom format оправдан, потому что:

- layout известен;
- persistence model контролируется;
- version migrations нужны проект-specific;
- не нужен network schema;
- не нужен generic object graph serializer.

**Вывод:** менять ради serialization library не нужно.

---

# 25. Audio data / assets

В проекте отсутствует dependency на:

- FMOD;
- Wwise;
- SDL_mixer;
- OpenAL.

Вместо этого имеется собственный audio engine и registry.

Для текущего небольшого числа звуков это разумно.

FMOD/Wwise стали бы оправданы при:

- очень большом sound library;
- сложном DSP;
- extensive authoring workflow;
- audio designer pipeline;
- advanced profiling;
- interactive music system much larger than current.

---

# 26. Image / model / asset pipeline

В runtime нет heavy external asset framework.

Многие визуальные объекты создаются как voxel data / procedural geometry:

- items;
- creatures;
- flora;
- stations;
- world structures;
- UI icons.

Это отлично соответствует выбранному art direction.

Следствие:

> **отсутствие универсального 3D asset framework является намеренным преимуществом, а не пробелом.**

---

# 27. File picker and Java bridge

Единственная существенная Java-side capability — системный document picker.

Это хорошее применение Android framework API, потому что:

- Android framework уже решает permission/document-provider complexity;
- native side получает уже подготовленный local file;
- не требуется собственная file browser implementation.

**Вывод:** оставить.

---

# 28. Developer stack: Termux

## Текущее решение

Разработка и сборка ориентированы на Termux:

- bash;
- clang;
- cmake;
- ninja;
- git;
- Java;
- SDK tools;
- NDK.

Особенность проекта — NDK/toolchain адаптированы к **linux-aarch64 host** на телефоне, а не только к стандартному Linux x86_64 developer workstation.

## Почему это оправдано

Для автора проекта это:

- основной рабочий environment;
- позволяет полностью собирать APK на Android device;
- уменьшает зависимость от отдельного ПК;
- делает mobile-first workflow реальным, а не декларативным.

## Ближайший аналог

Обычный workflow:

\`PC Linux/Windows/macOS + Android Studio\`

будет удобнее большинству разработчиков, но не решает задачу mobile-native self-hosted development.

**Вывод:** Termux — justified project-specific choice, а не универсальная рекомендация для всех.

---

# 29. Manual APK packaging tools

Используются:

- \`aapt2\`;
- \`d8\`;
- \`zipalign\`;
- \`apksigner\`.

Они нужны как fallback для \`build.sh\`.

Это технически оправдано из-за специфики Termux/AArch64.

Но есть архитектурный момент:

> проект одновременно поддерживает полноценный Gradle build и собственный manual packaging path.

Это увеличивает build complexity.

## Рекомендация

Оставить оба пути только пока manual build реально нужен.

Для production release в будущем желательно определить:

**один canonical release build path.**

Рекомендуемый кандидат:

**Gradle + CMake + pinned SDK/NDK tools.**

\`build.sh\` можно сохранить как:

- local Termux convenience wrapper;
- recovery path;
- offline/limited environment fallback.

---

# 30. Python

Python используется для инженерных tools:

- API-level checking;
- static analysis;
- unused symbol checks;
- validation;
- assorted development scripts.

Это оправдано.

Python не используется как runtime dependency игры.

**Вывод:** хорошее разделение.

---

# 31. Bash

Bash используется для:

- build;
- environment setup;
- hostcheck;
- benchmark;
- soak;
- symbolization;
- Termux setup;
- shader tooling.

Для infrastructure tooling это нормально.

Основная проблема Bash не в производительности, а в maintainability.

Поскольку scripts уже обладают большим количеством defensive checks, заменять их все на Python/C++ только ради языка не нужно.

---

# 32. CI: GitHub Actions

CI выполняет:

- hostcheck;
- shader compilation;
- Android/Gradle build;
- APK inspection;
- artifact publication;
- release update.

Также в проекте есть несколько специализированных checks:

- \`hostcheck\`;
- \`vkcheck\`;
- \`isocheck\`;
- \`gpubench\`;
- \`bench\`;
- \`soak\`;
- \`find_unused.py --strict\`.

Это один из самых сильных элементов текущего engineering stack.

Особенно ценна проверка графики настоящим Vulkan на host через lavapipe и отдельные deterministic checks.

---

# 33. lavapipe

Для host-side Vulkan testing используется software Vulkan implementation.

Её роль:

- настоящий Vulkan API;
- реальный command recording;
- реальные pipelines;
- shader loading;
- render validation;
- deterministic screenshots.

Важно:

> lavapipe не является performance proxy для телефона.

Но для проверки корректности command path она очень полезна.

**Вывод:** оставлять.

---

# 34. ADB

ADB используется для:

- установки APK;
- проверки;
- чтения logcat;
- device testing.

Это стандартный Android engineering tool.

---

# 35. LLDB / debugger ecosystem

Проект в runtime не требует LLDB.

Но Android NDK/IDE ecosystem делает его естественным debug tool для native crash diagnosis.

При этом собственный \`crashlog\` + \`symbolize.sh\` особенно полезен для сценария:

> разработка и тестирование прямо с телефона без полноценного desktop IDE.

Это не конкурирующие подходы, а complementary tools.

---

# 36. Doxygen

В репозитории присутствует Doxygen configuration.

Роль:

- генерация API documentation;
- визуализация структуры кода.

Это не runtime dependency.

Для проекта размера VoxelRPG Doxygen оправдан, но документация должна оставаться:

- generated;
- supplementary;
- не заменять архитектурные документы.

---

# 37. Third-party dependency profile

На runtime у проекта очень мало внешних библиотек.

Фактически ключевые:

| Dependency | Роль | License | Значимость |
|---|---|---|---|
| EnTT | ECS storage/query | MIT | Высокая |
| GLM | graphics/game math | MIT / Happy Bunny | Высокая |
| zlib | save compression | zlib | Средняя |
| Vulkan-Headers | Vulkan declarations | Apache 2.0 | Высокая |
| Android NDK | platform/toolchain | Apache 2.0 | Фундаментальная |

Это хороший dependency profile.

Особенно важно отсутствие:

- giant engine runtime;
- massive managed framework;
- mandatory proprietary middleware;
- heavy asset runtime.

---

# 38. Dependency philosophy

Текущий проект следует хорошему принципу:

> **внешняя библиотека должна решать хорошо определённую общую задачу; game-specific systems остаются собственными.**

Хорошие примеры:

- EnTT → ECS;
- GLM → math;
- zlib → compression.

При этом:

- world generation;
- rendering;
- UI;
- physics;
- gameplay;
- save schema;
- audio mixer;

остаются собственными.

Это существенно снижает риск того, что позднее одна библиотека начнёт диктовать архитектуру всей игры.

---

# 39. Что сейчас менять НЕ следует

По результатам аудита нет необходимости:

- переходить с C++ на Rust;
- менять Vulkan 1.1 на 1.3;
- менять EnTT;
- менять GLM;
- менять zlib;
- подключать Unity/Unreal/Godot;
- заменять собственный UI на Dear ImGui;
- заменять physics на Bullet/Jolt только ради унификации;
- заменять custom world system на сторонний world engine;
- добавлять FMOD/Wwise без конкретной audio requirement.

Такие изменения принесут больше migration cost, чем полезного эффекта.

---

# 40. Что имеет смысл сделать позже

## Высокий приоритет

### 1. Обновить target/compile SDK

Текущий:

\`compileSdk 34\`
\`targetSdk 34\`

Для будущей публикации в Google Play это уже недостаточно: начиная с 31 августа 2026 года новые приложения и обновления должны target Android 16 / API 36.

При этом:

**minSdk 24 можно сохранить.**

То есть:

\`minSdk 24\`
\`targetSdk 36\`

не означает отказ от Android 7 compatibility как такой.

### 2. Проверить зависимости при обновлении NDK

Android API policy и NDK API audit уже есть.

Это хороший фундамент для controlled upgrade.

---

## Средний приоритет

### 3. Зафиксировать GLM

Сейчас версия приходит из default branch.

Нужно использовать:

- release tag;
- либо commit SHA.

### 4. Зафиксировать version matrix

Желательно иметь в одном месте:

\`\`\`
Android min: 24
compileSdk: 36
targetSdk: 36
NDK: 26.1.10909125
CMake: 3.22.1
Gradle: 8.4
AGP: 8.2.2
EnTT: 3.13.2
GLM: <pinned>
Vulkan-Headers: 1.3.280
Vulkan runtime baseline: 1.1
Java: 17
ABI: arm64-v8a
\`\`\`

Такой matrix сильно упростит release reproducibility.

### 5. Определить canonical APK build path

Предпочтительно:

\`Gradle → CMake → Ninja → APK\`

а ручной \`build.sh\` сохранить как Termux/fallback wrapper.

---

## Низкий / стратегический приоритет

### 6. Рассмотреть GameActivity вместо NativeActivity

Делать только при появлении конкретной причины.

### 7. Рассмотреть Oboe

Только если появится необходимость:

- полноценного API 24+ audio;
- устранения vendor-specific audio bugs;
- дополнительных audio backends.

---

# 41. Архитектурный риск: технологический стек слишком маленький или слишком большой?

Сейчас — **скорее правильного размера**.

Это важный результат аудита.

Проект не имеет классической проблемы:

> «мы написали всё самостоятельно и изобрели 200 библиотек».

Но и не имеет противоположной проблемы:

> «игра зависит от огромного stack из 30 middleware packages».

Стек можно представить так:

\`\`\`
                Android
                   │
              NDK / Clang
                   │
        ┌──────────┼──────────┐
        ▼          ▼          ▼
      Vulkan      AAudio     libc++
        │
    ┌───┴─────────────┐
    ▼                 ▼
  Renderer           World
    │                 │
    └───────┬─────────┘
            ▼
           C++20
            │
    ┌───────┼───────────┐
    ▼       ▼           ▼
   EnTT    GLM         zlib
\`\`\`

Для такого типа игры это здоровая структура.

---

# 42. Оценка альтернативной архитектуры

Теоретически VoxelRPG могла бы быть построена как:

\`\`\`
Unity
 ├── C#
 ├── Built-in UI
 ├── PhysX
 ├── Audio
 └── mobile renderer
\`\`\`

или:

\`\`\`
Godot
 ├── GDScript/C++
 ├── Scene tree
 ├── Renderer
 ├── UI
 └── Physics
\`\`\`

или:

\`\`\`
Unreal
 ├── C++
 ├── Gameplay framework
 ├── Renderer
 ├── Physics
 ├── Audio
 └── Android backend
\`\`\`

Это снизило бы первоначальную стоимость engine development.

Но VoxelRPG сейчас уже требует:

- очень специфический voxel renderer;
- собственную world generation;
- свой simulation model;
- custom mobile UI;
- custom save model;
- specialized AI;
- custom asset representation;
- aggressive low-level profiling.

На этом этапе переход на готовый engine означает не «начать экономить код», а **начать переписывать уже написанный код под чужую архитектуру**.

Поэтому переход на полноценный general-purpose game engine сейчас был бы архитектурно неоправдан.

---

# 43. Final verdict

## Что оставить

**Оставить без изменений:**

- C++20;
- Android NDK;
- CMake;
- Ninja;
- Vulkan 1.1;
- EnTT;
- GLM;
- zlib;
- custom renderer;
- custom UI;
- custom world/physics/gameplay;
- GLSL → SPIR-V;
- GitHub Actions;
- hostcheck/vkcheck/isocheck/bench/soak;
- Termux development workflow.

## Что улучшить

**Улучшить без смены архитектуры:**

1. pin GLM;
2. оформить единый version matrix;
3. поднять target/compile SDK до актуального требования Google Play;
4. выбрать canonical release build path;
5. периодически обновлять NDK/CMake/AGP контролируемо, а не одновременно.

## Что рассматривать только при реальной потребности

- GameActivity;
- Oboe;
- Jolt/Bullet;
- zstd;
- modern Vulkan optional features.

## Что сейчас не оправдано

- Vulkan 1.3 как mandatory target;
- Unity/Unreal/Godot migration;
- Rust rewrite;
- replacement of EnTT;
- replacement of GLM;
- replacement of custom renderer;
- replacement of custom UI.

---

# 44. Strategic conclusion

Технологический стек VoxelRPG уже соответствует масштабу проекта значительно лучше, чем может показаться со стороны.

Это не «собственный engine потому что автор не знает готовых решений».

Это достаточно последовательная architecture:

- **C++20** даёт низкоуровневый control;
- **Vulkan 1.1** обеспечивает Android graphics baseline с широким охватом;
- **EnTT** снимает стоимость самостоятельного ECS storage;
- **GLM** снимает стоимость самостоятельной math library;
- **zlib** решает compression без тяжёлой зависимости;
- собственные world/render/UI/physics системы сохраняют контроль именно там, где продукт сильно отличается от generic games;
- Termux/NDK позволяют делать настоящий mobile-first development;
- hostcheck/vkcheck/isocheck и CI компенсируют часть рисков, которые обычно появляются при собственном engine development.

Главный технологический долг проекта сейчас находится не в выборе библиотек.

Он находится в **воспроизводимости и release hygiene**:

\`\`\`
pin dependencies
       ↓
pin toolchain matrix
       ↓
update target SDK
       ↓
canonical build path
       ↓
controlled platform upgrades
\`\`\`

После этого стек можно считать достаточно зрелой технологической основой для дальнейшего роста VoxelRPG.

---

# 45. References

Official Android Vulkan guidance:

- https://developer.android.com/games/develop/vulkan/native-engine-support
- https://developer.android.com/ndk/guides/stable_apis
- https://developer.android.com/studio/projects/configure-cmake
- https://developer.android.com/games/develop/custom/overview

GameActivity:

- https://developer.android.com/games/agdk/game-activity/get-started

Google Play target API policy:

- https://support.google.com/googleplay/android-developer/answer/11926878

EnTT:

- https://github.com/skypjack/entt

GLM:

- https://github.com/g-truc/glm

zlib:

- https://zlib.net

Vulkan:

- https://www.vulkan.org/
- https://docs.vulkan.org/

Oboe:

- https://github.com/google/oboe

CMake:

- https://cmake.org/

Gradle:

- https://gradle.org/

Android Gradle Plugin:

- https://developer.android.com/build
