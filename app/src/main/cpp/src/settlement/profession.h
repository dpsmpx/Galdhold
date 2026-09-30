/**
 * @file profession.h
 * @brief Поселение: профессии жителей, описания — из content/professions.toml.
 */
#pragma once
#include "../core/types.h"
#include <string>
#include <vector>

namespace platform { class Assets; }
namespace data { class Errors; }

namespace settlement {

/// Место жителя в хозяйстве поселения.
///
/// Роль жителя (npc::NpcRole) — что с ним может сделать игрок;
/// профессия — чем он кормит деревню. Старейшина, торговец, кузнец,
/// лекарь и стража — это и роль, и профессия; селянин — земледелец,
/// лесоруб, рудокоп или охотник, смотря по укладу деревни.
enum class Profession : u8 {
    Elder = 0,
    Trader,
    Smith,
    Healer,
    Guard,
    Farmer,
    Woodcutter,
    Miner,
    Hunter,
    Count
};

/// Предмет на складе: сколько штук.
struct Stock {
    u16 itemId = 0;
    u32 count  = 0;
};

struct ProfessionDef {
    /// Английское имя, оно же ключ словаря перевода. Строку держит реестр.
    const char* name = "";
    /// Запас на складе деревни на одного жителя этой профессии в начале
    /// мира — настоящие предметы.
    std::vector<Stock> reserve;
};

/// Ключ профессии в файле контента.
const char* professionKey(Profession p);

class ProfessionRegistry {
public:
    static const ProfessionRegistry& instance();
    const ProfessionDef& get(Profession p) const;
    /// Имя на языке игрока.
    const char* name(Profession p) const;

    /// Описания из content/professions.toml: каждая профессия — ровно
    /// один раз, предметы запаса — только существующие.
    static bool load(const platform::Assets& assets, data::Errors& err);

private:
    ProfessionRegistry() = default;
    static ProfessionRegistry& mutableInstance();
    ProfessionDef defs_[(u32)Profession::Count];
    std::string   names_[(u32)Profession::Count];
};

inline const ProfessionRegistry& professions() { return ProfessionRegistry::instance(); }

} // namespace settlement
