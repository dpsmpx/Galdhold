/**
 * @file chunk.cpp
 * @brief Мир: чанки, процедурная генерация, биомы, структуры, цикл суток.
 */
// Генерация мира одинакова бит в бит на любой платформе (DECISIONS Р2):
// строгая плавающая точка — до всех включений (core/det_math.h).
#include "../core/det_math.h"
STRICT_FP_BEGIN
#include "chunk.h"
#include "../core/memory.h"
#include "../core/log.h"
#include <cstring>
#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <memory>
#include <memory_resource>
#include <mutex>
#include <span>
#include <vector>

namespace world {

// ---- Черновик вокселей ----
//
// Черновик — 256 КБ сырых u16 на время генерации чанка. Новый каждый
// раз дорог не выделением, а первым касанием страниц (их обнуляет
// ядро), — как прежде весь чанк (ChunkPool). Поэтому отпущенные
// черновики ждут следующего в небольшом запасе: генерация идёт на
// нескольких рабочих потоках, и черновиков разом — не больше, чем их.
namespace {

struct DraftStock {
    static constexpr usize CAPACITY = 8;
    std::mutex mtx;
    std::vector<std::unique_ptr<Chunk::Draft>> free;
};

DraftStock& draftStock() {
    static DraftStock* s = new DraftStock();   // переживает выход: чанки отпускают черновики и тогда
    return *s;
}

std::unique_ptr<Chunk::Draft> takeDraft() {
    DraftStock& st = draftStock();
    {
        std::lock_guard lk(st.mtx);
        if (!st.free.empty()) {
            std::unique_ptr<Chunk::Draft> d = std::move(st.free.back());
            st.free.pop_back();
            return d;
        }
    }
    return std::make_unique<Chunk::Draft>();
}

void giveDraft(std::unique_ptr<Chunk::Draft> d) {
    if (!d) return;
    DraftStock& st = draftStock();
    std::lock_guard lk(st.mtx);
    if (st.free.size() < DraftStock::CAPACITY) st.free.push_back(std::move(d));
}

} // namespace

Chunk::~Chunk() { giveDraft(std::move(draft_)); }

Chunk::Draft& Chunk::draft() {
    if (!draft_) {
        draft_ = takeDraft();
        voxels.unpack(draft_->data());
        residentVoxelBytes.store((u32)sizeof(Draft), std::memory_order_relaxed);
    }
    return *draft_;
}

void Chunk::pack() {
    if (!draft_) return;
    voxels.assign(draft_->data());
    giveDraft(std::move(draft_));
    residentVoxelBytes.store((u32)voxels.heapBytes(), std::memory_order_relaxed);
}

void Chunk::copyVoxels(u16* out) const {
    if (draft_) std::memcpy(out, draft_->data(), sizeof(Draft));
    else        voxels.unpack(out);
}

usize Chunk::voxelBytes() const {
    return sizeof(VoxelLayers) + (draft_ ? sizeof(Draft) : voxels.heapBytes());
}

// Сэмплирование вокселя с учётом границ чанка — обёртка над соседями.
// Объявлена в chunk.h: договор о трёх исходах проверяется тестом.
u16 sampleVoxel(const Chunk& c, const ChunkNeighbors& nb,
                i32 x, i32 y, i32 z)
{
    if (c.inBounds(x, y, z)) return c.atIndex(chunkIndex(x, y, z));

    // По диагонали — угловой сосед: колонку в общем углу четырёх чанков
    // все четыре читают одну и ту же.
    if ((x < 0 || x >= CHUNK_SIZE) && (z < 0 || z >= CHUNK_SIZE)) {
        const Chunk* d = x < 0 ? (z < 0 ? nb.nxnz : nb.nxpz) : (z < 0 ? nb.pxnz : nb.pxpz);
        if (!d) return UNKNOWN;
        return d->at(x < 0 ? x + CHUNK_SIZE : x - CHUNK_SIZE, y, z < 0 ? z + CHUNK_SIZE : z - CHUNK_SIZE);
    }
    if (x < 0)             return nb.nx ? nb.nx->at(x + CHUNK_SIZE, y, z) : UNKNOWN;
    if (x >= CHUNK_SIZE)   return nb.px ? nb.px->at(x - CHUNK_SIZE, y, z) : UNKNOWN;
    if (z < 0)             return nb.nz ? nb.nz->at(x, y, z + CHUNK_SIZE) : UNKNOWN;
    if (z >= CHUNK_SIZE)   return nb.pz ? nb.pz->at(x, y, z - CHUNK_SIZE) : UNKNOWN;

    // Выше потолка мира — настоящий воздух: там ничего нет и не будет.
    if (y >= CHUNK_SIZE_Y) return nb.py ? nb.py->at(x, y - CHUNK_SIZE_Y, z) : AIR;
    // Ниже дна — не воздух: наружу дно мира смотреть не должно, иначе
    // мешер строит по нему грань, которую никто никогда не увидит.
    if (y < 0)             return nb.ny ? nb.ny->at(x, y + CHUNK_SIZE_Y, z) : UNKNOWN;
    return AIR;
}

namespace {

// Перекрывает ли блок свет для затенения углов. Воздух и всё
// прозрачное — нет: сквозь стекло, листву и воду угол не темнеет.
inline bool blocksLight(const BlockRegistry& reg, u16 id) {
    if (id == AIR) return false;
    // Незагруженный сосед свет не перекрывает: иначе на стыке
    // появлялась бы тень от блока, которого, может, и нет вовсе.
    // Когда сосед подгрузится, чанк перемешируется и посчитает честно.
    if (id == UNKNOWN) return false;
    return reg.get(id).blocksLight();
}

// Затенение одного угла грани по трём соседям над ней: два «ребра»
// и «диагональ». Классическая схема воксельного AO: если оба ребра
// заняты, диагональ уже не важна — угол закрыт полностью.
// 3 — открыт, 0 — зажат.
inline u8 cornerAo(bool edge1, bool edge2, bool corner) {
    if (edge1 && edge2) return 0;
    return (u8)(3 - (u8)edge1 - (u8)edge2 - (u8)corner);
}

// Оси граней: для каждой грани (u, v, w) и направление по w.
// face 0..5 → +X, -X, +Y, -Y, +Z, -Z
struct FaceAxes { i32 u, v, w; i32 sign; };
constexpr FaceAxes FACES[6] = {
    {1, 2, 0, +1}, // +X
    {1, 2, 0, -1}, // -X
    {0, 2, 1, +1}, // +Y
    {0, 2, 1, -1}, // -Y
    {0, 1, 2, +1}, // +Z
    {0, 1, 2, -1}, // -Z
};

// ============================================================
// Объём для меширования: чанк вместе с соседями, читаемый по одному
// вокселю. Размеры лежат полями, а не константами, потому что по ним
// ходят все три оси обхода разом.
// ============================================================
struct MeshVolume {
    const Chunk*          chunk = nullptr;
    const ChunkNeighbors* nb    = nullptr;
    /// Воксели своего чанка сырыми u16: черновик или развёрнутые слои
    /// (Chunk::voxels — палитра). Мешер читает каждый воксель с
    /// соседями по многу раз, и разворачивать слой на каждом чтении
    /// стоило четверть времени меша; развернуть чанк целиком — около
    /// 30 мкс на меш.
    const u16*            raw   = nullptr;
    i32 dimX = CHUNK_SIZE, dimY = CHUNK_SIZE_Y, dimZ = CHUNK_SIZE;

    u16 at(i32 x, i32 y, i32 z) const {
        if (raw && (u32)x < (u32)CHUNK_SIZE && (u32)y < (u32)CHUNK_SIZE_Y && (u32)z < (u32)CHUNK_SIZE)
            return raw[chunkIndex(x, y, z)];
        return sampleVoxel(*chunk, *nb, x, y, z);
    }
};


// Высота верхней непрозрачной клетки в колонке, -1 если колонка
// пуста. Считается один раз на чанк, с рамкой в одну клетку, чтобы
// грани на стыке смотрели в соседний чанк, а не в пустоту — иначе на
// границах пошёл бы шов из светлых пикселей.
//
// Такой «столбик сверху» — не полноценное распространение света, зато
// у него нет ни очередей, ни пересчёта соседей, ни швов: он смотрит
// строго вверх, а вертикаль чанка не покидает. Пещеры и навесы он
// отделяет от открытого склона, а это главное.
constexpr i32 SKY_BORDER = 1;

struct SkyMap {
    std::vector<i16> top;
    i32 dim = 0;        ///< ширина с рамкой
    i32 dimZ = 0;

    i16 at(i32 x, i32 z) const {
        const i32 ix = x + SKY_BORDER, iz = z + SKY_BORDER;
        if ((u32)ix >= (u32)dim || (u32)iz >= (u32)dimZ) return -1;
        return top[(usize)iz * dim + ix];
    }
};

void buildTopSolid(const MeshVolume& vol, const BlockRegistry& reg, SkyMap& sky) {
    sky.dim  = vol.dimX + SKY_BORDER * 2;
    sky.dimZ = vol.dimZ + SKY_BORDER * 2;
    sky.top.assign((usize)sky.dim * sky.dimZ, (i16)-1);
    for (i32 z = -SKY_BORDER; z < vol.dimZ + SKY_BORDER; ++z) {
        for (i32 x = -SKY_BORDER; x < vol.dimX + SKY_BORDER; ++x) {
            i32 y = vol.dimY - 1;
            for (; y >= 0; --y)
                if (blocksLight(reg, vol.at(x, y, z))) break;
            sky.top[(usize)(z + SKY_BORDER) * sky.dim + (x + SKY_BORDER)] = (i16)y;
        }
    }
}

/// Открытость неба в клетке, 0..7. Над верхней непрозрачной клеткой —
/// полностью открыто; ниже гаснет за пять клеток. Остаток не нулевой:
/// в абсолютной темноте пещера не читается, она просто исчезает.
inline u8 skyAt(const SkyMap& sky, i32 x, i32 y, i32 z) {
    const i32 t = sky.at(x, z);
    if (y > t) return 7;
    const i32 depth = t - y + 1;
    const i32 v = 7 - (depth * 7 + 2) / 5;
    return (u8)(v < 0 ? 0 : v);
}

// Открытость неба во всех четырёх углах грани, по три бита на угол.
// Угол видит четыре клетки, сходящиеся в нём: усреднение по ним даёт
// плавный переход вместо ступеньки в одну клетку на входе в пещеру.
u16 faceSky(const SkyMap& sky, const i32 n[3], const FaceAxes& ax) {
    auto at = [&](i32 du, i32 dv) {
        i32 p[3] = { n[0], n[1], n[2] };
        p[ax.u] += du;
        p[ax.v] += dv;
        return (i32)skyAt(sky, p[0], p[1], p[2]);
    };
    const i32 c  = at(0, 0);
    const i32 uM = at(-1, 0),  uP = at(1, 0);
    const i32 vM = at(0, -1),  vP = at(0, 1);
    const i32 mm = at(-1, -1), pm = at(1, -1);
    const i32 pp = at(1, 1),   mp = at(-1, 1);

    auto avg = [](i32 a, i32 b, i32 d, i32 e) {
        return (u16)((a + b + d + e + 2) / 4);
    };
    return (u16)( avg(c, uM, vM, mm)
              | (avg(c, uP, vM, pm) << 3)
              | (avg(c, uP, vP, pp) << 6)
              | (avg(c, uM, vP, mp) << 9));
}

// Затенение всех четырёх углов грани, упакованное по два бита:
// углы p0..p3 в том же порядке, в каком мешер строит квад
// (начало, +du, +du+dv, +dv).
//
// n — клетка ПЕРЕД гранью, то есть та, из которой на грань смотрят.
// Тень даёт то, что стоит рядом с ней в плоскости грани: восемь
// соседей, из них каждый угол видит два ребра и одну диагональ.
u8 faceAo(const MeshVolume& vol, const BlockRegistry& reg,
          const i32 n[3], const FaceAxes& ax)
{
    auto occ = [&](i32 du, i32 dv) {
        i32 p[3] = { n[0], n[1], n[2] };
        p[ax.u] += du;
        p[ax.v] += dv;
        return blocksLight(reg, vol.at(p[0], p[1], p[2]));
    };
    const bool uM = occ(-1, 0),  uP = occ(1, 0);
    const bool vM = occ(0, -1),  vP = occ(0, 1);
    const bool mm = occ(-1, -1), pm = occ(1, -1);
    const bool pp = occ(1, 1),   mp = occ(-1, 1);

    return (u8)( cornerAo(uM, vM, mm)
              | (cornerAo(uP, vM, pm) << 2)
              | (cornerAo(uP, vP, pp) << 4)
              | (cornerAo(uM, vP, mp) << 6));
}

} // namespace


namespace {

/// Reads the stored terrain surface from this chunk or one of its four
/// already-generated neighbours.
bool sampleSurfaceY(const Chunk& c, const ChunkNeighbors& nb,
                    i32 x, i32 z, i32& outY)
{
    if ((u32)x < (u32)CHUNK_SIZE && (u32)z < (u32)CHUNK_SIZE) {
        outY = c.surfaceY[(usize)x * CHUNK_SIZE + z];
        return outY > 0;
    }
    if (x < 0) {
        if (!nb.nx || (u32)z >= (u32)CHUNK_SIZE) return false;
        x += CHUNK_SIZE;
        outY = nb.nx->surfaceY[(usize)x * CHUNK_SIZE + z];
        return outY > 0;
    }
    if (x >= CHUNK_SIZE) {
        if (!nb.px || (u32)z >= (u32)CHUNK_SIZE) return false;
        x -= CHUNK_SIZE;
        outY = nb.px->surfaceY[(usize)x * CHUNK_SIZE + z];
        return outY > 0;
    }
    if (z < 0) {
        if (!nb.nz) return false;
        z += CHUNK_SIZE;
        outY = nb.nz->surfaceY[(usize)x * CHUNK_SIZE + z];
        return outY > 0;
    }
    if (z >= CHUNK_SIZE) {
        if (!nb.pz) return false;
        z -= CHUNK_SIZE;
        outY = nb.pz->surfaceY[(usize)x * CHUNK_SIZE + z];
        return outY > 0;
    }
    return false;
}

/// Water on a stepped slope can differ by one block in height.
bool sampleWaterNear(const Chunk& c, const ChunkNeighbors& nb,
                     i32 x, i32 y, i32 z)
{
    for (i32 dy = -1; dy <= 1; ++dy) {
        const i32 yy = y + dy;
        if (yy < 0 || yy >= CHUNK_SIZE_Y) continue;
        if (blocks().get(sampleVoxel(c, nb, x, yy, z)).liquid == Liquid::Water) return true;
    }
    return false;
}

/// Conservative render-only flow inference.
///
/// Deep sea and enclosed shallow pools remain calm. A water path gets
/// directional motion only when its stored terrain surface slopes
/// persistently downhill and water continues downstream.
u8 estimateWaterFlow(const Chunk& c, const ChunkNeighbors& nb,
                     i32 x, i32 z, i32 waterTopY)
{
    if ((u32)x >= (u32)CHUNK_SIZE || (u32)z >= (u32)CHUNK_SIZE) return 0;

    i32 bed = 0;
    if (!sampleSurfaceY(c, nb, x, z, bed)) return 0;

    const i32 depth = waterTopY - bed;
    const i32 sea = c.seaLevel;
    if (sea != Chunk::NO_SEA && waterTopY <= sea + 1 && bed <= sea - 2 && depth >= 4)
        return 0;

    i32 east = 0, west = 0, north = 0, south = 0;
    if (!sampleSurfaceY(c, nb, x + 1, z, east) ||
        !sampleSurfaceY(c, nb, x - 1, z, west) ||
        !sampleSurfaceY(c, nb, x, z - 1, north) ||
        !sampleSurfaceY(c, nb, x, z + 1, south))
        return 0;

    const f32 dropE = (f32)(bed - east);
    const f32 dropW = (f32)(bed - west);
    const f32 dropN = (f32)(bed - north);
    const f32 dropS = (f32)(bed - south);

    const f32 gx = 0.5f * (dropE - dropW);
    const f32 gz = 0.5f * (dropS - dropN);
    const f32 ax = gx >= 0.f ? gx : -gx;
    const f32 az = gz >= 0.f ? gz : -gz;
    const f32 maxAxis = ax > az ? ax : az;
    if (maxAxis < 0.35f) return 0;

    i32 sx = 0, sz = 0;
    if (ax > az * 1.5f) sx = gx > 0.f ? 1 : -1;
    else if (az > ax * 1.5f) sz = gz > 0.f ? 1 : -1;
    else {
        sx = gx >= 0.f ? 1 : -1;
        sz = gz >= 0.f ? 1 : -1;
    }

    bool downstreamWater = sampleWaterNear(c, nb, x + sx, waterTopY - 1, z + sz);
    if (!downstreamWater) {
        if (sx != 0 && sz == 0)
            downstreamWater = sampleWaterNear(c, nb, x + sx, waterTopY, z);
        if (sz != 0 && sx == 0)
            downstreamWater = sampleWaterNear(c, nb, x, waterTopY, z + sz);
    }
    if (!downstreamWater) return 0;

    i32 run = 0;
    i32 cx = x, cz = z, prevBed = bed;
    for (i32 step = 0; step < 4; ++step) {
        cx += sx;
        cz += sz;
        i32 nextBed = 0;
        if (!sampleSurfaceY(c, nb, cx, cz, nextBed)) break;
        if (!sampleWaterNear(c, nb, cx, waterTopY - 1, cz) &&
            !sampleWaterNear(c, nb, cx, waterTopY, cz))
            break;
        if (prevBed - nextBed < 1) break;
        prevBed = nextBed;
        ++run;
    }

    if (run == 0 && maxAxis < 0.8f) return 0;

    f32 speed = 0.04f * (f32)run + maxAxis * 0.20f;
    if (speed > 1.f) speed = 1.f;
    if (speed < 0.f) speed = 0.f;
    const u8 speedQ = (u8)(speed * 7.f + 0.5f);
    if (speedQ == 0) return 0;

    i32 waterNeighbours = 0;
    if (sampleWaterNear(c, nb, x + 1, waterTopY - 1, z)) ++waterNeighbours;
    if (sampleWaterNear(c, nb, x - 1, waterTopY - 1, z)) ++waterNeighbours;
    if (sampleWaterNear(c, nb, x, waterTopY - 1, z + 1)) ++waterNeighbours;
    if (sampleWaterNear(c, nb, x, waterTopY - 1, z - 1)) ++waterNeighbours;

    u8 turbulence = 0;
    if (waterNeighbours <= 1) turbulence = 3;
    else if (waterNeighbours == 2) turbulence = 2;
    else if (waterNeighbours == 3) turbulence = 1;
    if (run <= 1 && turbulence < 3) ++turbulence;

    u8 dir = 0;
    if (sx > 0 && sz == 0) dir = 0;       // E
    else if (sx > 0 && sz > 0) dir = 1;  // SE
    else if (sx == 0 && sz > 0) dir = 2; // S
    else if (sx < 0 && sz > 0) dir = 3;  // SW
    else if (sx < 0 && sz == 0) dir = 4; // W
    else if (sx < 0 && sz < 0) dir = 5;  // NW
    else if (sx == 0 && sz < 0) dir = 6; // N
    else dir = 7;                         // NE

    return (u8)(dir | (speedQ << 3) | (turbulence << 6));
}

} // namespace
namespace {
std::atomic<bool> gMeshWaterDepth{ false };
std::atomic<bool> gMeshLight{ true };
} // namespace

void setMeshWaterDepth(bool on) { gMeshWaterDepth.store(on, std::memory_order_release); }
bool meshWaterDepth() { return gMeshWaterDepth.load(std::memory_order_acquire); }
void setMeshLight(bool on) { gMeshLight.store(on, std::memory_order_release); }
bool meshLight() { return gMeshLight.load(std::memory_order_acquire); }

// ============================================================
// Greedy Meshing по 3 осям x 6 граней x слоям.
// ============================================================
template<typename QuadContainer>
u32 buildGreedyMeshInto(const Chunk& chunk, const ChunkNeighbors& nb,
                        QuadContainer& outQuads, MeshLightIo* light)
{
    outQuads.clear();

    MeshVolume vol;
    vol.chunk = &chunk;
    vol.nb    = &nb;
    // Свой чанк — сырыми u16 (MeshVolume::raw): черновик как есть, слои
    // — развёрнутыми в буфер потока.
    static thread_local std::unique_ptr<u16[]> rawVoxels;
    if (const u16* d = chunk.draftData()) {
        vol.raw = d;
    } else {
        if (!rawVoxels) rawVoxels = std::make_unique<u16[]>((usize)CHUNK_VOL);
        chunk.copyVoxels(rawVoxels.get());
        vol.raw = rawVoxels.get();
    }
    vol.dimX  = CHUNK_SIZE;
    vol.dimY  = CHUNK_SIZE_Y;
    vol.dimZ  = CHUNK_SIZE;

    // Маска плоскости слоя. Раньше она была фиксированной 256x256 и
    // обнулялась целиком на каждый слой: 384 слоя x 192 КБ давали
    // ~73 МБ memset на один вызов, и это при бюджете 16 мс на чанк.
    // Теперь размер — под фактическую грань, и чистится только
    // использованная часть.
    static thread_local std::vector<u16> mask;
    // Затенение углов, открытость неба и направление течения идут
    // параллельными масками: одинаковые WATER-квады с разным потоком
    // нельзя сливать в один большой шейдерный участок.
    static thread_local std::vector<u8>  aoMask;
    static thread_local std::vector<u16> skyMask;
    static thread_local std::vector<u8>  flowMask;
    // Толща воды под углами верхней грани воды: по 4 бита на угол.
    static thread_local std::vector<u16> depthMask;
    // Свет светильников в углах (ROADMAP 3.5.10) — только у освещённого
    // чанка: у прочих маска не заводится и слиянию не мешает.
    using LightCorners = std::array<CornerLight, 4>;
    static thread_local std::vector<LightCorners> lightMask;
    // Толща воды по колонкам слоя верхних граней, с рамкой в клетку:
    // угол грани делит её с соседними колонками. -1 — ещё не считали,
    // DEPTH_UNREAD — колонку не прочесть (сосед не загружен): в среднее
    // угла она не идёт.
    static thread_local std::vector<i8>  colDepth;
    constexpr i32 DEPTH_DIM = CHUNK_SIZE + 2;
    constexpr i32 DEPTH_UNREAD = 127;
    static_assert(DEPTH_UNREAD > WATER_DEPTH_MAX, "метка — не толща");

    const i32 maxDim = vol.dimY > vol.dimX ? vol.dimY : vol.dimX;
    const usize need = (usize)maxDim * maxDim;
    if (mask.size()     < need) mask.assign(need, 0);
    if (aoMask.size()   < need) aoMask.assign(need, 0);
    if (skyMask.size()  < need) skyMask.assign(need, 0);
    if (flowMask.size() < need) flowMask.assign(need, 0);
    if (depthMask.size() < need) depthMask.assign(need, 0);
    if (lightMask.size() < need) lightMask.assign(need, LightCorners{});
    colDepth.resize((usize)DEPTH_DIM * DEPTH_DIM);
    // Один раз на чанк: переключили посреди — этот меш закажут заново.
    const bool wantDepth = meshWaterDepth();

    static thread_local SkyMap skyMap;
    auto& reg = blocks();
    buildTopSolid(vol, reg, skyMap);

    // Поле света чанка с каймой из соседей. Один раз на чанк, как и
    // глубина воды: выключили посреди — этот меш закажут заново.
    static thread_local ChunkLight lightField;
    const bool lit = meshLight() && !(light && light->skip) &&
        lightField.compute(chunk, nb, vol.raw, light ? light->extra : std::span<const LightSeed>{});
    if (light) {
        light->seeds = lit ? lightField.seeds() : 0;
        light->yLo = lit ? lightField.yLo() : 1;
        light->yHi = lit ? lightField.yHi() : 0;
        // Растения — свет клетки, где стоят (ChunkLight::standing), как
        // грань — свет клетки перед собой.
        if (light->floraLight) {
            light->floraLight->clear();
            if (lit) {
                light->floraLight->reserve(light->flora.size());
                for (const FloraInstance& f : light->flora)
                    light->floraLight->push_back(lightField.standing(f.lx, f.y, f.lz));
            }
        }
    }

    for (u8 face = 0; face < 6; ++face) {
        const FaceAxes ax = FACES[face];
        const i32 dimU = (ax.u == 0) ? vol.dimX : (ax.u == 1 ? vol.dimY : vol.dimZ);
        const i32 dimV = (ax.v == 0) ? vol.dimX : (ax.v == 1 ? vol.dimY : vol.dimZ);
        const i32 dimW = (ax.w == 0) ? vol.dimX : (ax.w == 1 ? vol.dimY : vol.dimZ);
        const i32 strideU = dimV;   // строка маски = ось V

        for (i32 slice = 0; slice < dimW; ++slice) {
            bool anyFace = false;
            bool depthFresh = false;   // colDepth — от прежнего слоя

            // Клеток воды подряд от (x, y, z) вниз, до WATER_DEPTH_MAX;
            // колонка, которую не прочесть, — DEPTH_UNREAD.
            auto depthAt = [&](i32 x, i32 y, i32 z) -> i32 {
                if (!depthFresh) {
                    std::fill(colDepth.begin(), colDepth.end(), (i8)-1);
                    depthFresh = true;
                }
                i8& d = colDepth[(usize)(z + 1) * DEPTH_DIM + (usize)(x + 1)];
                if (d < 0) {
                    // Угловой сосед читается сам (sampleVoxel): общий
                    // угол четырёх чанков у всех четырёх одной толщи.
                    const u16 top = vol.at(x, y, z);
                    i32 n = 0;
                    if (top == UNKNOWN) n = DEPTH_UNREAD;
                    else while (n < WATER_DEPTH_MAX && y - n >= 0) {
                        const u16 v = vol.at(x, y - n, z);
                        if (v == UNKNOWN || reg.get(v).liquid != Liquid::Water) break;
                        ++n;
                    }
                    d = (i8)n;
                }
                return d;
            };
            // Угол (gx, gz) — среднее прочитанных колонок из четырёх
            // вокруг него (своя колонка грани прочитана всегда).
            auto cornerDepth = [&](i32 gx, i32 gz, i32 y) -> u32 {
                i32 s = 0, n = 0;
                for (const i32 d : { depthAt(gx - 1, y, gz - 1), depthAt(gx, y, gz - 1),
                                     depthAt(gx - 1, y, gz), depthAt(gx, y, gz) })
                    if (d != DEPTH_UNREAD) { s += d; ++n; }
                return n ? (u32)((s + n / 2) / n) : 0u;
            };

            for (i32 iu = 0; iu < dimU; ++iu) {
                // Чистим только ту строку, которую сейчас заполняем.
                std::memset(mask.data()     + (usize)iu * strideU, 0, sizeof(u16) * (usize)dimV);
                std::memset(aoMask.data()   + (usize)iu * strideU, 0, sizeof(u8)  * (usize)dimV);
                std::memset(skyMask.data()  + (usize)iu * strideU, 0, sizeof(u16) * (usize)dimV);
                std::memset(flowMask.data() + (usize)iu * strideU, 0, sizeof(u8)  * (usize)dimV);
                std::memset(depthMask.data() + (usize)iu * strideU, 0, sizeof(u16) * (usize)dimV);
                if (lit)
                    std::fill_n(lightMask.begin() + (std::ptrdiff_t)((usize)iu * strideU), dimV, LightCorners{});

                for (i32 iv = 0; iv < dimV; ++iv) {
                    i32 c[3];
                    c[ax.u] = iu; c[ax.v] = iv; c[ax.w] = slice;
                    const u16 cur = vol.at(c[0], c[1], c[2]);
                    if (cur == AIR || cur == UNKNOWN) continue;
                    // Невидимый блок (ствол дерева) рисует рендер растений.
                    if (reg.get(cur).isInvisible) continue;

                    i32 n[3] = { c[0], c[1], c[2] };
                    n[ax.w] += ax.sign;
                    const u16 neighbor = vol.at(n[0], n[1], n[2]);

                    // Сосед неизвестен — решать нельзя.
                    //
                    // Три состояния, а не два: сосед есть и там воздух
                    // (грань открыта), сосед есть и там блок (грань
                    // закрыта), соседнего чанка ещё нет (неизвестно).
                    // Раньше третье считалось первым, и по краю
                    // незагруженного чанка вырастала наружная стена во
                    // всю толщу земли. Когда сосед подгрузится,
                    // VoxelWorld перестроит этот чанк, и настоящая
                    // граница появится сама.
                    if (neighbor == UNKNOWN) continue;

                    const BlockDef& cd = reg.get(cur);
                    const BlockDef& nd = reg.get(neighbor);

                    bool shouldEmit = false;
                    if (cd.isSolid && !cd.isTransparent) {
                        // Непрозрачный блок: грань видна, если сосед
                        // пропускает свет.
                        if (neighbor == AIR) shouldEmit = true;
                        else if (nd.isTransparent && neighbor != cur) shouldEmit = true;
                    } else if (cd.isTransparent && !cd.isLiquid()) {
                        // Листва и стекло: не склеиваем одинаковые блоки.
                        if (neighbor == AIR ||
                            (nd.isTransparent && !nd.isLiquid() && neighbor != cur))
                            shouldEmit = true;
                    } else if (cd.isLiquid()) {
                        // Вода: верхняя грань и берега.
                        if (face == 2 && neighbor == AIR) shouldEmit = true;
                        else if (face != 2 && face != 3 && neighbor == AIR) shouldEmit = true;
                    }

                    if (shouldEmit) {
                        const usize k = (usize)iu * strideU + iv;
                        mask[k]    = cur;
                        aoMask[k]  = faceAo(vol, reg, n, ax);
                        skyMask[k] = faceSky(skyMap, n, ax);
                        if (lit) lightField.face(n, ax.u, ax.v, lightMask[k].data());
                        if (cd.liquid == Liquid::Water && face == 2) {
                            const i32 sx = c[0];
                            const i32 sz = c[2];
                            // Запечённое генерацией течение — пока
                            // вода стоит там, где её поставил мир.
                            // Игрок нарушил русло — оцениваем заново.
                            const usize col = (usize)sx * CHUNK_SIZE + sz;
                            flowMask[k] = chunk.waterFlowY[col] == c[1] + 1
                                ? chunk.waterFlow[col]
                                : estimateWaterFlow(chunk, nb, sx, sz, c[1] + 1);
                            // Углы p0..p3 грани +Y: (x, z), (x+1, z),
                            // (x+1, z+1), (x, z+1) — u по x, v по z.
                            if (wantDepth)
                                depthMask[k] = (u16)(cornerDepth(sx, sz, c[1]) |
                                                     cornerDepth(sx + 1, sz, c[1]) << 4 |
                                                     cornerDepth(sx + 1, sz + 1, c[1]) << 8 |
                                                     cornerDepth(sx, sz + 1, c[1]) << 12);
                        }
                        anyFace = true;
                    }
                }
            }

            if (!anyFace) continue;   // сплошной слой внутри толщи — квадов нет

            // Жадное слияние в плоскости (u, v).
            for (i32 iv = 0; iv < dimV; ++iv) {
                for (i32 iu = 0; iu < dimU; ) {
                    const usize k0 = (usize)iu * strideU + iv;
                    const u16 b = mask[k0];
                    if (!b) { ++iu; continue; }
                    const u8  ao  = aoMask[k0];
                    const u16 sky = skyMask[k0];
                    const u8  flow = flowMask[k0];
                    const u16 depth = depthMask[k0];
                    const LightCorners lc = lit ? lightMask[k0] : LightCorners{};

                    auto same = [&](i32 u2, i32 v2) {
                        const usize k = (usize)u2 * strideU + v2;
                        return mask[k] == b &&
                               aoMask[k] == ao &&
                               skyMask[k] == sky &&
                               flowMask[k] == flow &&
                               depthMask[k] == depth &&
                               (!lit || lightMask[k] == lc);
                    };

                    i32 wU = 1;
                    while (iu + wU < dimU && same(iu + wU, iv)) ++wU;

                    i32 wV = 1;
                    bool ok = true;
                    while (iv + wV < dimV && ok) {
                        for (i32 k = 0; k < wU; ++k)
                            if (!same(iu + k, iv + wV)) { ok = false; break; }
                        if (ok) ++wV;
                    }

                    Quad q{};
                    q.v0.block  = b;
                    q.v0.face   = face;
                    q.v0.normal = face;

                    // Из клеток в блоки — ровно здесь и один раз.
                    glm::vec3 org(0.f);
                    org[ax.u] = (f32)iu;
                    org[ax.v] = (f32)iv;
                    org[ax.w] = (f32)(slice + (ax.sign > 0 ? 1 : 0));
                    q.v0.pos = org;

                    q.du = glm::vec3(0.f); q.du[ax.u] = (f32)wU;
                    q.dv = glm::vec3(0.f); q.dv[ax.v] = (f32)wV;

                    q.ao[0] = (u8)( ao       & 3);
                    q.ao[1] = (u8)((ao >> 2) & 3);
                    q.ao[2] = (u8)((ao >> 4) & 3);
                    q.ao[3] = (u8)((ao >> 6) & 3);
                    q.sky[0] = (u8)( sky        & 7);
                    q.sky[1] = (u8)((sky >>  3) & 7);
                    q.sky[2] = (u8)((sky >>  6) & 7);
                    q.sky[3] = (u8)((sky >>  9) & 7);

                    q.waterFlow = (reg.get(b).liquid == Liquid::Water && face == 2) ? flow : 0;
                    for (i32 i = 0; i < 4; ++i) q.waterDepth[i] = (u8)((depth >> (4 * i)) & 15u);
                    for (i32 i = 0; i < 4; ++i) q.light[i] = lc[(usize)i];

                    outQuads.push_back(q);

                    for (i32 y = 0; y < wV; ++y)
                        for (i32 x = 0; x < wU; ++x) {
                            const usize k = (usize)(iu + x) * strideU + (iv + y);
                            mask[k] = 0; aoMask[k] = 0; skyMask[k] = 0;
                            flowMask[k] = 0; depthMask[k] = 0;
                        }

                    iu += wU;
                }
            }
        }
    }

    return (u32)outQuads.size();
}

// Явные инстанциации: обычный vector для тестов и инструментов,
// pmr-вариант для задачи меширования поверх арены воркера.
u32 buildGreedyMesh(const Chunk& chunk, const ChunkNeighbors& nb,
                    std::vector<Quad>& outQuads, MeshLightIo* light) {
    return buildGreedyMeshInto(chunk, nb, outQuads, light);
}

u32 buildGreedyMesh(const Chunk& chunk, const ChunkNeighbors& nb,
                    std::pmr::vector<Quad>& outQuads, MeshLightIo* light) {
    return buildGreedyMeshInto(chunk, nb, outQuads, light);
}

} // namespace world
