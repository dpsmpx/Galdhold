/**
 * @file situation.h
 * @brief Поселение: обстоятельства — опора хозяйства, нужда, угроза,
 * рост или упадок (ROADMAP, «Уникальность мест и встреч», шаг 2).
 *
 * Две деревни одного уклада различаются не материалом стен, а тем, что
 * с ними происходит: одна живёт полем и сыта, у другой опустел рудник и
 * уходят люди, третью треплют волки из логова за холмом. Всё это уже
 * есть в записи поселения — жители и профессии, склад против норм,
 * места добычи, журнал событий, — но в мире не видно. Ситуация —
 * сводка этой записи, которую читают те, кто показывает её игроку:
 * интерьеры, занятия жителей, раскладка, товар, задания.
 *
 * Обстоятельства — из состояния, а не из броска: «страдает от
 * нехватки» верно и в записи, и в мире. Бросок по ключу поселения
 * (content::settlementIdentity, поток RAND_ID_SITUATION) выбирает только
 * между одинаково правдоподобными — двумя ремёслами поровну, двумя
 * равными нехватками. Ситуация ничего не меняет и не хранится: тот же
 * мир и то же время — та же ситуация, а догон от неё не зависит.
 */
#pragma once
#include "settlement.h"

namespace world { class TerrainGenerator; }

namespace settlement {

/// Опора хозяйства — чем деревня живёт: работа, у которой больше всех
/// рук. Ремесло — у мастеров (кузнец, лекарь, торговец), без своего
/// места добычи.
enum class Livelihood : u8 { Farming = 0, Forestry, Mining, Hunting, Crafts, Count };

/// Нужда — чего не хватает сильнее всего.
enum class Need : u8 {
    None = 0,
    Food,        ///< голод или еды меньше норм
    Goods,       ///< другого предмета меньше половины желаемого
    Work,        ///< место добычи опустело — работы нет
    Count
};

/// Угроза — что грозит деревне сейчас.
enum class Threat : u8 {
    None = 0,
    Beasts,      ///< логово в соседней ячейке сетки
    Violence,    ///< недавно убили жителя
    Roads,       ///< недавно пропал караван
    Count
};

/// Движение — растёт деревня или пустеет.
enum class Trend : u8 { Steady = 0, Growing, Declining, Count };

struct Situation {
    Livelihood livelihood = Livelihood::Farming;
    Need   need   = Need::None;
    u16    needItem = 0;          ///< предмет нужды Food или Goods; 0 — нет
    Threat threat = Threat::None;
    Trend  trend  = Trend::Steady;
    /// Сила нужды и угрозы, 0..3: «нет», «заметно», «сильно», «беда».
    u8     needLevel = 0;
    u8     threatLevel = 0;
    /// Запасы полны (3.2.9): нужды нет, а еды на складе — не меньше
    /// полутора норм. Богатую деревню видно с первого дня: начальный
    /// склад — множителем её достатка (settlement::wealthOf).
    bool   plenty = false;
};

/// Сколько последних суток считается «недавно» для угрозы и движения.
constexpr u64 SITUATION_RECENT_DAYS = 10;

/// Ситуация поселения на его время (simulatedTo). terrain — для логова
/// по соседству; nullptr — логово не учитывается.
Situation situationOf(const Settlement& s, const world::TerrainGenerator* terrain);

/// Имя для журнала отладки и проверок.
const char* livelihoodName(Livelihood v);
const char* needName(Need v);
const char* threatName(Threat v);
const char* trendName(Trend v);

} // namespace settlement
