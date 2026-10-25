/**
 * @file world_delta.h
 * @brief Сохранения: бинарный формат, сжатие, дельты мира, слоты.
 */
#pragma once
#include "../core/types.h"
#include "../world/voxel_world.h"
#include "save_format.h"
#include <functional>
#include <memory>
#include <unordered_map>
#include <vector>
#include <mutex>

namespace save {

/// Одна модификация блока: линейный индекс в чанке + ID.
/// Индекс вычисляется как (ly * CHUNK_SIZE + lz) * CHUNK_SIZE + lx.
struct BlockMod {
    u32 index;
    u16 block;
    /// Что стояло в клетке по генерации. Только в памяти: в файл не
    /// пишется, при загрузке восстанавливается из самого мира, когда
    /// чанк строится. UNKNOWN — ещё не известно.
    ///
    /// Нужен затем, чтобы правка, вернувшая клетку к исходному
    /// (сломал и поставил обратно, выкопал и засыпал), исчезала из
    /// сохранения, а не копилась в нём навсегда.
    u16 orig = world::UNKNOWN;
};

/// Правка растения: сорвали ягоды или цветок, срезали куст
/// (world::VoxelWorld::editFlora). Растение — не блок, а запись в
/// списке чанка, и находится оно по месту и виду: генератор ставит
/// его там же при любом порядке загрузки чанков.
struct FloraMod {
    u8  lx = 0, lz = 0;   ///< колонка в чанке
    i16 y = 0;            ///< высота записи (FloraInstance::y)
    u8  kind = 0;         ///< world::FloraKind — номером
    u8  variant = 0;      ///< что стало; world::FLORA_GONE — растения нет
    /// Время мира (с), когда правка уходит: растение отросло.
    f64 until = 0.0;
    /// Вариант по генерации. Только в памяти, как BlockMod::orig: при
    /// загрузке становится известен, когда чанк строится. По нему
    /// отросшее растение встаёт таким, каким было.
    u8   orig = 0;
    bool origKnown = false;
    /// Срок вышел, а правку держат (WorldDeltaStore::setFloraKeep):
    /// растение отросло и в мире стоит, но кто-то ещё проживёт сутки до
    /// срока. Только в памяти: после загрузки ставит первый regrow.
    bool held = false;
};

/// Растение отросло (WorldDeltaStore::regrow): поставить записи
/// вариант по генерации (VoxelWorld::restoreFlora).
struct FloraRegrowth {
    i32 wx = 0, y = 0, wz = 0;
    u8  kind = 0;
    u8  variant = 0;
};

/// Дельта одного чанка — все блоки и растения, изменённые игроком.
struct ChunkDelta {
    world::ChunkCoord     coord;
    std::vector<BlockMod> mods;
    std::vector<FloraMod> flora;
    bool empty() const { return mods.empty() && flora.empty(); }
};

/// WorldDeltaStore — потокобезопасный трекер изменений.
///
/// Сохранение хранит ТОЛЬКО то, что игрок изменил. Посещённые, но не
/// тронутые чанки не пишутся никуда: они восстанавливаются из зерна.
/// Правки записываются при setVoxel и накладываются на чанк в момент
/// его генерации — и при загрузке сохранения, и когда чанк, ушедший
/// из памяти, строится заново.
class WorldDeltaStore {
public:
    /// Записать изменение блока в мировых координатах.
    ///
    /// oldId — что стояло в клетке до записи (UNKNOWN — неизвестно).
    /// Если клетку вернули к тому, что было по генерации, правка
    /// удаляется, а чанк без правок исчезает из хранилища.
    void recordBlock(i32 wx, i32 wy, i32 wz, u16 newId,
                     u16 oldId = world::UNKNOWN);

    /// Записать правку растения. hold — через сколько секунд мира
    /// растение отрастёт (счёт — от часов хранилища, setClock).
    /// oldVariant — что стояло до правки: у первой правки места это
    /// вариант по генерации. Правка, вернувшая растение к нему,
    /// удаляется. false — правка не записана: у чанка уже предел правок
    /// растений (сохранение иначе не прочиталось бы), и мир её не делает.
    bool recordFlora(i32 wx, i32 y, i32 wz, u8 kind, u8 variant, u8 oldVariant, f64 hold);
    /// То же со сроком — часом мира, а не задержкой: срок ровно тот, что
    /// задан, при любых часах. Срок уже вышел — правка записывается,
    /// только если её держат (setFloraKeep), иначе растение уже отросло
    /// и записывать нечего.
    bool recordFloraUntil(i32 wx, i32 y, i32 wz, u8 kind, u8 variant, u8 oldVariant, f64 until);

    /// Какие правки растений держать после срока: keep(wx, y, wz, kind)
    /// — true, и правка с вышедшим сроком не забывается, а держится
    /// (FloraMod::held): растение в мире отрастает, а floraModAt по-прежнему
    /// отвечает, до какого часа оно было сорвано. Нужно тому, кто живёт
    /// позже часов мира и спрашивает о прошлом (сутки поселения,
    /// npc::WorldGather). Отпускает такую правку releaseFlora. Зовётся
    /// под замком хранилища: в keep хранилище не трогать. nullptr — не
    /// держать ничего.
    void setFloraKeep(std::function<bool(i32 wx, i32 y, i32 wz, u8 kind)> keep);
    /// Отпустить удерживаемую правку растения в клетке, если её срок —
    /// не позже `upTo`: о часах до него больше не спросят.
    void releaseFlora(i32 wx, i32 y, i32 wz, u8 kind, f64 upTo);

    /// Часы мира (world::DayCycle::worldSeconds): от них считается
    /// срок новых правок растений. В игре их ставит regrow — каждый
    /// такт, до действий игрока; setClock зовут проверки.
    void setClock(f64 worldSeconds);
    f64  clock() const;

    /// Правка растения вида `kind` в клетке — и в чанке, который не
    /// построен: что стало (variant) и до какого часа мира (until).
    /// false — правки нет, стоит сгенерированное.
    bool floraModAt(i32 wx, i32 y, i32 wz, u8 kind, u8& variant, f64& until) const;
    /// Правка блока в клетке — и в непостроенном чанке. false — правки
    /// нет, стоит сгенерированное.
    bool blockModAt(i32 wx, i32 wy, i32 wz, u16& block) const;

    /// Отпустить правки растений, чей срок вышел к `now` (заодно
    /// ставит часы): растение отросло. В `due` — те, что надо вернуть
    /// в построенные чанки (VoxelWorld::restoreFlora); правка, чей
    /// чанк с загрузки не строился, просто забывается — чанк встанет
    /// из зерна. Удерживаемую (setFloraKeep) — не забывает: растение в
    /// `due`, правка остаётся. Дёшево, пока ничего не созрело: ближайший
    /// срок помнится.
    void regrow(f64 now, std::vector<FloraRegrowth>& due);

    /// Полный сброс (при новой игре).
    void clearAll();

    /// Наложить правки на только что сгенерированный чанк — блоки и
    /// растения. Зовётся из генерации под замком вокселей; заодно
    /// запоминает, что там стояло по генерации. Правка растения,
    /// которого генератор больше не ставит, забывается; правка с
    /// вышедшим сроком (удерживаемая) не накладывается — растение
    /// отросло.
    void applyTo(world::ChunkCoord coord, world::Chunk& chunk);

    /// Подключить хранилище к миру: запись правок блоков и растений и
    /// наложение их на каждый генерируемый чанк.
    ///
    /// Мир держит не само хранилище, а общий с ним якорь: хранилище,
    /// разрушенное раньше мира, обнуляет его, и поздняя задача
    /// генерации просто не находит правок, а не лезет в освобождённую
    /// память. Порядок разрушения поэтому не важен.
    void attach(world::VoxelWorld& world);

    WorldDeltaStore() = default;
    ~WorldDeltaStore();
    WorldDeltaStore(const WorldDeltaStore&) = delete;
    WorldDeltaStore& operator=(const WorldDeltaStore&) = delete;

    /// ---- Сериализация ----
    ///
    /// Запись одна и та же при одних и тех же правках: чанки — по
    /// координатам, правки — по клеткам. По ней каталог мира решает,
    /// переписывать ли регион (world_catalog.h), и порядок обхода
    /// хеш-таблицы там был бы «изменением» на каждом сохранении.
    void write(ByteWriter& w) const;
    /// Только эти чанки (из chunks()) — регион каталога.
    void write(ByteWriter& w, const std::vector<world::ChunkCoord>& coords) const;
    /// Заменить всё прочитанным.
    bool read(ByteReader& r);
    /// Добавить прочитанное к тому, что есть, — регион за регионом.
    bool readMore(ByteReader& r);

    /// Чанки с правками, по координатам.
    std::vector<world::ChunkCoord> chunks() const;

    /// Метрики
    usize totalMods()   const;
    usize totalFloraMods() const;
    usize chunkCount()  const;

private:
    struct Anchor {
        std::mutex       m;
        WorldDeltaStore* store = nullptr;
    };
    std::shared_ptr<Anchor> anchor_;

    /// Пересчитать ближайший срок правок растений. Под mtx_.
    void updateNextDue();
    /// Общее у recordFlora и recordFloraUntil. Под mtx_.
    bool recordFloraLocked(i32 wx, i32 y, i32 wz, u8 kind, u8 variant, u8 oldVariant, f64 until);

    std::function<bool(i32, i32, i32, u8)> keep_;

    mutable std::mutex mtx_;
    std::unordered_map<world::ChunkCoord, ChunkDelta, world::ChunkCoordHash> deltas_;
    f64 clock_ = 0.0;
    /// Ближайший срок правок растений; бесконечность — их нет, ноль —
    /// пересчитать при первом regrow.
    f64 nextDue_ = 0.0;
};

} // namespace save
