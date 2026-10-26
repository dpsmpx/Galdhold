/**
 * @file chunk.h
 * @brief Мир: чанки, процедурная генерация, биомы, структуры, цикл суток.
 */
#pragma once
#include "../core/types.h"
#include "block.h"
#include "block_light.h"
#include "flora_kinds.h"
#include "voxel_layers.h"
#include <array>
#include <atomic>
#include <glm/glm.hpp>
#include <mutex>
#include <shared_mutex>
#include <memory>
#include <memory_resource>
#include <span>
#include <vector>

namespace world {

constexpr i32 CHUNK_SIZE = 32;
constexpr i32 CHUNK_SIZE_Y = 128;                // высота мира
constexpr i32 CHUNK_VOL = CHUNK_SIZE * CHUNK_SIZE_Y * CHUNK_SIZE;
constexpr i32 CHUNK_MASK = CHUNK_SIZE - 1;

/// Индексация внутри чанка: (y * CHUNK_SIZE + z) * CHUNK_SIZE + x
inline i32 chunkIndex(i32 x, i32 y, i32 z) {
    return (y * CHUNK_SIZE + z) * CHUNK_SIZE + x;
}

/// Готовый квад после greedy meshing. Упаковка минимальная.
struct QuadVertex {
    glm::vec3 pos;
    u16 block;
    u8  face;    // 0..5
    u8  normal;  // запакованная нормаль (индекс)
};
/// Слитый greedy-квад. Цвет выбирается на этапе построения вершин по
/// block и face, поэтому здесь его хранить не нужно.
struct Quad {
    QuadVertex v0;      ///< угол-начало
    glm::vec3  du;      ///< вектор вдоль оси u, длина = ширина в блоках
    glm::vec3  dv;      ///< вектор вдоль оси v, длина = высота в блоках
    /// Открытость неба в углах p0..p3, 0..7: 7 — над углом ничего
    /// нет, 0 — он глубоко под сводом. Без этого пещера освещена так
    /// же, как открытый склон, и мир читается как декорация без
    /// внутренностей.
    u8         sky[4];
    /// Затенение в углах p0..p3 (начало, +du, +du+dv, +dv), 0..3:
    /// 0 — угол зажат соседями, 3 — открыт. Без текстур это главное,
    /// что придаёт вокселям объём, поэтому оно запекается прямо в
    /// геометрию. Слияние граней учитывает его: квады с разным
    /// затенением не склеиваются, иначе тень «потечёт» по всей плоскости.
    u8         ao[4];

    // Packed render-only metadata for the top face of WATER:
    // bits 0..2 direction (8 compass directions),
    // bits 3..5 speed (0..7),
    // bits 6..7 local turbulence (0..3).
    u8         waterFlow = 0;
    /// Толща воды под углами p0..p3 верхней грани воды, блоков, до
    /// WATER_DEPTH_MAX: сколько клеток воды под углом в среднем по
    /// четырём колонкам вокруг него (берег — 0). По ней шейдер с живой
    /// водой прячет дно (решение автора 13 октября 2026). Слияние граней
    /// её учитывает: склеиваются только клетки с одинаковыми углами, а
    /// общие углы соседей делают такую толщу ровной по всему кваду.
    u8         waterDepth[4] = {};
    /// Свет светильников в углах p0..p3 (world::CornerLight: r, g, b по
    /// байту — корень из линейной яркости; ROADMAP 3.5.10). Ноль — у
    /// угла светильников нет. Слияние граней его учитывает, как и
    /// затенение: квады с разным светом не склеиваются.
    u32        light[4] = {};
};

/// Толща воды, глубже которой мешер не различает: дно пропадает к ней
/// и при отвесном взгляде (решение автора 13 октября 2026, ~10 блоков).
constexpr u8 WATER_DEPTH_MAX = 10;

/// Считать ли мешеру толщу воды (Quad::waterDepth). Она нужна только
/// живой воде, а её углы дробят море у берегов на мелкие квады —
/// без живой воды граней было бы больше даром. Включает и выключает
/// рендер вместе с живой водой; сменилось — загруженные чанки
/// перемешиваются (VoxelWorld::remeshAll). По умолчанию выключено.
void setMeshWaterDepth(bool on);
bool meshWaterDepth();

/// Запекать ли мешеру свет светильников (Quad::light, ROADMAP 3.5.10).
/// Выключает рендер вместе с «Источниками света: Off» — тогда свет не
/// считается вовсе; сменилось — загруженные чанки перемешиваются
/// (VoxelWorld::remeshAll). По умолчанию включено.
void setMeshLight(bool on);
bool meshLight();

/// Свет для мешера: источники не блоком (огонь мира) и сколько
/// источников нашлось в поле чанка (по нему мир знает, что правка блока
/// у чанка может сдвинуть свет соседей, VoxelWorld::setVoxel).
/// Высоты [lo, hi] в одном слове — Chunk::lightSpan.
constexpr u32 packLightSpan(i32 lo, i32 hi) { return (u32)(u16)lo | ((u32)(u16)hi << 16); }
/// Пустые высоты: поля света нет.
constexpr u32 NO_LIGHT_SPAN = packLightSpan(1, 0);

struct MeshLightIo {
    std::span<const LightSeed> extra;   ///< в клетках мира
    /// Свет не считать вовсе, даже если он включён: изометрическому
    /// снимку он не нужен (там его гасит шейдер), а квады он дробит.
    bool skip = false;
    /// Растения чанка: свет клетки, где стоит каждое (render::FloraGpuInstance),
    /// — в floraLight, по порядку; у чанка без света floraLight пуст.
    std::span<const FloraInstance> flora;
    std::vector<CornerLight>*      floraLight = nullptr;
    u32 seeds = 0;                      ///< выход: источников в поле с каймой
    i32 yLo = 1, yHi = 0;               ///< выход: высоты поля (ChunkLight::yLo)
};

struct ChunkMesh {
    /// Квады живут только до выгрузки на GPU: сразу после неё список
    /// освобождается. При 72 байтах на квад и десяти тысячах квадов на
    /// чанк держать их постоянно — это сотни мегабайт на телефоне ради
    /// данных, которые уже лежат в видеопамяти. Если уровень
    /// понадобится снова, чанк перемешивается заново, в фоне.
    std::vector<Quad>  quads;
    /// Растения, которые видно при этих вокселях: из Chunk::flora — те,
    /// под которыми цела земля и у деревьев — ствол. Живут до выгрузки,
    /// как и квады: рендер забирает список к себе.
    std::vector<FloraInstance> flora;
    /// Свет светильников у каждого растения flora, по порядку (ROADMAP
    /// 3.5.10, MeshLightIo::floraLight); у чанка без света — пуст.
    std::vector<CornerLight> floraLight;
    std::atomic<bool>  ready{false};   ///< есть неотправленные на GPU данные
    u64                revision = 0;   ///< Chunk::version на момент построения
    bool               built = false;  ///< quads заполнены хотя бы раз
};

// Здесь был enum Lod и вместе с ним вся система уровней детализации:
// четыре меша на чанк, огрубление вокселей в клетки 2/4/8, юбки на
// стыках уровней, гистерезис у границ и машина состояний
// residentLod/targetLod/requestedLod в рендере. Всё это убрано: мир
// мешится и рисуется в полной детализации.

/// Данные одного чанка: воксели, метаданные и построенный меш.
/// Границы обрабатываются через указатели на соседей на этапе mesh.
struct Chunk {
    glm::ivec3 coord{0};

    // ------------------------------------------------------------
    // Воксельные данные. Пишет главный поток (setVoxel, загрузка
    // сейва) и задача генерации; читают задачи меширования и
    // физика. Любой доступ — под voxelMutex: unique для записи,
    // shared для чтения.
    // ------------------------------------------------------------
    mutable std::shared_mutex  voxelMutex;
    /// Блоки чанка по слоям — палитрой (VoxelLayers): в среднем 14 КБ
    /// вместо 256 КБ сырых u16 (ROADMAP «Глубокая оптимизация памяти»).
    /// Читать и писать — через at, set и setUnlocked; генерация и правки
    /// поверх неё — через черновик (draft), который живёт до pack.
    VoxelLayers voxels;
    static_assert(VoxelLayers::SIDE == CHUNK_SIZE && VoxelLayers::HEIGHT == CHUNK_SIZE_Y &&
                  VoxelLayers::VOLUME == CHUNK_VOL && VoxelLayers::LAYER == (1 << 10),
                  "слои VoxelLayers — по размерам чанка: слой — index >> 10");

    /// Высота поверхности по колонкам, индексация x * CHUNK_SIZE + z.
    ///
    /// Ровно то число, которое вернул бы WorldSource::surfaceHeight()
    /// для этой колонки: генерация всё равно считает его для каждой
    /// колонки чанка, и выбросить его, чтобы через кадр посчитать
    /// заново, — самая дорогая мелочь в проекте. Расчёт колонки — это
    /// все шумовые поля биома плюс три октавы рельефа, полмикросекунды
    /// на колонку. Миникарта звала его шестнадцать тысяч раз за
    /// проход (восемь миллисекунд), трава — шестьсот раз за
    /// пересборку, и оба раза для местности, которая уже лежит в
    /// памяти рядом.
    ///
    /// Две тысячи байт на чанк против ~14 КБ вокселей в слоях.
    /// Пишется под voxelMutex до того, как чанк помечен generated.
    std::array<i16, CHUNK_SIZE * CHUNK_SIZE> surfaceY{};

    /// Течение верхней грани воды, запечённое генерацией: по колонке
    /// (x * CHUNK_SIZE + z) — упакованные румб, скорость и бурление.
    ///
    /// Реки, озёра и море не текут сами: вода в мире не
    /// моделируется, и русло меняет только игрок. Поэтому течение
    /// известно заранее — оно пришло из графа стока вместе с руслом, —
    /// и пересчитывать его по соседним вокселям при каждой пересборке
    /// меша незачем. Оценка по рельефу (estimateWaterFlow) остаётся
    /// только для колонок, где игрок нарушил воду: там верхняя грань
    /// уже не на запечённой высоте.
    std::array<u8, CHUNK_SIZE * CHUNK_SIZE> waterFlow{};
    /// Высота верхней грани (y верхнего блока воды + 1), к которой
    /// относится waterFlow. Ноль — ничего не запечено.
    std::array<u8, CHUNK_SIZE * CHUNK_SIZE> waterFlowY{};

    /// Уровень моря там, где стоит чанк, — его ставит источник мира.
    /// Мешер по нему отличает открытое море от реки там, где игрок
    /// нарушил воду: у глубокой воды на уровне моря течения нет.
    /// NO_SEA — моря нет, стоячей считается только замкнутая вода.
    static constexpr i16 NO_SEA = -32768;
    i16 seaLevel = NO_SEA;

    /// Растения и мелкие модели чанка (world/flora_kinds.h). Пишет
    /// генерация под voxelMutex, как и воксели; после неё записи не
    /// прибавляются и не уходят — срубленное дерево или вскопанная
    /// трава отсеиваются при мешировании по вокселям. Меняется только
    /// вариант записи — сорвали, срезали, отросло (VoxelWorld::editFlora),
    /// тоже под voxelMutex: читать список — под ним. Порядок — по
    /// FloraClass.
    std::vector<FloraInstance> flora;

    // ------------------------------------------------------------
    // Готовый меш чанка.
    // Пишет задача меширования, читает поток рендера — под meshMutex.
    // ------------------------------------------------------------
    mutable std::mutex       meshMutex;
    /// Меш чанка. Один: уровней детализации больше нет.
    ChunkMesh mesh;


    /// Состояние асинхронного конвейера.
    std::atomic<bool> generated{false};
    std::atomic<bool> removed{false};   ///< выгружен: задачи должны выйти
    /// Чанк уже стоит в очереди готовых мешей. Раньше дубликаты
    /// отсеивались линейным поиском по всей очереди под общим
    /// замком — из каждого рабочего потока, на каждый достроенный
    /// меш.
    std::atomic<bool> queuedForUpload{false};
    std::atomic<u64>  version{0};       ///< растёт при каждом изменении вокселей

    /// Номер заказа на меширование, растёт при каждой постановке задачи.
    ///
    /// Задача уносит номер с собой и перед записью сверяет его с
    /// текущим: если пока она считала, меш заказали заново, её
    /// результат — уже прошлое, и записывать его нельзя. Без этой
    /// сверки старая задача затирала состояние более нового запроса.
    std::atomic<u64>  meshSeq{0};

    /// Высоты поля света чанка (с каймой LIGHT_MARGIN) при последнем
    /// меше: правка вокселя на этих высотах может сдвинуть свет и у
    /// соседей (VoxelWorld::setVoxel), вне них — нет. Лава в пещере не
    /// заставляет правку на поверхности перестраивать соседей, пока у
    /// поверхности в том же поле нет своего света: высоты — одни на все
    /// источники поля, от нижнего до верхнего (лишняя перестройка, не
    /// ошибка). Без
    /// источников — пусто (NO_LIGHT_SPAN); до первого меша — весь
    /// столб: не знаем. Упаковка — packLightSpan.
    std::atomic<u32> lightSpan{ packLightSpan(0, CHUNK_SIZE_Y - 1) };
    bool lightNearY(i32 y) const {
        const u32 s = lightSpan.load(std::memory_order_relaxed);
        return y >= (i32)(s & 0xFFFFu) && y <= (i32)(s >> 16);
    }

    /// ---- Для окна отладки ----
    /// Когда чанк заказан (dbg::now). Задержки «заказ → воксели» и
    /// «заказ → первый меш на GPU» меряются от него. Пишется до
    /// постановки задачи генерации и больше не меняется.
    f64  requestedAt = -1.0;
    /// Меш этого чанка уже выгружался на GPU. Трогает только главный
    /// поток (RenderSystem::prepareFrame).
    bool shownOnce = false;

    // ---- Доступ к вокселям ----
    /// Чтение вокселя. Вызывающий должен удерживать voxelMutex
    /// (хотя бы shared) — как это делает меширование.
    inline u16 at(i32 x, i32 y, i32 z) const {
        if ((u32)x >= (u32)CHUNK_SIZE || (u32)y >= (u32)CHUNK_SIZE_Y || (u32)z >= (u32)CHUNK_SIZE)
            return AIR;
        return atIndex(chunkIndex(x, y, z));
    }
    /// Чтение по индексу chunkIndex, без проверки границ.
    inline u16 atIndex(i32 index) const {
        return draft_ ? (*draft_)[(usize)index] : voxels.get(index);
    }

    /// Черновик вокселей — сырые u16 на время генерации и правок поверх
    /// неё: генерации нужен быстрый произвольный доступ ко всему чанку,
    /// и она пишет его целиком. Заводится из вокселей чанка (новый чанк
    /// — воздух) и живёт до pack(); пока он есть, at и set работают с
    /// ним. Вызывающий держит voxelMutex уникально (или чанк ещё никому
    /// не виден — проверки, worldhash).
    using Draft = std::array<u16, CHUNK_VOL>;
    Draft& draft();
    bool hasDraft() const { return draft_ != nullptr; }
    /// Черновик для чтения; нет его — nullptr.
    const u16* draftData() const { return draft_ ? draft_->data() : nullptr; }
    /// Черновик — в слои, буфер черновика — в запас для следующего.
    /// Без черновика — ничего. Под voxelMutex уникально.
    void pack();
    /// Все воксели — в out (CHUNK_VOL значений), из черновика или слоёв.
    /// Под voxelMutex хотя бы shared.
    void copyVoxels(u16* out) const;
    /// Сколько памяти держат воксели: слои в куче или черновик.
    usize voxelBytes() const;
    /// Сверх sizeof(Chunk): куча слоёв или черновик — как запомнили
    /// последние pack() или draft(). Его читает счёт памяти мира
    /// (VoxelWorld::residentBytes) без замка вокселей. Запись блока
    /// после сжатия может расширить слой (до 2 КБ на слой) — это число
    /// её не видит: в игре чанк сжимается раз, при генерации, а правки
    /// игрока малы против неё; потолок закладывает с запасом
    /// (VoxelWorld::CHUNK_VOXEL_PLAN_BYTES).
    std::atomic<u32> residentVoxelBytes{0};
    /// Записывает воксель, сам захватывая voxelMutex, и возвращает
    /// прежний блок (UNKNOWN — координата вне чанка).
    /// Не вызывать, если замок уже удерживается — используйте setUnlocked().
    inline u16 set(i32 x, i32 y, i32 z, u16 id) {
        if ((u32)x >= (u32)CHUNK_SIZE || (u32)y >= (u32)CHUNK_SIZE_Y || (u32)z >= (u32)CHUNK_SIZE)
            return UNKNOWN;
        u16 old;
        {
            std::unique_lock lk(voxelMutex);
            old = atIndex(chunkIndex(x, y, z));
            writeIndex(chunkIndex(x, y, z), id);
        }
        version.fetch_add(1, std::memory_order_release);
        return old;
    }

    /// Запись без захвата замка: вызывающий уже держит voxelMutex
    /// уникально (генерация чанка, применение дельт сейва).
    inline void setUnlocked(i32 x, i32 y, i32 z, u16 id) {
        if ((u32)x >= (u32)CHUNK_SIZE || (u32)y >= (u32)CHUNK_SIZE_Y || (u32)z >= (u32)CHUNK_SIZE)
            return;
        writeIndex(chunkIndex(x, y, z), id);
    }
    inline bool inBounds(i32 x, i32 y, i32 z) const {
        return (u32)x < (u32)CHUNK_SIZE && (u32)y < (u32)CHUNK_SIZE_Y && (u32)z < (u32)CHUNK_SIZE;
    }

    Chunk() = default;
    ~Chunk();
    Chunk(const Chunk&) = delete;
    Chunk& operator=(const Chunk&) = delete;

private:
    inline void writeIndex(i32 index, u16 id) {
        if (draft_) (*draft_)[(usize)index] = id;
        else        voxels.set(index, id);
    }
    std::unique_ptr<Draft> draft_;
};

/// Greedy Meshing. Возвращает количество квадов.
/// Соседи нужны для корректной отсечки граней на границах чанка.
struct ChunkNeighbors {
    const Chunk* nx = nullptr;
    const Chunk* px = nullptr;
    const Chunk* ny = nullptr;
    const Chunk* py = nullptr;
    const Chunk* nz = nullptr;
    const Chunk* pz = nullptr;
    /// Соседи по диагонали. Угол чанка смотрит в их колонку: затенение
    /// углов, небо на стыке и толща воды в общем углу четырёх чанков.
    /// Без них угловая колонка читалась воздухом, и четыре чанка видели
    /// общий угол каждый по-своему — шов.
    const Chunk* nxnz = nullptr;
    const Chunk* pxnz = nullptr;
    const Chunk* nxpz = nullptr;
    const Chunk* pxpz = nullptr;
};

/// Строит слитый меш чанка в полной детализации.
/// Контейнер вывода шаблонный: задача меширования складывает квады
/// в std::pmr::vector поверх арены воркера, тесты — в обычный vector.
template<typename QuadContainer>
u32 buildGreedyMeshInto(const Chunk& chunk, const ChunkNeighbors& nb,
                        QuadContainer& outQuads, MeshLightIo* light = nullptr);

/// Чтение вокселя с учётом границ чанка.
///
/// Возвращает три разных исхода, а не два: настоящий блок, AIR — и
/// UNKNOWN, если соседнего чанка ещё нет. Мешер обязан их различать:
/// по неизвестной стороне грань не строится. Объявлено здесь, чтобы
/// договор можно было проверить, а не только прочитать.
u16 sampleVoxel(const Chunk& c, const ChunkNeighbors& nb, i32 x, i32 y, i32 z);

u32 buildGreedyMesh(const Chunk& chunk, const ChunkNeighbors& nb,
                    std::vector<Quad>& outQuads, MeshLightIo* light = nullptr);
u32 buildGreedyMesh(const Chunk& chunk, const ChunkNeighbors& nb,
                    std::pmr::vector<Quad>& outQuads, MeshLightIo* light = nullptr);

} // namespace world
