/**
 * @file chunk_renderer.cpp
 * @brief Рендер: меширование чанков, отсечение, инстансинг, камера.
 */
#include "chunk_renderer.h"
#include "../core/debug_metrics.h"
#include "../core/log.h"
#include <algorithm>
#include <cstring>
#include <atomic>
#include <memory>
#include <mutex>
#include <vector>

namespace render {

bool ChunkRenderer::init(VkDevice dev, VkPhysicalDevice phys) {
    dev_ = dev; phys_ = phys;
    staging_.init(dev, phys);
    scratchVerts_.reserve(65536);
    scratchIndices_.reserve(98304);
    scratchQuads_.reserve(16384);
    return true;
}

void ChunkRenderer::shutdown() {
    for (auto& [_, m] : meshes_) {
        auto& g = m.mesh;
        if (g.valid) { g.vb.destroy(); g.ib.destroy(); }
        g.lb.destroy();
    }
    meshes_.clear();
    sharedIndices_.destroy();
    sharedIndicesReady_ = false;
    zeroLight_.destroy();

    // Здесь уже всё дождались: устройство простаивает.
    for (auto& r : retired_) {
        vkDestroyBuffer(r.h.dev, r.h.buf, nullptr);
        vkFreeMemory(r.h.dev, r.h.mem, nullptr);
    }
    retired_.clear();
    staging_.destroy();
}

void ChunkRenderer::retire(vk::Buffer& b) {
    auto h = b.release();
    if (h.buf != VK_NULL_HANDLE) retired_.push_back({ frameNo_, h });
}

void ChunkRenderer::collectRetired() {
    // Столько кадров GPU может держать в работе; плюс один про запас.
    const u64 keep = (u64)vk::Context::MAX_FRAMES + 1;
    usize w = 0;
    for (usize i = 0; i < retired_.size(); ++i) {
        if (frameNo_ < retired_[i].frame + keep) {
            retired_[w++] = retired_[i];
            continue;
        }
        vkDestroyBuffer(retired_[i].h.dev, retired_[i].h.buf, nullptr);
        vkFreeMemory(retired_[i].h.dev, retired_[i].h.mem, nullptr);
    }
    retired_.resize(w);
}

bool ChunkRenderer::ensureSharedIndices(VkCommandBuffer cmd) {
    if (sharedIndicesReady_) return true;
    const u64 bytes = (u64)SHARED_QUADS * 6 * sizeof(u16);
    if (!sharedIndices_.create(dev_, phys_, bytes, vk::BufferUsage::Index, false)) return false;
    auto* st = staging_.acquire(bytes);
    if (!st) { sharedIndices_.destroy(); return false; }
    std::vector<u16> idx((usize)SHARED_QUADS * 6);
    for (u32 q = 0; q < SHARED_QUADS; ++q)
        for (u32 k = 0; k < 6; ++k) idx[(usize)q * 6 + k] = (u16)(q * 4 + QUAD_INDEX_PATTERN[k]);
    std::memcpy(st->mapped, idx.data(), bytes);
    // Тем же пакетом, что и первые меши: барьер передачи в конце пакета
    // (vk::Context::endTransferBatch) открывает индексы для отрисовки.
    VkBufferCopy c{0, 0, bytes};
    vkCmdCopyBuffer(cmd, st->buffer, sharedIndices_.handle(), 1, &c);
    pendingStaging_.push_back(st);
    sharedIndicesReady_ = true;
    return true;
}

bool ChunkRenderer::ensureZeroLight(VkCommandBuffer cmd, u64 bytes) {
    if (zeroLight_.handle() != VK_NULL_HANDLE && zeroLight_.size() >= bytes) return true;
    // С запасом: буфер растёт редко, по самому большому мешу без света.
    u64 cap = std::max<u64>(bytes + bytes / 2, 256u * 1024u);
    if (zeroLight_.handle() != VK_NULL_HANDLE) cap = std::max(cap, zeroLight_.size() * 2);
    // Сначала новый, потом отставка прежнего: не выйдет создать — меши
    // без света рисуются со старым, а не с пустым.
    vk::Buffer grown;
    if (!grown.create(dev_, phys_, cap, vk::BufferUsage::Vertex, false)) return false;
    retire(zeroLight_);
    zeroLight_ = grown;
    vkCmdFillBuffer(cmd, zeroLight_.handle(), 0, VK_WHOLE_SIZE, 0u);
    return true;
}

void ChunkRenderer::bindIndices(VkCommandBuffer cmd, const GpuMesh& m) const {
    if (m.sharedIndices) vkCmdBindIndexBuffer(cmd, sharedIndices_.handle(), 0, VK_INDEX_TYPE_UINT16);
    else                 vkCmdBindIndexBuffer(cmd, m.ib.handle(), 0, m.indexType);
}

void ChunkRenderer::forgetChunk(world::ChunkCoord c) {
    auto it = meshes_.find(c);
    if (it == meshes_.end()) return;
    // Чанк выгружается посреди кадра, а его буферы могут быть заняты
    // в ещё не показанных кадрах: уничтожение откладываем.
    {
        auto& g = it->second.mesh;
        if (g.valid) { retire(g.vb); retire(g.ib); }
        retire(g.lb);
    }
    meshes_.erase(it);
}

// ============================================================
// Загрузка меша чанка в открытый пакет передачи.
// ============================================================
ChunkRenderer::Upload ChunkRenderer::uploadMesh(vk::Context& ctx,
                                                VkCommandBuffer cmd,
                                                ChunkGpu& gpu,
                                                world::Chunk& chunk)
{
    auto& gm = gpu.mesh;

    // Числа нового меша — в свои переменные, а в gm — только вместе с
    // uploaded, когда загрузка удалась. Сорвись она на нехватке памяти
    // (общие индексы, буфер нулей, staging), рисуется прежний меш — и
    // в тень тоже, — и с новым числом непрозрачных индексов он читал
    // бы за своим буфером.
    u32 opaque = 0;
    glm::vec3 blendCenter{ 0.f };
    u64 revision = 0;

    // Вершины строим прямо из хранимых квадов, под замком меша.
    // Копия всего списка, которая была здесь раньше, ничего не давала:
    // замок всё равно нужен, а сотня килобайт на чанк переливалась
    // туда-обратно каждый кадр загрузки.
    {
        std::lock_guard lk(chunk.meshMutex);
        if (!chunk.mesh.built) return Upload::Nothing;
        buildChunkVertices(chunk, chunk.mesh.quads,
                           scratchVerts_, scratchIndices_, opaque,
                           &blendCenter, &scratchLight_, &scratchLit_);
        // По каким вокселям построено то, что сейчас поедет в
        // видеопамять: по этому номеру видно, что лежащий меш устарел
        // после правки блоков.
        revision = chunk.mesh.revision;
        // Растения едут вместе с мешем: список построен по тем же
        // вокселям. Копия, а не перенос: если выгрузка сорвётся и чанк
        // встанет в очередь заново, список у чанка должен остаться.
        // Отпускается он вместе с квадами (releaseQuads).
        gm.flora = chunk.mesh.flora;
        gm.floraLight = chunk.mesh.floraLight;
        chunk.mesh.ready.store(false, std::memory_order_release);
    }

    // Разбор первых нескольких мешей в журнал. По картинке нельзя
    // отличить «граней не построилось» от «построились, но ушли не в
    // тот проход»: и то и другое выглядит как мир, вывернутый
    // наизнанку. А по числам — можно.
    //
    // Раньше здесь печатались только границы «небо min..max»: на целый
    // чанк они почти всегда 0..7 и не значат ничего. Считать нужно
    // РАСПРЕДЕЛЕНИЕ, и считать по верхним граням — это они видны с
    // поверхности. Открытая земля обязана давать небо 7; если её
    // грани уходят в младшие значения, освещение всего мира
    // проваливается ровно во столько раз, во сколько мал множитель
    // 0.18 + 0.82 * небо/7, а из общего сумрака торчат отдельные
    // правильно посчитанные блоки.
    {
        static int logged = 0;
        if (logged < 6) {
            ++logged;
            usize skyHist[8] = {}, aoHist[4] = {};
            usize topSky[8] = {}, topCount = 0;
            std::lock_guard lk(chunk.meshMutex);
            for (const auto& q : chunk.mesh.quads) {
                const bool up = (q.v0.face == 2);   // +Y, см. world::FACES
                for (u8 v : q.sky) {
                    ++skyHist[v & 7];
                    if (up) { ++topSky[v & 7]; ++topCount; }
                }
                for (u8 v : q.ao) ++aoHist[v & 3];
            }
            LOGI("меш чанка %d,%d: квадов %zu, вершин %zu, индексов %zu "
                 "(непрозрачных %u, полупрозрачных %zu)",
                 chunk.coord.x, chunk.coord.z,
                 chunk.mesh.quads.size(), scratchVerts_.size(),
                 scratchIndices_.size(), opaque,
                 scratchIndices_.size() - opaque);
            LOGI("  небо 0..7: %zu %zu %zu %zu %zu %zu %zu %zu; AO 0..3: %zu %zu %zu %zu",
                 skyHist[0], skyHist[1], skyHist[2], skyHist[3],
                 skyHist[4], skyHist[5], skyHist[6], skyHist[7],
                 aoHist[0], aoHist[1], aoHist[2], aoHist[3]);
            LOGI("  верхние грани, небо 0..7: %zu %zu %zu %zu %zu %zu %zu %zu"
                 " (углов %zu, доля открытых %.2f)",
                 topSky[0], topSky[1], topSky[2], topSky[3],
                 topSky[4], topSky[5], topSky[6], topSky[7], topCount,
                 topCount ? (double)topSky[7] / (double)topCount : 0.0);
        }
    }

    if (scratchIndices_.empty()) {
        // Чанк целиком пустой (небо или толща камня внутри) — рисовать нечего.
        gm.totalIndices = 0;
        gm.opaqueIndices = 0;
        gm.blendCenter = blendCenter;
        gm.revision = revision;
        gm.uploaded = true;
        return Upload::Done;
    }

    // Индексы у каждого квада одни (QUAD_INDEX_PATTERN): пока вершин
    // меньше 65536 — а для чанка 32x128x32 после жадного слияния это
    // практически всегда так, — меш берёт общий 16-битный буфер индексов
    // (sharedIndices_), и в видеопамять едут одни вершины. Шире — свои
    // 32-битные индексы, как прежде.
    const bool narrow = scratchVerts_.size() <= 65535;
    if (narrow && !ensureSharedIndices(cmd)) return Upload::Failed;
    const u64 vbBytes = scratchVerts_.size() * sizeof(VoxelVertex);
    const u64 ibBytes = narrow ? 0 : scratchIndices_.size() * sizeof(u32);
    // Свет: свой поток — у освещённых квадов (LitRange), общий буфер
    // нулей — у прочих, а они есть почти у каждого меша.
    const bool lit = !scratchLight_.empty();
    const u64 lbBytes = scratchLight_.size() * sizeof(VoxelLight);
    if (!ensureZeroLight(cmd, scratchVerts_.size() * sizeof(VoxelLight))) return Upload::Failed;

    if (gm.valid && (gm.vb.size() < vbBytes || gm.ib.size() < ibBytes)) {
        retire(gm.vb); retire(gm.ib);
        gm.valid = false;
        gm.totalIndices = 0;
        // Буферов больше нет: если пересоздать их не удастся, меш
        // должен считаться незагруженным — иначе чанк останется
        // дырой, про которую все думают, что она нарисована.
        gm.uploaded = false;
    }
    if (!gm.valid) {
        // С запасом 25%, чтобы мелкие правки блоков не пересоздавали буфер.
        const u64 vbCap = vbBytes + vbBytes / 4;
        if (!gm.vb.create(dev_, phys_, vbCap, vk::BufferUsage::Vertex, false))
            return Upload::Failed;
        if (!narrow && !gm.ib.create(dev_, phys_, ibBytes + ibBytes / 4, vk::BufferUsage::Index, false)) {
            gm.vb.destroy();
            return Upload::Failed;
        }
        gm.valid = true;
    }

    if (lit && gm.lb.size() < lbBytes) {
        // Как с вершинами: прежнего потока больше нет, и до заливки
        // нового меш не рисуется — ни с пустым буфером, ни с мусором.
        vk::Buffer grown;
        if (!grown.create(dev_, phys_, lbBytes + lbBytes / 4, vk::BufferUsage::Vertex, false))
            return Upload::Failed;
        retire(gm.lb);
        gm.lb = grown;
        gm.totalIndices = 0;   // отбор рисует только меш с индексами
        gm.uploaded = false;
    }

    auto* sVb = staging_.acquire(vbBytes);
    if (!sVb) return Upload::Failed;
    vk::StagingBuffer* sIb = nullptr;
    if (!narrow) {
        sIb = staging_.acquire(ibBytes);
        if (!sIb) { staging_.retire(sVb); return Upload::Failed; }
    }
    vk::StagingBuffer* sLb = nullptr;
    if (lit) {
        sLb = staging_.acquire(lbBytes);
        if (!sLb) {
            staging_.retire(sVb);
            if (sIb) staging_.retire(sIb);
            return Upload::Failed;
        }
    }

    std::memcpy(sVb->mapped, scratchVerts_.data(), vbBytes);
    VkBufferCopy c1{0, 0, vbBytes};
    vkCmdCopyBuffer(cmd, sVb->buffer, gm.vb.handle(), 1, &c1);
    if (sIb) {
        std::memcpy(sIb->mapped, scratchIndices_.data(), ibBytes);
        VkBufferCopy c2{0, 0, ibBytes};
        vkCmdCopyBuffer(cmd, sIb->buffer, gm.ib.handle(), 1, &c2);
    }
    if (sLb) {
        std::memcpy(sLb->mapped, scratchLight_.data(), lbBytes);
        VkBufferCopy c3{0, 0, lbBytes};
        vkCmdCopyBuffer(cmd, sLb->buffer, gm.lb.handle(), 1, &c3);
    } else {
        // Светильники отошли — свой поток больше не нужен.
        retire(gm.lb);
    }
    gm.lit = lit ? scratchLit_ : LitRange{};
    // Был широким, стал узким: свои индексы больше не нужны — отпускаем
    // только теперь, когда новый меш уже в пакете. Сорвись загрузка
    // раньше, прежний меш остался бы со своими индексами без буфера.
    if (narrow) retire(gm.ib);
    gm.sharedIndices = narrow;
    gm.indexType = narrow ? VK_INDEX_TYPE_UINT16 : VK_INDEX_TYPE_UINT32;

    // Staging возвращается в оборот не сразу: после endTransferBatch()
    // вызывающий помечает его сроком годности, и он освободится, когда
    // GPU наверняка дочитает.
    pendingStaging_.push_back(sVb);
    if (sIb) pendingStaging_.push_back(sIb);
    if (sLb) pendingStaging_.push_back(sLb);

    gm.totalIndices = (u32)scratchIndices_.size();
    gm.opaqueIndices = opaque;
    gm.blendCenter = blendCenter;
    gm.revision = revision;
    gm.uploaded = true;
    return Upload::Done;
}

/// Освобождает список квадов чанка: они уже в видеопамяти.
static void releaseQuads(world::Chunk& chunk) {
    std::lock_guard lk(chunk.meshMutex);
    chunk.mesh.built = false;
    std::vector<world::Quad>().swap(chunk.mesh.quads);
    std::vector<world::FloraInstance>().swap(chunk.mesh.flora);
    std::vector<world::CornerLight>().swap(chunk.mesh.floraLight);
}

// ============================================================
// Кадровая загрузка. Раньше каждая пара буферов уходила отдельным
// submitOneShot с ожиданием fence — восемь полных остановок GPU на
// чанк. Теперь все копии кадра идут одним пакетом.
// ============================================================
void ChunkRenderer::uploadChunks(vk::Context& ctx, world::VoxelWorld& world,
                                 const std::vector<world::MeshReady>& ready)
{
    frameNo_ = ctx.framesPresented();
    collectRetired();
    if (ready.empty()) return;

    const f64 uploadStart = dbg::now();
    VkCommandBuffer cmd = ctx.beginTransferBatch();
    if (cmd == VK_NULL_HANDLE) {
        // Пакет не открылся — не выгружен НИ ОДИН из забранных мешей.
        // Очередь их уже отдала, и второй раз сама не отдаст.
        for (const auto& rm : ready) world.requeueMesh(rm.chunk);
        return;
    }
    // Новый пакет: staging-буферы, из которых GPU уже дочитал, снова
    // свободны. Срок — во столько же пакетов, во сколько кольцо
    // командных буферов передачи.
    staging_.collect(vk::Context::TRANSFER_SLOTS);

    u32 uploaded = 0;
    for (const auto& rm : ready) {
        if (!rm.chunk) continue;
        world::Chunk& c = *rm.chunk;
        if (c.removed.load(std::memory_order_acquire)) continue;
        const world::ChunkCoord key{ c.coord.x, c.coord.z };

        auto& gpu = meshes_[key];
        gpu.chunk = rm.chunk;

        const Upload got = uploadMesh(ctx, cmd, gpu, c);
        switch (got) {
            case Upload::Done:    releaseQuads(c); ++uploaded; break;
            case Upload::Nothing:                            break;
            case Upload::Failed:  world.requeueMesh(rm.chunk); break;
        }
        // Задержка загрузки для окна отладки: от заказа чанка до его
        // первого меша на GPU. Пустой чанк (одни воздух) тоже
        // загружен — показывать в нём нечего.
        if (got != Upload::Failed && !c.shownOnce) {
            c.shownOnce = true;
            if (c.requestedAt >= 0.0)
                dbg::metrics().add(dbg::ChunkLoadLatencyMs,
                                   (f32)((dbg::now() - c.requestedAt) * 1000.0));
        }
    }

    ctx.endTransferBatch();
    dbg::metrics().add(dbg::ChunkUploadMs, (f32)((dbg::now() - uploadStart) * 1000.0));
    dbg::metrics().add(dbg::ChunksUploaded, (f32)uploaded);

    // Пакет отправлен, но не дождан: GPU ещё читает из staging.
    // Буферы вернутся в оборот сами, через несколько пакетов.
    for (auto* s : pendingStaging_) staging_.retire(s);
    pendingStaging_.clear();
}

// ============================================================
// Отрисовка: отбор, сортировка, два прохода.
//
// Проходы разнесены по двум вызовам, и это не косметика. Между
// непрозрачным ландшафтом и полупрозрачной водой обязаны попасть две
// вещи, которые раньше рисовались ПОСЛЕ воды:
//
//   * непрозрачные сущности — мобы, NPC, предметы, трава. Вода не
//     пишет глубину (иначе смешивание не работает), поэтому моб,
//     нарисованный после неё, проходил проверку глубины и оказывался
//     ПОВЕРХ водной глади, стоя при этом под водой;
//   * небо. Оно закрывает весь экран, и пока оно рисовалось первым,
//     каждый пиксель считал его шейдер, даже если поверх ложился
//     ландшафт. Замер (polygon --gpubench): шейдер неба в десять раз
//     дороже простой заливки той же площади, а кадр vkcheck
//     показывает, что геометрия закрывает под две трети экрана.
//
// Порядок в RenderSystem::render теперь такой: ландшафт, сущности,
// трава, небо, вода, контур, интерфейс.
// ============================================================
u32 ChunkRenderer::drawMesh(VkCommandBuffer cmd, VkPipelineLayout layout,
                            const Visible& v, u32 first, u32 count)
{
    if (count == 0) return 0;
    const ChunkPush push{ glm::vec4(v.origin, 0.f) };
    vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_VERTEX_BIT,
                       0, sizeof(push), &push);
    bindIndices(cmd, *v.mesh);
    // Освещённые квады — подряд (LitRange): кусок до них и после — с
    // буфером нулей, они сами — со своим потоком света. Вершины для них
    // привязаны со сдвигом на первую освещённую, а индексы сдвинуты
    // назад на столько же: свет читается с начала своего буфера.
    const GpuMesh& m = *v.mesh;
    LitPiece pieces[3];
    const u32 n = litPieces(first, count, m.lit, pieces);
    for (u32 i = 0; i < n; ++i) {
        const LitPiece& p = pieces[i];
        const VkBuffer vbs[2] = { m.vb.handle(), p.lit ? m.lb.handle() : zeroLight_.handle() };
        const VkDeviceSize offsets[2] = {
            p.lit ? (VkDeviceSize)m.lit.firstVertex * sizeof(VoxelVertex) : 0, 0 };
        vkCmdBindVertexBuffers(cmd, 0, 2, vbs, offsets);
        vkCmdDrawIndexed(cmd, p.count, 1, p.first, p.lit ? -(i32)m.lit.firstVertex : 0, 0);
    }
    return n;
}

// ============================================================
// Отбор. Вынесен из renderOpaque отдельной функцией: те же решения
// нужны и когда проход ландшафта выключен ради замера (см.
// cullOnly в заголовке). Рисование отсюда убрано целиком — здесь
// только выбор геометрии и счётчики.
// ============================================================
void ChunkRenderer::cull(const math::Frustum& frustum, const glm::vec3& cameraPos)
{
    lastDrawnChunks_   = 0;
    lastDrawnIndices_  = 0;
    lastEmptyChunks_   = 0;
    lastWaitingChunks_ = 0;
    lastConsideredChunks_ = 0;
    lastCulledChunks_     = 0;
    lastDrawnVertices_    = 0;

    constexpr f32 CH = (f32)world::CHUNK_SIZE;
    constexpr f32 CY = (f32)world::CHUNK_SIZE_Y;

    // ---- 1. Отбор ----
    visible_.clear();
    blended_.clear();
    for (auto& [coord, cm] : meshes_) {
        ++lastConsideredChunks_;
        const glm::vec3 cmin{ (f32)coord.x * CH, 0.f, (f32)coord.z * CH };
        const glm::vec3 cmax{ cmin.x + CH, CY, cmin.z + CH };

        math::AABB aabb; aabb.min = cmin; aabb.max = cmax;
        if (!frustum.intersectsAABB(aabb)) { ++lastCulledChunks_; continue; }

        const glm::vec3 center = (cmin + cmax) * 0.5f;
        const glm::vec3 d = center - cameraPos;
        const f32 distSq = glm::dot(d, d);
        GpuMesh* chosen = nullptr;
        if (cm.mesh.valid && cm.mesh.totalIndices > 0) chosen = &cm.mesh;

        if (!chosen) {
            // Чанк в кадре, но рисовать нечем — это и есть дыра в
            // ландшафте. По картинке она неотличима от «за этим чанком
            // просто нет мира», по числу — вполне.
            ++lastEmptyChunks_;
            if (!cm.mesh.uploaded) ++lastWaitingChunks_;
            continue;
        }

        visible_.push_back({ chosen, cmin, distSq });
        if (chosen->totalIndices > chosen->opaqueIndices) {
            // Расстояние до ВОДЫ, а не до центра чанка. Центр чанка
            // лежит на половине высоты мира; для пруда на поверхности
            // это шестьдесят с лишним блоков мимо, и порядок
            // смешивания по нему выходил случайный — дальняя вода
            // ложилась поверх ближней, и стык двух чанков с водой
            // читался как ступенька.
            const glm::vec3 wd = cmin + chosen->blendCenter - cameraPos;
            blended_.push_back({ chosen, cmin, glm::dot(wd, wd) });
        }
        ++lastDrawnChunks_;
        lastDrawnIndices_ += chosen->totalIndices;
        lastDrawnVertices_ += chosen->totalIndices / 6 * 4;   // квад = 6 индексов на 4 вершины
    }
    // blended_ — подмножество visible_: пусто одно, пусто и другое.
    if (visible_.empty()) return;

    // ---- 2. Порядок ----
    //
    // От ближнего к дальнему: ранний тест глубины отбрасывает
    // закрытые фрагменты до фрагментного шейдера, а он здесь стоит
    // больше всего в кадре.
    //
    // farFirst_ разворачивает порядок и нужен только замеру: картинка
    // от него не меняется (геометрия непрозрачная, тест глубины
    // включён), а разница во времени и есть то, что ранний тест
    // сейчас экономит.
    if (farFirst_)
        std::sort(visible_.begin(), visible_.end(),
                  [](const Visible& a, const Visible& b) { return a.distSq > b.distSq; });
    else
        std::sort(visible_.begin(), visible_.end(),
                  [](const Visible& a, const Visible& b) { return a.distSq < b.distSq; });
}

void ChunkRenderer::renderOpaque(vk::Context& ctx,
                                 VkPipeline opaquePipe,
                                 VkPipelineLayout layout,
                                 VkDescriptorSet set, const math::Frustum& frustum,
                                 const glm::vec3& cameraPos)
{
    VkCommandBuffer cmd = ctx.currentCmd();

    ctx.setFullViewport(cmd);

    cull(frustum, cameraPos);
    lastDrawCalls_ = 0;
    if (visible_.empty()) return;

    // Непрозрачное, от ближнего к дальнему: порядок задал cull().
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, opaquePipe);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout,
                            0, 1, &set, 0, nullptr);
    for (const auto& v : visible_) lastDrawCalls_ += drawMesh(cmd, layout, v, 0, v.mesh->opaqueIndices);
}

u32 ChunkRenderer::renderShadow(VkCommandBuffer cmd, VkPipeline pipe, VkPipelineLayout layout,
                                VkDescriptorSet set, u32 cascade, const glm::mat4& lightRot,
                                const glm::vec3& center, f32 radius)
{
    constexpr f32 CH = (f32)world::CHUNK_SIZE;
    constexpr f32 CY = (f32)world::CHUNK_SIZE_Y;
    const glm::vec3 cl = glm::vec3(lightRot * glm::vec4(center, 1.f));
    bool bound = false;
    u32 drawn = 0;
    for (auto& [coord, cm] : meshes_) {
        GpuMesh& m = cm.mesh;
        if (!m.valid || m.opaqueIndices == 0) continue;
        const glm::vec3 cmin{ (f32)coord.x * CH, 0.f, (f32)coord.z * CH };
        // Колонна чанка в плоскости света: её тень ложится внутрь шара,
        // только если колонна перекрывает шар поперёк луча и не лежит
        // целиком ниже него (дальше от солнца).
        glm::vec3 lo(1e30f), hi(-1e30f);
        for (u32 k = 0; k < 8; ++k) {
            const glm::vec3 p{ cmin.x + ((k & 1u) ? CH : 0.f), (k & 2u) ? CY : 0.f,
                               cmin.z + ((k & 4u) ? CH : 0.f) };
            const glm::vec3 q = glm::vec3(lightRot * glm::vec4(p, 1.f));
            lo = glm::min(lo, q);
            hi = glm::max(hi, q);
        }
        if (hi.x < cl.x - radius || lo.x > cl.x + radius ||
            hi.y < cl.y - radius || lo.y > cl.y + radius) continue;
        if (hi.z < cl.z - radius) continue;

        if (!bound) {
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout,
                                    0, 1, &set, 0, nullptr);
            bound = true;
        }
        const ChunkPush push{ glm::vec4(cmin, (f32)cascade) };
        vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(push), &push);
        const VkBuffer vb = m.vb.handle();
        VkDeviceSize offsets[] = { 0 };
        vkCmdBindVertexBuffers(cmd, 0, 1, &vb, offsets);
        bindIndices(cmd, m);
        vkCmdDrawIndexed(cmd, m.opaqueIndices, 1, 0, 0, 0);
        ++drawn;
    }
    return drawn;
}

// ============================================================
// Полупрозрачный проход: вода. Отбор и сортировку сделал
// renderOpaque, здесь остаётся только нарисовать — и нарисовать
// ПОСЛЕ всей непрозрачной геометрии и после неба.
// ============================================================
void ChunkRenderer::renderBlended(vk::Context& ctx,
                                  VkPipeline blendPipe,
                                  VkPipelineLayout layout,
                                  VkDescriptorSet set)
{
    // Обратный порядок — единственный, при котором смешивание даёт
    // верный результат: дальняя вода должна лечь под ближнюю.
    //
    // Сортируется отдельный список: порядок непрозрачного прохода
    // здесь не годится, он считан от центров чанков.
    lastBlendedCalls_ = 0;
    if (blended_.empty()) return;
    VkCommandBuffer cmd = ctx.currentCmd();
    ctx.setFullViewport(cmd);
    std::sort(blended_.begin(), blended_.end(),
              [](const Blended& a, const Blended& b) { return a.distSq > b.distSq; });

    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, blendPipe);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout,
                            0, 1, &set, 0, nullptr);
    lastBlendedCalls_ = 0;
    for (const auto& b : blended_) {
        const Visible v{ b.mesh, b.origin, b.distSq };
        lastBlendedCalls_ += drawMesh(cmd, layout, v, b.mesh->opaqueIndices,
                                      b.mesh->totalIndices - b.mesh->opaqueIndices);
    }
}

} // namespace render
