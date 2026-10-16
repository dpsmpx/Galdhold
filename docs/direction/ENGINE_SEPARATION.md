> **Решение** (`docs/direction/DECISIONS.md`, Р1, Р2, Р5, Р6). Движок
> выделяется в том же репозитории; второй потребитель — полигон движка,
> синтетическая программа, собранная только из движка.
>
> Уточнение к списку «не нужно» ниже, где стоит «desktop + console +
> mobile»: движок не становится кросс-платформенным продуктом. У него
> есть платформенный интерфейс и несколько реализаций — Android, SDL3
> (сначала Linux), режим без окна для CI — а также интерфейсы рендера,
> звука, файлов и данных и ядро симуляции. «Движок поддерживает
> платформу» не значит «игра выходит на ней»: игра выходит на Android
> и Windows (`DECISIONS.md`, Р2), а выпуск на других платформах —
> отдельное отложенное решение.
>
> Ниже — исходный анализ; упоминания отменённого EarthVoxel заменены
> на «второй потребитель».

Да — но с важной оговоркой: сейчас у тебя уже есть не просто набор подсистем игры, а реально сформировавшееся специализированное ядро voxel engine. Но это ещё не полностью выделенный standalone engine как отдельный продукт.

И я бы не ждал завершения Galdhold.

Наоборот, я бы начал отделение сейчас, а Galdhold сделал бы первым потребителем движка.

Что у тебя уже фактически есть

По текущей архитектуре Galdhold ядро уже содержит очень существенную часть того, что ожидаешь от специализированного движка:

Voxel Engine
├── C++ runtime
├── ECS / EnTT
├── job system
├── voxel world
├── chunks
├── terrain generation
├── meshing
├── face culling
├── memory budget
├── streaming
├── physics
├── camera
├── Vulkan renderer
├── GPU resource management
├── audio
├── input
├── Android platform layer
├── configuration
├── save infrastructure
└── profiling / diagnostics

Особенно показательно, что у тебя уже есть действительно инженерные engine-level решения:

асинхронная генерация и меширование;

chunk ownership/lifetime;

memory budget;

greedy meshing;

culling;

Vulkan pipeline;

собственный render ordering;

profiling GPU/CPU;

Android ARM64 runtime;

job system;

debug instrumentation;

тесты генерации/меширования;

CI.


То есть это уже не «игра, внутри которой случайно много engine-кода».

Это движок, который пока организационно живёт внутри игры.


---

Но почему я всё-таки не назвал бы его сейчас полностью самостоятельным engine

Потому что очень многое в нём пока семантически принадлежит именно Galdhold.

Например, текущий world содержит не просто универсальную voxel-инфраструктуру, а:

caves
ores
rivers
structures
roads
villages
dungeons
treasures
sinkholes
flora
swamps

А ECS содержит:

Player
Mob
NPC
Combat
Quest
Faction
Trade
Progression

И многие render/data systems тоже завязаны на RPG.

То есть сейчас схема примерно такая:

Galdhold
        ┌───────────────┐
        │ Gameplay      │
        │ RPG data      │
        │ NPC           │
        │ Combat        │
        │ Items         │
        │ World Gen     │
        ├───────────────┤
        │ Voxel Engine  │
        │ Renderer      │
        │ Chunks        │
        │ Jobs          │
        │ Vulkan        │
        └───────────────┘

А тебе нужна:

Voxel Engine
        ┌─────────────────────┐
        │ Core                │
        │ ECS                 │
        │ Jobs                │
        │ Voxel World         │
        │ Chunks              │
        │ Meshing             │
        │ Renderer            │
        │ Physics             │
        │ Input               │
        │ Audio               │
        │ Platform            │
        └──────────┬──────────┘
                   │
          ┌────────┴────────┐
          │                 │
      Galdhold     второй потребитель

Вот второго состояния у тебя пока нет.


---

Как проверить, что движок настоящий

Нужен второй потребитель — это практически идеальный тест на то, существует ли у тебя настоящий engine.

Сейчас можно сделать эксперимент.

Не спрашивать:

> «Можем ли мы назвать это движком?»



А проверить:

> «Может ли тот же runtime запустить принципиально другую игру/приложение, не таща за собой Galdhold?»



Второй потребитель даст очень хороший ответ.

Если получится:

Voxel Engine
       │
       ├── Galdhold
       │
       └── второй потребитель

и второй потребитель не содержит:

Player RPG
Combat
Crafting
Quest
NPC
Mob
Inventory

но при этом использует:

Vulkan
ChunkManager
Voxel storage
Mesher
JobSystem
Camera
Streaming
Debug

— тогда у тебя уже будет реально доказанная engine layer, а не декларация.


---

Поэтому я бы сделал НЕ «завершить Galdhold → потом выделить engine»

Это, на мой взгляд, более плохой путь.

Проблема выглядит так:

сейчас
Galdhold
████████████████████████████

ещё год развития

Galdhold
████████████████████████████████████████████████
                  ↑
            всё связано со всем

После этого начнётся:

> «Эта система вроде игровая, но от неё зависит renderer, а renderer вызывает вот это, а save использует это, а ECS нужен тут...»



И extraction превратится в большой хирургический рефакторинг.


---

Лучше сделать выделение сейчас

То есть:

Galdhold current baseline
                  │
                  ▼
           Engine extraction
                  │
          ┌───────┴────────┐
          ▼                ▼
      VoxelEngine       Galdhold
          │
          └──────────────→ второй потребитель

А дальше:

Galdhold
    ↓
новая RPG-фича
    ↓
если она engine-general → VoxelEngine
если она RPG-specific → Galdhold

Это очень хорошая граница.


---

Более того, я бы вообще изменил отношение к Galdhold

Не:

> «Сначала сделаем игру, потом из неё извлечём движок».



А:

> «Galdhold сейчас является первым продуктом, построенным на собственном voxel engine.»



Разница огромная.

Тогда Galdhold перестаёт быть «материнским проектом, из которого когда-нибудь что-то вырежем».

Он становится:

VoxelEngine
    │
    └── Galdhold


---

Но есть ещё один нюанс: какой именно engine ты хочешь сделать?

Здесь я бы не стремился превратить его в Unity.

Не нужно пытаться сделать:

Universal Game Engine

с:

редактором сцен;

визуальным scripting;

универсальными asset importers;

десятками рендер-бэкендов;

desktop + console + mobile;

generic networking;

animation editor;

material editor;

particle editor;

Lua/C#/Python scripting.


Это был бы совершенно другой проект.

Твой естественный результат гораздо конкретнее:

> специализированный C++ voxel game engine/runtime для больших процедурных миров и мобильных Vulkan-устройств.



И вот в таком определении он уже находится довольно далеко по пути к полноценности.


---

Я бы разделил «полноценность» на четыре уровня

Уровень 1 — набор библиотек

Chunk class
Renderer
Noise generator

Это не твой случай.

Уровень 2 — игровой runtime

world
renderer
physics
input
entities
audio
save

Это у тебя уже есть.

Уровень 3 — самостоятельный специализированный engine

VoxelEngine
    ↓
Game A
Game B
Game C

Вот сюда я бы сейчас и переводил проект.

Уровень 4 — универсальный commercial/general-purpose engine

Unity / Unreal-like

Тебе это вообще не требуется.


---

Что я считаю недостающим именно до standalone engine

Не столько новые технологии, сколько разделение ответственности.

Я бы выделил примерно такие пакеты:

engine/
├── core/
├── ecs/
├── jobs/
├── world/
├── voxel/
├── render/
├── physics/
├── input/
├── audio/
├── platform/
├── resources/
├── debug/
└── io/

А Galdhold:

game/
├── player/
├── mobs/
├── npc/
├── combat/
├── items/
├── crafting/
├── quests/
├── progression/
├── factions/
└── rpg_world/

Тогда архитектура становится очень ясной.


---

Причём я бы сделал engine ещё более независимым от типа мира

Сейчас:

ChunkManager
      ↓
TerrainGenerator

Нужно постепенно прийти к:

ChunkManager
      ↓
IWorldProvider
      │
      ├── ProceduralWorldProvider
      └── другие поставщики мира

Тогда:

Galdhold
    ↓
ProceduralWorldProvider

а второй потребитель — своим поставщиком.

И вот это уже очень сильный архитектурный признак engine.


---

Я бы также не выносил только renderer

Это распространённая ошибка:

VoxelRenderer → отдельный проект

и всё остальное остаётся в игре.

У тебя движок гораздо шире:

Renderer
+
World
+
Chunking
+
Meshing
+
Jobs
+
Physics
+
Input
+
Audio
+
Platform

И именно эту систему стоит формализовать как engine.


---

Что оставить прямо сейчас в Galdhold

На момент extraction я бы не пытался получить идеальную чистоту.

Оставил бы Galdhold достаточно близким к текущему состоянию.

Затем постепенно:

Step 1
выделить Engine directory/project

Step 2
перенести реально engine-level code

Step 3
починить зависимости

Step 4
сделать Galdhold consumer

Step 5
сделать второго consumer

Step 6
engine API stabilisation

И вот после появления двух разных consumers можно уже серьёзно считать API engine сформировавшимся.


---

Самое важное следствие

Второго потребителя я бы создавал не просто как отдельную демку, а как тестовый продукт движка.

Тогда у тебя одновременно появляется очень полезная архитектурная проверка:

VoxelEngine
                     │
          ┌──────────┴──────────┐
          │                     │
       Galdhold        второй потребитель
          │                     │
   procedural world         свой мир
   RPG entities             без RPG
   combat
   inventory

Если обе программы используют один и тот же engine core, причём без копирования engine-кода, это будет очень сильным доказательством, что выделение действительно получилось.


---

Мой итог

Текущий Galdhold уже содержит достаточно зрелый engine core, чтобы начинать его выделение.

Но я бы пока не называл его готовым standalone engine в продуктовым смысле. Сейчас это зрелый специализированный voxel runtime, ещё не отделённый от конкретной игры.

И я бы не завершал сначала Galdhold. Это почти наверняка увеличило бы стоимость extraction.

Оптимальная траектория:

Текущий Galdhold
       ↓
выделение VoxelEngine
       ↓
Galdhold становится первым consumer
       ↓
появляется второй consumer
       ↓
исправление границ engine/game
       ↓
standalone VoxelEngine

Причём я бы даже рассматривал второго потребителя как часть процесса выделения движка, а не как отдельную случайную программу. Он заставит engine избавиться от всех предположений вида «мир всегда процедурный», «есть игрок», «есть RPG entities», «terrain всегда генерируется вот этим способом» — и именно это сейчас является главным препятствием между твоим текущим кодом и настоящим отдельным engine.
