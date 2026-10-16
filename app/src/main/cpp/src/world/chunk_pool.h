/**
 * @file chunk_pool.h
 * @brief Мир: запас освобождённых чанков для следующих.
 */
#pragma once
#include "chunk.h"
#include <memory>
#include <mutex>
#include <new>
#include <utility>
#include <vector>

namespace world {

/// Освобождённые чанки — под следующие.
///
/// Мир при движении заводит до восьми чанков за кадр и столько же
/// отпускает. Пока чанк был четвертью мегабайта сырых вокселей, новый
/// был дорог первым касанием страниц: их обнуляет ядро. Замер на хосте
/// (поток в 8 чанков за кадр при окне в 300): новый каждый раз — в
/// среднем 0,29 мс на кадр, p99 1,3–1,5 мс; взятый из запаса — 0,11 мс,
/// p99 0,2–0,4 мс (docs/archive/audits/STABILITY_AUDIT.md, A5). С 3.5.4
/// чанк — около 6 КБ (воксели — палитрой в куче), а сырой буфер
/// генерации — черновик со своим запасом (Chunk::draft).
///
/// Запас мал — CAPACITY чанков, около 100 КБ: его дело — покрыть
/// движение, а не держать мир. Чанк возвращается сюда сам, когда
/// отпускают последнюю ссылку на него, в каком бы потоке это ни
/// случилось, и сразу становится как новый: конструктор на месте.
/// Запас живёт, пока жив хоть один его чанк: чанки переживают мир
/// (их держат задачи и проверки), и вернуться им должно быть куда.
class ChunkPool {
public:
    static constexpr usize CAPACITY = 16;

    /// Чанк из запаса или новый; чистый, как только что созданный.
    static std::shared_ptr<Chunk> take(const std::shared_ptr<ChunkPool>& pool) {
        std::unique_ptr<Chunk> c;
        {
            std::lock_guard lk(pool->mtx_);
            if (!pool->free_.empty()) {
                c = std::move(pool->free_.back());
                pool->free_.pop_back();
            }
        }
        if (!c) c = std::make_unique<Chunk>();
        return std::shared_ptr<Chunk>(c.release(), Return{ pool });
    }

    /// Сколько чанков ждут в запасе.
    usize size() const {
        std::lock_guard lk(mtx_);
        return free_.size();
    }

private:
    /// Удалитель: последняя ссылка отпущена — чанк в запас.
    struct Return {
        std::shared_ptr<ChunkPool> pool;
        void operator()(Chunk* c) const { pool->give(c); }
    };

    void give(Chunk* c) {
        bool room;
        {
            std::lock_guard lk(mtx_);
            room = free_.size() < CAPACITY;
        }
        if (!room) { delete c; return; }
        // Как новый — тем же конструктором, что у нового: ни одно поле
        // не переживёт прежний чанк. Страницы уже наши, обнуление
        // дёшево. Под замком только список: чанки отпускают и задачи.
        c->~Chunk();
        new (c) Chunk();
        std::lock_guard lk(mtx_);
        if (free_.size() < CAPACITY) free_.emplace_back(c);
        else delete c;
    }

    mutable std::mutex mtx_;
    std::vector<std::unique_ptr<Chunk>> free_;
};

} // namespace world
