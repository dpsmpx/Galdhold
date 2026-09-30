/**
 * @file settlement.h
 * @brief Поселение: состояние деревни как данные — жители, склад, время.
 *
 * Деревня была раскладкой из зерна: её можно было нарисовать и
 * заселить, но у неё не было ни числа жителей, ни запасов, ни времени,
 * за которое с ней что-то происходит (docs/audits/SETTLEMENT_AUDIT.md).
 * Здесь она — состояние:
 *
 *   база (из зерна мира и рельефа) + отклонения (что случилось) = деревня
 *
 * База не хранится: её в любой момент заново считает baseline() —
 * одна функция на всех, кто спрашивает. Хранятся только отклонения:
 * кто умер, что на складе, до какого времени посчитано. Жители-сущности
 * (npc::NpcSpawner) — это материализация записей о жителях рядом с
 * участниками, а не отдельный источник правды о деревне.
 */
#pragma once
#include "profession.h"
#include "../core/types.h"
#include "../world/features.h"
#include <glm/glm.hpp>
#include <map>
#include <vector>

namespace world { class TerrainGenerator; }
namespace save { class ByteWriter; class ByteReader; }

namespace settlement {

/// Поселение — по супер-чанку, в котором стоит деревня.
using SettlementId = u64;
constexpr SettlementId settlementId(i32 sx, i32 sz) {
    return ((u64)(u32)sx << 32) | (u64)(u32)sz;
}
constexpr i32 settlementX(SettlementId id) { return (i32)(u32)(id >> 32); }
constexpr i32 settlementZ(SettlementId id) { return (i32)(u32)id; }

/// Житель — запись, а не сущность.
struct Resident {
    /// Постоянный ключ особи, npc::npcPersistentKey(sx, sz, номер). Тот
    /// же ключ получает сущность при вселении — по нему облик, устойчивый
    /// номер и связь со смертью.
    u64        key = 0;
    u16        npcType = 0;      ///< npc::NpcTypeId
    Profession job = Profession::Elder;
    glm::vec3  home{ 0.f };      ///< где стоит дома
    bool       alive = true;
};

struct Settlement {
    SettlementId id = 0;
    i32 sx = 0, sz = 0;
    world::VillageSite site;
    std::vector<Resident> residents;
    /// Склад — настоящие предметы, по возрастанию itemId, без нулей.
    std::vector<Stock> stock;
    /// Время мира (world::DayCycle::worldSeconds), до которого деревня
    /// посчитана.
    f64 simulatedTo = 0.0;

    u32 alive() const;
    /// Живых этой профессии.
    u32 count(Profession p) const;
    u32 stockOf(u16 itemId) const;
    const Resident* resident(u64 key) const;
};

/// База поселения в супер-чанке (sx, sz): жители с профессиями и
/// местами, склад по нормам профессий, время — начало мира. Зависит
/// только от зерна и рельефа — не от того, какие чанки загружены и в
/// каком порядке.
/// @return false — деревни здесь нет
bool baseline(const world::TerrainGenerator& terrain, i32 sx, i32 sz, u64 worldSeed,
              Settlement& out);

/// Отклонение поселения от базы — всё, что о нём сохраняется.
struct Deviation {
    std::vector<u64> dead;          ///< ключи умерших, по возрастанию
    bool             stockChanged = false;
    std::vector<Stock> stock;       ///< склад целиком, если менялся
    f64              simulatedTo = 0.0;

    bool empty() const { return dead.empty() && !stockChanged && simulatedTo == 0.0; }
};

/// Поселения, которые мир уже видел: база + отклонения.
class Settlements {
public:
    /// Поселение супер-чанка; nullptr — деревни там нет. База строится
    /// при первом вопросе, отклонение накладывается поверх.
    Settlement* at(const world::TerrainGenerator& terrain, i32 sx, i32 sz, u64 worldSeed);

    /// Умер ли житель — по отклонениям, в том числе загруженным и ещё
    /// не наложенным ни на какую построенную деревню.
    bool isDead(u64 residentKey) const;

    /// Житель умер. home — его поселение. false — такого жителя в
    /// построенном поселении нет, или он уже мёртв.
    bool markDead(SettlementId home, u64 residentKey);

    /// Сколько поселений построено сейчас и сколько с отклонениями.
    usize builtCount() const { return built_.size(); }
    usize deviationCount() const;

    /// Всё забыть: новый мир.
    void clear();

    /// Отклонения — в сохранение. Порядок — по номеру поселения, файл от
    /// запуска к запуску одинаков.
    void write(save::ByteWriter& w) const;
    /// Прочитать отклонения. Построенные поселения забываются: при
    /// следующем вопросе они строятся заново, уже с отклонением.
    bool read(save::ByteReader& r);

private:
    std::map<SettlementId, Settlement> built_;
    std::map<SettlementId, Deviation>  deviations_;
};

} // namespace settlement
