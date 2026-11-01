/**
 * @file voxel_world.cpp
 * @brief Мир: чанки вокруг наблюдателя, их генерация источником, меши,
 * чтение и запись вокселей.
 */
#include "voxel_world.h"
#include "../core/debug_metrics.h"
#include "../core/log.h"
#include "../core/memory.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <thread>
#include <atomic>
#include <chrono>
#include <functional>
#include <iterator>
#include <limits>
#include <memory>
#include <memory_resource>
#include <mutex>
#include <shared_mutex>
#include <vector>

namespace world {

VoxelWorld::VoxelWorld(std::unique_ptr<WorldSource> source, i32 viewDistance)
    : source_(std::move(source)), boundary_(source_->boundaryBlock()),
      viewDistance_(viewDistance)
{
    // Блоки регистрирует потребитель движка на старте. Мир из одного
    // воздуха — забытая регистрация, а не пустой мир: всё, что спросит
    // реестр, получит нули, и ошибка всплывёт далеко отсюда.
    if (blocks().count() <= 1)
        LOGE("VoxelWorld: в реестре блоков один воздух — "
             "потребитель не зарегистрировал блоки до создания мира");
}

VoxelWorld::~VoxelWorld() {
    // ПЕРВЫМ делом объявляем себя умершими.
    //
    // Дальше мы всё равно попробуем дождаться задач, но дождаться
    // получается не всегда: планировщик могли остановить раньше нас,
    // а задачи могли не уложиться в отведённые пять секунд. На этих
    // двух путях деструктор идёт дальше, не дождавшись, — и раньше
    // оставлял в очереди задачи с сырым указателем на себя. Теперь
    // они увидят снятый флаг и выйдут, ничего не тронув.
    host_->alive.store(false, std::memory_order_release);

    // Задачи держат сырой указатель на менеджер, поэтому дожидаемся
    // их завершения. Чанки они держат через shared_ptr и переживут
    // очистку карты, но сам VoxelWorld — нет.
    {
        auto lk = mapUnique();
        for (auto& [_, c] : chunks_) c->removed.store(true, std::memory_order_release);
    }

    // Ждём ровно выполняющиеся задачи: каждая держит host_->running
    // разделяемо от проверки alive до конца работы, и исключительный
    // захват дождётся их всех. Лежащие в очереди ждать незачем — они
    // выйдут по снятому флагу, — а при остановленном планировщике и
    // нельзя: очередь никто не разберёт.
    //
    // Раньше здесь ждали счётчик задач не дольше пяти секунд и шли
    // дальше: задача длиннее переживала мир и писала в освобождённую
    // память. Долгую задачу теперь называем в журнале, но не бросаем.
    {
        std::unique_lock run(host_->running, std::defer_lock);
        if (!run.try_lock_for(std::chrono::seconds(5))) {
            LOGE("VoxelWorld: фоновая задача идёт дольше 5 с — ждём её, "
                 "иначе она переживёт мир");
            run.lock();
        }
    }

    // Мир разрушают после планировщика — не опасно, задачи выйдут по
    // флагу, но порядок ошибочный, и о нём говорим вслух.
    if (!jobs::gJobs.running()) {
        const u32 left = host_->inFlight.load(std::memory_order_acquire);
        if (left > 0)
            LOGW("VoxelWorld разрушается при остановленном планировщике: "
                 "%u задач не выполнится никогда", left);
    }
}

// ============================================================
// Доступ к чанкам
// ============================================================

std::shared_ptr<Chunk> VoxelWorld::findChunk(i32 cx, i32 cz) const {
    auto lk = mapShared();
    auto it = chunks_.find(ChunkCoord{cx, cz});
    return it != chunks_.end() ? it->second : nullptr;
}

std::shared_ptr<Chunk> VoxelWorld::getChunk(i32 cx, i32 cz) {
    const ChunkCoord key{cx, cz};
    {
        auto lk = mapShared();
        auto it = chunks_.find(key);
        if (it != chunks_.end()) return it->second;
    }

    std::shared_ptr<Chunk> created;
    {
        auto lk = mapUnique();
        auto it = chunks_.find(key);
        if (it != chunks_.end()) return it->second;   // успели создать параллельно

        created = ChunkPool::take(chunkPool_);
        created->coord = { cx, 0, cz };
        created->requestedAt = dbg::now();
        chunks_[key] = created;
    }
    dbg::metrics().add(dbg::ChunksRequested, 1.f);
    enqueueGenerate(key);
    return created;
}

// ============================================================
// Постановка задач
// ============================================================

void VoxelWorld::enqueueGenerate(ChunkCoord coord) {
    auto chunk = findChunk(coord.x, coord.z);
    if (!chunk) return;

    auto* ctx = new JobCtx{ host_, this, std::move(chunk), coord, 0, 0 };
    host_->inFlight.fetch_add(1, std::memory_order_acq_rel);
    host_->genInFlight.fetch_add(1, std::memory_order_relaxed);
    jobs::gJobs.submit(&VoxelWorld::jobGenerate, ctx);
}

void VoxelWorld::enqueueMesh(ChunkCoord coord) {
    auto chunk = findChunk(coord.x, coord.z);
    if (!chunk) return;
    if (!chunk->generated.load(std::memory_order_acquire)) return;

    const u64 v = chunk->version.load(std::memory_order_acquire);
    // Номер заказа уезжает в задаче. Если пока она считает, меш
    // закажут заново, её результат устареет, и записывать его будет
    // нельзя — иначе старая задача затрёт состояние нового запроса.
    const u64 seq = chunk->meshSeq.fetch_add(1, std::memory_order_acq_rel) + 1;

    auto* ctx = new JobCtx{ host_, this, std::move(chunk), coord, v, seq };
    host_->inFlight.fetch_add(1, std::memory_order_acq_rel);
    host_->meshInFlight.fetch_add(1, std::memory_order_relaxed);
    jobs::gJobs.submit(&VoxelWorld::jobMesh, ctx);
}


// ============================================================
// Задача: генерация вокселей
// ============================================================

void VoxelWorld::jobGenerate(void* data) {
    std::unique_ptr<JobCtx> ctx(static_cast<JobCtx*>(data));

    // Счётчик задач — для окна отладки и для предупреждения о мире,
    // разрушенном после планировщика; конца работы деструктор ждёт по
    // JobHost::running. Счётчик лежит в JobHost, а не в менеджере:
    // снимать его мы будем уже после того, как менеджера может не быть.
    struct InFlight {
        std::atomic<u32>& n;
        std::atomic<u32>& kind;
        ~InFlight() {
            kind.fetch_sub(1, std::memory_order_relaxed);
            n.fetch_sub(1, std::memory_order_acq_rel);
        }
    } guard{ ctx->host->inFlight, ctx->host->genInFlight };

    // Менеджера может уже не быть: задача пролежала в очереди дольше,
    // чем прожил мир. Трогать mgr до этой проверки нельзя. Замок —
    // до проверки: с ним деструктор дождётся конца работы.
    std::shared_lock run(ctx->host->running);
    if (!ctx->host->alive.load(std::memory_order_acquire)) return;

    VoxelWorld* mgr = ctx->mgr;
    Chunk* c = ctx->chunk.get();

    if (c->removed.load(std::memory_order_acquire)) return;

    {
        // Пишем весь массив вокселей разом: черновые состояния наружу
        // не видны, читатели ждут на shared-замке.
        std::unique_lock lk(c->voxelMutex);
        {
            dbg::Scope gen(dbg::ChunkGenMs);
            // Черновик — до генерации, как бы источник ни писал: и
            // Chunk::setUnlocked попадает в сырые u16, а не в палитру
            // слоя по вокселю.
            c->draft();
            mgr->source_->generate(*c);
        }

        // Правки игрока — поверх рельефа, под тем же замком: чанк не
        // бывает виден без них ни одного кадра.
        //
        // Копия источника берётся под замком обратных вызовов и
        // зовётся уже без него: источник сам берёт свой замок, и
        // держать два чужих замка разом незачем.
        ChunkDeltaSource src;
        {
            std::lock_guard cl(mgr->callbackMtx_);
            src = mgr->deltaSource_;
        }
        if (src) src(ctx->coord, *c);

        // Черновик генерации — в слои с палитрой (VoxelLayers): дальше
        // чанк живёт в ~14 КБ, а не в 256.
        c->pack();
    }

    c->version.fetch_add(1, std::memory_order_release);
    c->generated.store(true, std::memory_order_release);
    if (c->requestedAt >= 0.0)
        dbg::metrics().add(dbg::ChunkGenLatencyMs, (f32)((dbg::now() - c->requestedAt) * 1000.0));

    // Соседи рисуют свои граничные грани по нашим вокселям — перестроим их.
    const i32 cx = ctx->coord.x, cz = ctx->coord.z;
    mgr->enqueueMesh(ctx->coord);
    mgr->enqueueMesh({ cx - 1, cz });
    mgr->enqueueMesh({ cx + 1, cz });
    mgr->enqueueMesh({ cx, cz - 1 });
    mgr->enqueueMesh({ cx, cz + 1 });
    // Сосед по диагонали читает наш угол (затенение, небо, толща воды).
    // Перестраиваем его, только если оба общих соседа по сторонам уже
    // есть: иначе угол перестроит появление того, кого ещё нет, — он
    // сосед по стороне и нам, и ему. Так подгрузка не мешит лишнего.
    auto generated = [&](i32 x, i32 z) {
        const std::shared_ptr<Chunk> n = mgr->findChunk(x, z);
        return n && n->generated.load(std::memory_order_acquire);
    };
    for (const i32 dz : { -1, 1 })
        for (const i32 dx : { -1, 1 })
            if (generated(cx + dx, cz) && generated(cx, cz + dz))
                mgr->enqueueMesh({ cx + dx, cz + dz });
}

// ============================================================
// Задача: построение мешей
// ============================================================

void VoxelWorld::jobMesh(void* data) {
    std::unique_ptr<JobCtx> ctx(static_cast<JobCtx*>(data));

    struct InFlight {
        std::atomic<u32>& n;
        std::atomic<u32>& kind;
        ~InFlight() {
            kind.fetch_sub(1, std::memory_order_relaxed);
            n.fetch_sub(1, std::memory_order_acq_rel);
        }
    } guard{ ctx->host->inFlight, ctx->host->meshInFlight };

    // Как и в jobGenerate: пока не убедились, что менеджер жив, его
    // указателя для нас не существует.
    std::shared_lock run(ctx->host->running);
    if (!ctx->host->alive.load(std::memory_order_acquire)) return;

    VoxelWorld* mgr = ctx->mgr;
    Chunk* c = ctx->chunk.get();

    if (c->removed.load(std::memory_order_acquire)) return;
    if (!c->generated.load(std::memory_order_acquire)) return;

    // Устаревшая задача: воксели успели измениться ещё раз, и уже
    // поставлена более свежая. Свежая версия победит и так, но лишний
    // проход меширования дорогой — выходим.
    //
    // То же самое по заказам на меширование: пока задача ждала своей
    // очереди, меш заказали заново. Считать дважды незачем.
    if (c->version.load(std::memory_order_acquire) != ctx->version ||
        c->meshSeq.load(std::memory_order_acquire) != ctx->meshSeq) {
        dbg::metrics().add(dbg::ChunkMeshStale, 1.f);
        return;
    }
    const f64 meshStart = dbg::now();

    const NeighborLease lease = mgr->gatherNeighbors(ctx->coord.x, ctx->coord.z);

    // Огонь мира и прочий свет не блоком у этого чанка — до замков
    // вокселей: у списка свой замок, и держать их вместе незачем.
    static thread_local std::vector<LightSeed> lightExtra;
    mgr->lightSourcesNear(ctx->coord, lightExtra);
    MeshLightIo light;
    light.extra = lightExtra;

    // Чтение вокселей своего чанка и соседей — под shared-замками.
    // Захват строго в порядке возрастания адреса, иначе две задачи
    // на соседних чанках могут встать в клинч.
    {
        std::array<const Chunk*, 9> locked{
            c, lease.nx.get(), lease.px.get(), lease.nz.get(), lease.pz.get(),
            lease.nxnz.get(), lease.pxnz.get(), lease.nxpz.get(), lease.pxpz.get()
        };
        std::sort(locked.begin(), locked.end());

        std::array<std::shared_lock<std::shared_mutex>, 9> guards;
        for (usize i = 0; i < locked.size(); ++i) {
            if (!locked[i]) continue;
            if (i > 0 && locked[i] == locked[i - 1]) continue;   // дублей нет, но на всякий случай
            guards[i] = std::shared_lock<std::shared_mutex>(locked[i]->voxelMutex);
        }

        const ChunkNeighbors nb = lease.view();

        // Временные квады живут в арене воркера: за кадр меширования
        // это десятки тысяч элементов, и отдавать их системному
        // аллокатору по одному переаллоцированию на чанк дорого.
        // Арена переиспользуется между чанками — см. ТЗ 3.2 о пулах
        // и std::pmr.
        static thread_local mem::Arena         meshArena{ 1u << 20 };
        static thread_local mem::ArenaResource meshRes{ meshArena };
        meshArena.reset();
        std::pmr::vector<Quad> quads{ &meshRes };

        // Растения и модели — те, что стоят при нынешних вокселях:
        // срубленное дерево, вскопанная из-под травы земля, вода на
        // месте цветка отсеиваются здесь, по тем же вокселям, что и меш.
        // До меша: свет у растений — из того же поля света, что у граней.
        static thread_local std::vector<FloraInstance> flora;
        static thread_local std::vector<CornerLight>   floraLight;
        flora.clear();
        mgr->source_->models(*c, nb, flora);
        // Сорванное (editFlora) не рисуется, что бы ни вернул источник.
        std::erase_if(flora, [](const FloraInstance& f) { return f.variant == FLORA_GONE; });
        light.flora = flora;
        light.floraLight = &floraLight;

        buildGreedyMesh(*c, nb, quads, &light);

        std::lock_guard mlk(c->meshMutex);

        // Последняя сверка перед записью — уже под замком меша.
        //
        // Пока мы считали, воксели могли измениться, а этот уровень —
        // быть заказан заново. И в том и в другом случае наш результат
        // относится к прошлому, и класть его нельзя: снаружи он
        // неотличим от свежего, а более новый запрос оказался бы
        // затёрт задачей, которая старше его.
        if (c->version.load(std::memory_order_acquire) != ctx->version ||
            c->meshSeq.load(std::memory_order_acquire) != ctx->meshSeq) {
            dbg::metrics().add(dbg::ChunkMeshStale, 1.f);
            return;
        }

        // Копия в обычный vector: меш переживает арену воркера.
        c->mesh.quads.assign(quads.begin(), quads.end());
        c->mesh.flora.assign(flora.begin(), flora.end());
        c->mesh.floraLight.assign(floraLight.begin(), floraLight.end());
        // Высоты поля света — вместе с мешем, после сверки: устаревшая
        // задача не затрёт свежие.
        c->lightSpan.store(light.seeds > 0 ? packLightSpan(light.yLo, light.yHi) : NO_LIGHT_SPAN,
                           std::memory_order_relaxed);
        c->mesh.revision = ctx->version;
        c->mesh.built    = true;
        c->mesh.ready.store(true, std::memory_order_release);
    }
    dbg::metrics().add(dbg::ChunkMeshMs, (f32)((dbg::now() - meshStart) * 1000.0));

    if (c->removed.load(std::memory_order_acquire)) return;

    // Тот же чанк мог уже попасть в очередь — не дублируем. Флаг на
    // самом чанке вместо перебора очереди: очередь читают и пишут
    // несколько рабочих потоков разом, и перебор под общим замком
    // дорожал вместе с её длиной.
    if (c->queuedForUpload.exchange(true, std::memory_order_acq_rel)) return;

    std::lock_guard lk(mgr->readyMtx_);
    mgr->meshesReady_.push_back(MeshReady{ ctx->chunk });
}

NeighborLease VoxelWorld::gatherNeighbors(i32 cx, i32 cz) const {
    NeighborLease lease;
    auto lk = mapShared();
    auto find = [&](i32 x, i32 z) -> std::shared_ptr<Chunk> {
        auto it = chunks_.find(ChunkCoord{x, z});
        if (it == chunks_.end()) return nullptr;
        // Сгенерированный сосед — иначе его воксели ещё нули, и грань
        // на стыке получится дырявой.
        if (!it->second->generated.load(std::memory_order_acquire)) return nullptr;
        return it->second;
    };
    lease.nx = find(cx - 1, cz);
    lease.px = find(cx + 1, cz);
    lease.nz = find(cx, cz - 1);
    lease.pz = find(cx, cz + 1);
    lease.nxnz = find(cx - 1, cz - 1);
    lease.pxnz = find(cx + 1, cz - 1);
    lease.nxpz = find(cx - 1, cz + 1);
    lease.pxpz = find(cx + 1, cz + 1);
    return lease;
}

std::vector<MeshReady> VoxelWorld::pollMeshesReady(usize maxCount) {
    std::vector<MeshReady> out;
    {
        std::lock_guard lk(readyMtx_);
        if (maxCount == 0 || meshesReady_.size() <= maxCount) {
            out.swap(meshesReady_);
        } else {
            // Берём с начала — то, что готово дольше всех. Хвост
            // остаётся до следующего кадра.
            out.assign(meshesReady_.begin(), meshesReady_.begin() + (long)maxCount);
            meshesReady_.erase(meshesReady_.begin(),
                               meshesReady_.begin() + (long)maxCount);
        }
        // Отметку снимаем ПОД ТЕМ ЖЕ ЗАМКОМ, что и изъятие из очереди.
        //
        // Снаружи между «вынули» и «сняли отметку» открывалось окно:
        // задача меширования, добравшаяся до конца ровно в нём, видела
        // отметку ещё поставленной, считала чанк уже стоящим в очереди
        // и выходила молча. Меш при этом построен, но в очередь не
        // попал — и на экране оставалась дыра ровно до тех пор, пока
        // тот же уровень не закажут заново.
        for (const auto& m : out)
            if (m.chunk)
                m.chunk->queuedForUpload.store(false,
                                                          std::memory_order_release);
    }
    return out;
}

void VoxelWorld::remeshAll(const glm::vec3& near) {
    std::vector<ChunkCoord> coords;
    {
        auto lk = mapShared();
        coords.reserve(chunks_.size());
        for (const auto& [coord, chunk] : chunks_)
            if (chunk && chunk->generated.load(std::memory_order_acquire)) coords.push_back(coord);
    }
    // Ближние — первыми: их видно, и новый меш нужен им раньше.
    auto dist2 = [&](const ChunkCoord& c) {
        const f32 dx = ((f32)c.x + 0.5f) * (f32)CHUNK_SIZE - near.x;
        const f32 dz = ((f32)c.z + 0.5f) * (f32)CHUNK_SIZE - near.z;
        return dx * dx + dz * dz;
    };
    std::sort(coords.begin(), coords.end(), [&](const ChunkCoord& a, const ChunkCoord& b) {
        const f32 da = dist2(a), db = dist2(b);
        return da != db ? da < db : (a.x != b.x ? a.x < b.x : a.z < b.z);
    });
    for (const ChunkCoord& c : coords) enqueueMesh(c);
}

void VoxelWorld::enqueueMeshAround(i32 wx, i32 wz, i32 reach) {
    for (i32 cz = (wz - reach) >> 5; cz <= (wz + reach) >> 5; ++cz)
        for (i32 cx = (wx - reach) >> 5; cx <= (wx + reach) >> 5; ++cx)
            enqueueMesh({ cx, cz });
}

namespace {

/// Порядок источников в списке: по клетке. Один список — одна запись,
/// и сравнение списков не зависит от того, в каком порядке их собрали.
bool seedBefore(const LightSeed& a, const LightSeed& b) {
    if (a.cell.x != b.cell.x) return a.cell.x < b.cell.x;
    if (a.cell.z != b.cell.z) return a.cell.z < b.cell.z;
    if (a.cell.y != b.cell.y) return a.cell.y < b.cell.y;
    if (a.level != b.level) return a.level < b.level;
    return a.color < b.color;
}

} // namespace

bool VoxelWorld::setLightSources(std::vector<LightSeed> seeds) {
    std::erase_if(seeds, [](const LightSeed& s) { return s.level == 0; });
    std::sort(seeds.begin(), seeds.end(), seedBefore);
    // Что появилось и что ушло — сравнением двух упорядоченных списков:
    // перемешивать стоит только вокруг них.
    std::vector<LightSeed> changed;
    {
        std::lock_guard lk(lightMtx_);
        if (seeds == lightSources_) return false;
        std::set_symmetric_difference(lightSources_.begin(), lightSources_.end(),
                                      seeds.begin(), seeds.end(),
                                      std::back_inserter(changed), seedBefore);
        lightSources_.swap(seeds);
    }
    if (!meshLight()) return true;
    // Чанки — без повторов: пожар меняет десятки пятен разом, и почти
    // все они задевают одни и те же чанки.
    std::vector<ChunkCoord> touched;
    for (const LightSeed& s : changed)
        for (i32 cz = (s.cell.z - LIGHT_MARGIN) >> 5; cz <= (s.cell.z + LIGHT_MARGIN) >> 5; ++cz)
            for (i32 cx = (s.cell.x - LIGHT_MARGIN) >> 5; cx <= (s.cell.x + LIGHT_MARGIN) >> 5; ++cx)
                if (std::find(touched.begin(), touched.end(), ChunkCoord{ cx, cz }) == touched.end())
                    touched.push_back({ cx, cz });
    for (const ChunkCoord& c : touched) enqueueMesh(c);
    return true;
}

void VoxelWorld::lightSourcesNear(ChunkCoord coord, std::vector<LightSeed>& out) const {
    out.clear();
    const i32 x0 = coord.x * CHUNK_SIZE - LIGHT_MARGIN, x1 = (coord.x + 1) * CHUNK_SIZE + LIGHT_MARGIN;
    const i32 z0 = coord.z * CHUNK_SIZE - LIGHT_MARGIN, z1 = (coord.z + 1) * CHUNK_SIZE + LIGHT_MARGIN;
    std::lock_guard lk(lightMtx_);
    for (const LightSeed& s : lightSources_)
        if (s.cell.x >= x0 && s.cell.x < x1 && s.cell.z >= z0 && s.cell.z < z1) out.push_back(s);
}

void VoxelWorld::requeueMesh(const std::shared_ptr<Chunk>& chunk) {
    if (!chunk) return;
    if (chunk->removed.load(std::memory_order_acquire)) return;
    {
        std::lock_guard lk(chunk->meshMutex);
        if (!chunk->mesh.built) {
            enqueueMesh({ chunk->coord.x, chunk->coord.z });
            return;
        }
    }
    // Тот же отбой дубликатов, что и в jobMesh: пока меш ездил в
    // рендер и обратно, задача меширования могла поставить его
    // заново, и второй записи в очереди быть не должно.
    if (chunk->queuedForUpload.exchange(true, std::memory_order_acq_rel)) return;

    std::lock_guard lk(readyMtx_);
    meshesReady_.push_back(MeshReady{ chunk });
}

// ============================================================
// Потоковая загрузка вокруг игрока
// ============================================================

void VoxelWorld::update(std::span<const glm::vec3> centers) {
    if (centers.empty()) return;
    if (!cameraKnown_.load(std::memory_order_acquire)) {
        cameraX_.store(centers[0].x, std::memory_order_relaxed);
        cameraY_.store(centers[0].y, std::memory_order_relaxed);
        cameraZ_.store(centers[0].z, std::memory_order_relaxed);
    }

    rebuildStreamOrder();

    // Чанки заводятся по бюджету на кадр и строго от ближнего к
    // дальнему.
    //
    // Раньше здесь заводились ВСЕ недостающие чанки круга разом, в
    // порядке растрового обхода квадрата. На старте и после любого
    // заметного перемещения это два десятка мегабайт свежей памяти в
    // одном кадре: чанк — четверть мегабайта вокселей, и каждую
    // страницу ядро обнуляет при первом касании. Замер на хосте:
    // двести чанков, созданных и удержанных, — шестнадцать с
    // половиной миллисекунд, и ровно столько же показывал провал
    // world.update в долгой сессии (см. tools/soak). На телефоне
    // память медленнее.
    //
    // Порядок важен не меньше бюджета: под бюджетом растровый обход
    // заводил бы сперва угол квадрата, а чанк под ногами игрока —
    // последним. Обход идёт по возрастанию расстояния, поэтому мир
    // нарастает вокруг игрока, а не от угла.
    //
    // Точек несколько — обход по кольцам общий: сперва ближнее кольцо
    // у всех, потом следующее, и никто не ждёт, пока вокруг другого
    // достроится весь круг.
    //
    // И не сверх потолка памяти: круг одного участника в него влезает
    // (streamRadius), а несколько кругов вместе могут и не влезть —
    // тогда дальние края ждут, пока ближнее не освободит место, а не
    // заводятся, чтобы через две секунды уйти по потолку.
    const usize cap = chunkCapacity();
    u32 created = 0;
    bool full = false;
    for (const auto& off : streamOrder_) {
        if (created >= MAX_NEW_CHUNKS_PER_UPDATE || full) break;   // остальные — в следующем кадре
        for (const glm::vec3& at : centers) {
            const ChunkCoord c{ (i32)std::floor(at.x / (f32)CHUNK_SIZE) + off.dx,
                                (i32)std::floor(at.z / (f32)CHUNK_SIZE) + off.dz };
            {
                auto lk = mapShared();
                if (chunks_.count(c)) continue;
                full = chunks_.size() >= cap;
            }
            if (created >= MAX_NEW_CHUNKS_PER_UPDATE || full) break;
            getChunk(c.x, c.z);
            ++created;
        }
    }
    capped_ = full;

    // Фоновая подготовка источника: у Galdhold — плитки гидросети,
    // заказанные заранее, пока до их чанков ещё сотни блоков.
    static thread_local std::vector<std::function<void()>> tasks;
    tasks.clear();
    for (const glm::vec3& at : centers) source_->prefetch(at, streamRadius(), tasks);
    for (auto& fn : tasks) {
        auto* ctx = new TaskJob{ host_, std::move(fn) };
        host_->inFlight.fetch_add(1, std::memory_order_acq_rel);
        jobs::gJobs.submit(&VoxelWorld::jobTask, ctx);
    }
    tasks.clear();
}

void VoxelWorld::jobTask(void* data) {
    std::unique_ptr<TaskJob> ctx(static_cast<TaskJob*>(data));
    struct InFlight {
        std::atomic<u32>& n;
        ~InFlight() { n.fetch_sub(1, std::memory_order_acq_rel); }
    } guard{ ctx->host->inFlight };

    // Как и у остальных задач: мира могло уже не стать, а с ним и
    // источника, которому задача принадлежит.
    std::shared_lock run(ctx->host->running);
    if (!ctx->host->alive.load(std::memory_order_acquire)) return;
    ctx->fn();
}

void VoxelWorld::regenerateLoaded() {
    std::vector<ChunkCoord> coords;
    {
        auto lk = mapShared();
        coords.reserve(chunks_.size());
        for (const auto& [key, _] : chunks_) coords.push_back(key);
    }
    for (const ChunkCoord& c : coords) enqueueGenerate(c);
}

usize VoxelWorld::circleChunks(i32 r) {
    if (r < 0) return 0;
    usize n = 0;
    for (i32 dz = -r; dz <= r; ++dz) {
        // Строка круга на высоте dz: |dx| <= floor(sqrt(r² − dz²)).
        i32 w = (i32)std::sqrt((f64)(r * r - dz * dz));
        while ((w + 1) * (w + 1) + dz * dz <= r * r) ++w;
        while (w > 0 && w * w + dz * dz > r * r) --w;
        n += (usize)(2 * w + 1);
    }
    return n;
}

usize VoxelWorld::residentBytes() const {
    usize n = 0;
    auto lk = mapShared();
    for (const auto& [coord, chunk] : chunks_)
        n += sizeof(Chunk) + chunk->residentVoxelBytes.load(std::memory_order_relaxed);
    return n;
}

i32 VoxelWorld::radiusForCapacity(usize capacity) {
    i32 r = 1;
    while (r < 1024 && circleChunks(r + 1 + UNLOAD_MARGIN) <= capacity) ++r;
    return r;
}

RangeVerdict rangeVerdict(const RangeProbe& p, i32 floor, i32 ceil, i32 farCeil) {
    RangeVerdict v;
    farCeil = std::max(farCeil, ceil);
    i32 memRange = 0;   // по памяти до farCeil; 0 — не знаем
    // ---- Память: воксели и меш каждого чанка круга с гистерезисом ----
    f64 allowance = -1.0;
    if (p.availBytes > 0) allowance = (f64)p.availBytes * RANGE_SHARE_AVAIL;
    if (p.totalBytes > 0) {
        const f64 t = (f64)p.totalBytes * RANGE_SHARE_TOTAL;
        allowance = allowance < 0.0 ? t : std::min(allowance, t);
    }
    if (allowance > 0.0) {
        // Меш не измерен — по MESH_BYTES_UNMEASURED: столько же, сколько
        // закладывали, пока воксели лежали сырыми.
        const f64 perChunk = (f64)VoxelWorld::CHUNK_BYTES +
                             (p.meshBytes >= 0.0 ? p.meshBytes : (f64)VoxelWorld::MESH_BYTES_UNMEASURED);
        i32 r = 0;
        while (r < farCeil &&
               (f64)VoxelWorld::circleChunks(r + 1 + VoxelWorld::UNLOAD_MARGIN) * perChunk <= allowance)
            ++r;
        memRange = std::max(r, 1);
        v.byMemory = std::min(memRange, ceil);
    }
    // ---- Подгрузка: весь круг за RANGE_FILL_SEC всеми потоками ----
    if (p.chunkMs > 0.0) {
        const f64 budgetMs = RANGE_FILL_SEC * 1000.0 * (f64)std::max(1u, p.workers);
        i32 r = 0;
        while (r < ceil && (f64)VoxelWorld::circleChunks(r + 1) * p.chunkMs <= budgetMs) ++r;
        v.byLoad = std::max(r, 1);
    }
    i32 lim = ceil;
    if (v.byMemory > 0) lim = std::min(lim, v.byMemory);
    if (v.byLoad > 0)   lim = std::min(lim, v.byLoad);
    if (v.byMemory == 0 && v.byLoad == 0) lim = floor;
    v.limit = std::clamp(lim, floor, ceil);
    // Потолок мира — ровно под круг предела с гистерезисом, но не
    // ниже прежнего: и до замера мир жил под ним.
    v.worldBudget = std::max(VoxelWorld::DEFAULT_MEMORY_BUDGET,
                             VoxelWorld::circleChunks(v.limit + VoxelWorld::UNLOAD_MARGIN) *
                                 VoxelWorld::CHUNK_BYTES);
    // Без предела подгрузки, но не памяти: круг — сколько держит
    // память, а медленную подгрузку игрок принял сам. Память
    // неизвестна — дальше обычного предела не обещаем ничего.
    v.farLimit  = memRange > 0 ? std::clamp(memRange, v.limit, farCeil) : v.limit;
    v.farBudget = std::max(v.worldBudget,
                           VoxelWorld::circleChunks(v.farLimit + VoxelWorld::UNLOAD_MARGIN) *
                               VoxelWorld::CHUNK_BYTES);
    return v;
}

void VoxelWorld::rebuildStreamOrder() {
    const i32 vd = streamRadius();
    if (streamOrderFor_ == vd) return;
    streamOrderFor_ = vd;
    streamOrder_.clear();
    streamOrder_.reserve((usize)(2 * vd + 1) * (usize)(2 * vd + 1));
    for (i32 dz = -vd; dz <= vd; ++dz)
        for (i32 dx = -vd; dx <= vd; ++dx) {
            const i32 d2 = dx * dx + dz * dz;
            if (d2 > vd * vd) continue;
            streamOrder_.push_back({ dx, dz, d2 });
        }
    std::sort(streamOrder_.begin(), streamOrder_.end(),
              [](const StreamOffset& a, const StreamOffset& b) {
                  return a.distSq < b.distSq;
              });
}

/// Квадрат расстояния в чанках до ближайшей из точек.
static i64 nearestChunkDist2(const ChunkCoord& coord, std::span<const glm::vec3> centers) {
    i64 best = std::numeric_limits<i64>::max();
    for (const glm::vec3& at : centers) {
        const i64 dx = coord.x - (i32)std::floor(at.x / (f32)CHUNK_SIZE);
        const i64 dz = coord.z - (i32)std::floor(at.z / (f32)CHUNK_SIZE);
        best = std::min(best, dx * dx + dz * dz);
    }
    return best;
}

std::vector<ChunkCoord> VoxelWorld::collectUnloadCandidates(std::span<const glm::vec3> centers,
                                                             i32 radiusChunks) {
    std::vector<ChunkCoord> out;
    // Гистерезис, чтобы чанки не мигали на границе круга.
    const i64 R = radiusChunks >= 0 ? radiusChunks : streamRadius() + UNLOAD_MARGIN;

    auto lk = mapShared();
    for (auto& [coord, chunk] : chunks_)
        if (nearestChunkDist2(coord, centers) > R * R) out.push_back(coord);
    return out;
}

std::vector<ChunkCoord> VoxelWorld::collectOverBudget(
    std::span<const glm::vec3> centers) const
{
    std::vector<ChunkCoord> out;
    const usize cap = chunkCapacity();

    // Кандидаты собираем вместе с расстоянием: выгонять надо самых
    // дальних, а не первых попавшихся в хэш-таблице.
    struct Far { ChunkCoord coord; i64 d2; };
    std::vector<Far> far;
    {
        auto lk = mapShared();
        if (chunks_.size() <= cap) return out;
        far.reserve(chunks_.size());
        for (const auto& [coord, chunk] : chunks_)
            far.push_back({ coord, nearestChunkDist2(coord, centers) });
    }

    const usize excess = far.size() - cap;
    // Нужны только `excess` самых дальних — полная сортировка всей
    // карты ради них не нужна.
    std::nth_element(far.begin(), far.begin() + (long)excess, far.end(),
                     [](const Far& a, const Far& b) { return a.d2 > b.d2; });
    out.reserve(excess);
    for (usize i = 0; i < excess; ++i) out.push_back(far[i].coord);
    return out;
}

void VoxelWorld::removeChunks(const std::vector<ChunkCoord>& coords) {
    std::vector<std::shared_ptr<Chunk>> doomed;
    doomed.reserve(coords.size());
    {
        auto lk = mapUnique();
        for (const auto& c : coords) {
            auto it = chunks_.find(c);
            if (it == chunks_.end()) continue;
            it->second->removed.store(true, std::memory_order_release);
            doomed.push_back(std::move(it->second));
            chunks_.erase(it);
        }
    }
    if (!doomed.empty()) dbg::metrics().add(dbg::ChunksUnloaded, (f32)doomed.size());
    {
        // Задача меширования могла успеть положить чанк в очередь выгрузки.
        std::lock_guard lk3(readyMtx_);
        meshesReady_.erase(
            std::remove_if(meshesReady_.begin(), meshesReady_.end(),
                           [](const MeshReady& m) {
                               if (!m.chunk) return true;
                               if (!m.chunk->removed.load(std::memory_order_acquire))
                                   return false;
                               // Очередь его больше не держит — флаг
                               // не должен утверждать обратное.
                               m.chunk->queuedForUpload.store(
                                   false, std::memory_order_release);
                               return true;
                           }),
            meshesReady_.end());
    }
    // doomed освобождается здесь: если задача ещё держит чанк,
    // память проживёт ровно до её завершения.
}

// ============================================================
// Изменение вокселей
// ============================================================

void VoxelWorld::fellRange(i32 wx, i32 wy, i32 wz, i32& y0, i32& y1) const {
    y0 = y1 = wy;
    const u16 b = getVoxel(wx, wy, wz);
    if (!blocks().get(b).fellsWhole) return;
    while (y1 + 1 < CHUNK_SIZE_Y && getVoxel(wx, y1 + 1, wz) == b) ++y1;
    while (y0 - 1 >= 0 && getVoxel(wx, y0 - 1, wz) == b) --y0;
}

u32 VoxelWorld::setVoxel(i32 wx, i32 wy, i32 wz, u16 block) {
    // Ствол падает целиком: столб того же блока вверх и вниз.
    i32 y0 = wy, y1 = wy;
    fellRange(wx, wy, wz, y0, y1);
    const u16 was = getVoxel(wx, wy, wz);
    const u16 old = setOneVoxel(wx, wy, wz, block);
    if (old == UNKNOWN) return 0;
    u32 changed = 1;
    if (block == was) return changed;
    for (i32 y = y0; y <= y1; ++y) {
        if (y == wy) continue;
        setOneVoxel(wx, y, wz, AIR);
        ++changed;
    }
    return changed;
}

u16 VoxelWorld::setOneVoxel(i32 wx, i32 wy, i32 wz, u16 block) {
    if (wy < 0 || wy >= CHUNK_SIZE_Y) return UNKNOWN;

    const i32 cx = wx >> 5;
    const i32 cz = wz >> 5;
    auto c = getChunk(cx, cz);
    if (!c) return UNKNOWN;

    // Прежний блок известен, только если чанк уже построен: в пустой
    // заготовке лежит воздух, а не то, что сгенерирует мир.
    const bool known = c->generated.load(std::memory_order_acquire);
    u16 old = c->set(wx - (cx << 5), wy, wz - (cz << 5), block);
    if (!known) old = UNKNOWN;

    {
        std::lock_guard lk(callbackMtx_);
        if (blockModifyCb_) blockModifyCb_(wx, wy, wz, block, old);
    }

    // Свет светильников (ROADMAP 3.5.10): поставленный или сломанный
    // светильник и правка там, куда свет доходит, сдвигают свет на
    // LIGHT_MARGIN блоков вокруг — сетки всех чанков, что их видят,
    // заново. Свет дальше каймы не уходит, а до чанка без источников
    // в поле не доходит вовсе, а выше и ниже поля — не меняет его
    // (Chunk::lightSpan).
    const BlockRegistry& reg = blocks();
    const bool lamp = blockLight(reg.get(block)) > 0 ||
                      (old != UNKNOWN && blockLight(reg.get(old)) > 0);
    if (meshLight() && (lamp || c->lightNearY(wy))) {
        enqueueMeshAround(wx, wz, LIGHT_MARGIN);
        return old;
    }

    // Перестраиваем свой чанк и соседей: изменение на границе меняет
    // видимость граней у соседа.
    // Каждый чанк перестраивается в СВОЁМ текущем уровне, и уровень
    // выбирается здесь, а не в воркере.
    enqueueMesh({cx, cz});
    const i32 lx = wx - (cx << 5);
    const i32 lz = wz - (cz << 5);
    if (lx == 0)              enqueueMesh({cx - 1, cz});
    if (lx == CHUNK_SIZE - 1) enqueueMesh({cx + 1, cz});
    if (lz == 0)              enqueueMesh({cx, cz - 1});
    if (lz == CHUNK_SIZE - 1) enqueueMesh({cx, cz + 1});
    // Угловая колонка — и у соседа по диагонали.
    if ((lx == 0 || lx == CHUNK_SIZE - 1) && (lz == 0 || lz == CHUNK_SIZE - 1))
        enqueueMesh({ lx == 0 ? cx - 1 : cx + 1, lz == 0 ? cz - 1 : cz + 1 });
    return old;
}

bool VoxelWorld::setFloraVariant(i32 wx, i32 y, i32 wz, FloraKind kind, u8 variant, u8& old) {
    if (y < 0 || y >= CHUNK_SIZE_Y) return false;
    const i32 cx = wx >> 5, cz = wz >> 5;
    const std::shared_ptr<Chunk> c = findChunk(cx, cz);
    if (!c || !c->generated.load(std::memory_order_acquire)) return false;
    const u8 lx = (u8)(wx - (cx << 5)), lz = (u8)(wz - (cz << 5));
    bool found = false;
    {
        // Список растений читают задачи меширования — под тем же
        // замком, что и воксели.
        std::unique_lock lk(c->voxelMutex);
        for (FloraInstance& f : c->flora) {
            if (f.lx != lx || f.lz != lz || f.y != (i16)y || f.kind != kind) continue;
            old = f.variant;
            f.variant = variant;
            found = true;
            break;
        }
    }
    if (!found) return false;
    if (old != variant) {
        c->version.fetch_add(1, std::memory_order_release);
        enqueueMesh({ cx, cz });
    }
    return true;
}

bool VoxelWorld::editFlora(i32 wx, i32 y, i32 wz, FloraKind kind, u8 variant, f64 hold, u8* old) {
    u8 was = 0;
    if (!setFloraVariant(wx, y, wz, kind, variant, was)) return false;
    if (old) *old = was;
    if (was == variant) return true;
    bool kept = true;
    {
        std::lock_guard lk(callbackMtx_);
        if (floraModifyCb_) kept = floraModifyCb_(wx, y, wz, kind, variant, was, hold);
    }
    if (!kept) {
        u8 now = 0;
        setFloraVariant(wx, y, wz, kind, was, now);
        return false;
    }
    return true;
}

bool VoxelWorld::restoreFlora(i32 wx, i32 y, i32 wz, FloraKind kind, u8 variant) {
    u8 was = 0;
    return setFloraVariant(wx, y, wz, kind, variant, was);
}

bool VoxelWorld::floraOf(ChunkCoord coord, std::vector<FloraInstance>& out) const {
    out.clear();
    return forEachFlora(coord, [&](const FloraInstance& f) { out.push_back(f); });
}

// ============================================================
// Курсор чтения вокселей: см. VoxelReader в заголовке.
// ============================================================
namespace {
/// Курсоры этого потока, держащие замок вокселей: голова списка.
thread_local VoxelReader* tHeldReaders = nullptr;
} // namespace

void VoxelReader::release() {
    if (heldHead_) {
        if (heldPrev_) heldPrev_->heldNext_ = heldNext_;
        else           *heldHead_ = heldNext_;
        if (heldNext_) heldNext_->heldPrev_ = heldPrev_;
        heldHead_ = nullptr;
        heldPrev_ = heldNext_ = nullptr;
    }
    lk_ = std::shared_lock<std::shared_mutex>{};
    chunk_.reset();
    haveChunk_ = false;
    valid_ = false;
}

void VoxelReader::releaseThread() {
    while (tHeldReaders) tHeldReaders->release();
}

u32 VoxelReader::heldOnThread() {
    u32 n = 0;
    for (const VoxelReader* r = tHeldReaders; r; r = r->heldNext_) ++n;
    return n;
}

void VoxelReader::reopen(i32 cx, i32 cz) {
    // Старый замок отпускаем первым: держать два чанка разом незачем,
    // а лишний удерживаемый замок откладывал бы правки блоков.
    release();
    cx_ = cx; cz_ = cz;
    valid_ = true;

    // Поиск берёт замок карты и тем отпускает другие курсоры потока.
    chunk_ = mgr_->findChunk(cx, cz);
    if (!chunk_) return;
    if (!chunk_->generated.load(std::memory_order_acquire)) { chunk_.reset(); return; }
    lk_ = std::shared_lock<std::shared_mutex>(chunk_->voxelMutex);
    haveChunk_ = true;

    heldHead_ = &tHeldReaders;
    heldNext_ = tHeldReaders;
    if (heldNext_) heldNext_->heldPrev_ = this;
    tHeldReaders = this;
}

u16 VoxelReader::at(i32 wx, i32 wy, i32 wz) {
    // Те же правила краёв, что у VoxelWorld::getVoxel: выше мира
    // воздух, ниже — дно, незагруженное считается твёрдым.
    if (wy >= CHUNK_SIZE_Y) return AIR;
    if (wy < 0) return mgr_->boundaryBlock();

    const i32 cx = wx >> 5, cz = wz >> 5;
    if (!valid_ || cx != cx_ || cz != cz_) reopen(cx, cz);
    if (!haveChunk_) return mgr_->boundaryBlock();

    const i32 lx = wx & 31, lz = wz & 31;
    return chunk_->atIndex(chunkIndex(lx, wy, lz));
}

bool VoxelReader::isSolid(i32 wx, i32 wy, i32 wz) {
    return blocks().isSolid(at(wx, wy, wz));
}

i32 VoxelReader::surfaceAt(i32 wx, i32 wz) {
    const i32 cx = wx >> 5, cz = wz >> 5;
    if (!valid_ || cx != cx_ || cz != cz_) reopen(cx, cz);
    // Чанка ещё нет — считаем как раньше. Это честный запасной путь,
    // а не приблизительный: генератор и есть источник этого числа.
    if (!haveChunk_) return mgr_->source().surfaceHeight(wx, wz);
    const i32 lx = wx & 31, lz = wz & 31;
    return (i32)chunk_->surfaceY[(usize)lx * CHUNK_SIZE + lz];
}

u16 VoxelWorld::getVoxel(i32 wx, i32 wy, i32 wz) const {
    // Выше мира — воздух, это правда. А вот ниже мира воздуха нет: там
    // дно. Раньше и туда отвечали воздухом, и провалившийся сквозь пол
    // падал без конца — ни вернуться, ни на что-то опереться.
    if (wy >= CHUNK_SIZE_Y) return AIR;
    if (wy < 0) return boundary_;

    const i32 cx = wx >> 5, cz = wz >> 5;

    // Замок карты чанков держим до конца чтения. Раньше здесь
    // копировался shared_ptr — чтобы отпустить замок пораньше, — но
    // это два атомарных изменения счётчика на каждый воксель, а
    // поиском пути и физикой их запрашивают тысячами за кадр. Пока
    // замок наш, чанк из карты никуда не денется и без счётчика.
    //
    // Порядок замков — «карта → воксели». Обратный дал бы курсор,
    // держащий замок вокселей, но захват карты отпускает курсоры
    // потока (mapShared).
    auto lk = mapShared();
    auto it = chunks_.find(ChunkCoord{cx, cz});
    // Чанка ещё нет — что там, неизвестно. Отвечать воздухом нельзя:
    // всё, что опирается на мир, шагнёт в пустоту.
    if (it == chunks_.end()) return boundary_;
    const Chunk* c = it->second.get();

    // Чанк попадает в карту сразу, а генерируется потом, в фоне. До
    // конца генерации его воксели — нули, то есть воздух. Именно из-за
    // этого игрок проваливался сквозь мир на старте: под ним ещё ничего
    // не было сгенерировано, а мир отвечал «здесь пусто».
    if (!c->generated.load(std::memory_order_acquire)) return boundary_;

    std::shared_lock vlk(c->voxelMutex);
    return c->at(wx - (cx << 5), wy, wz - (cz << 5));
}

bool VoxelWorld::isReadyAt(i32 wx, i32 wz) const {
    const i32 cx = wx >> 5, cz = wz >> 5;
    auto lk = mapShared();
    auto it = chunks_.find(ChunkCoord{cx, cz});
    if (it == chunks_.end()) return false;
    return it->second->generated.load(std::memory_order_acquire);
}

bool VoxelWorld::isReadyAround(f32 x, f32 z, f32 r) const {
    const i32 x0 = (i32)std::floor(x - r) >> 5, x1 = (i32)std::floor(x + r) >> 5;
    const i32 z0 = (i32)std::floor(z - r) >> 5, z1 = (i32)std::floor(z + r) >> 5;
    auto lk = mapShared();
    for (i32 cz = z0; cz <= z1; ++cz)
        for (i32 cx = x0; cx <= x1; ++cx) {
            auto it = chunks_.find(ChunkCoord{ cx, cz });
            if (it == chunks_.end() || !it->second->generated.load(std::memory_order_acquire))
                return false;
        }
    return true;
}

VoxelWorld::QueueStats VoxelWorld::queueStats() const {
    QueueStats q;
    q.generating = host_->genInFlight.load(std::memory_order_relaxed);
    q.meshing    = host_->meshInFlight.load(std::memory_order_relaxed);
    {
        auto lk = mapShared();
        q.loaded = (u32)chunks_.size();
        for (const auto& [_, c] : chunks_)
            if (c->generated.load(std::memory_order_relaxed)) ++q.generated;
    }
    {
        std::lock_guard lk(readyMtx_);
        q.readyMeshes = (u32)meshesReady_.size();
    }
    return q;
}

usize VoxelWorld::loadedChunks() const {
    auto lk = mapShared();
    return chunks_.size();
}

std::vector<ChunkCoord> VoxelWorld::loadedCoords() const {
    auto lk = mapShared();
    std::vector<ChunkCoord> out;
    out.reserve(chunks_.size());
    for (const auto& kv : chunks_) out.push_back(kv.first);
    return out;
}

} // namespace world
