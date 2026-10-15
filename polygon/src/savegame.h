/**
 * @file savegame.h
 * @brief Полигон: сохранение — файлом и хранилищем правок движка.
 *
 * Что лежит в файле, решает потребитель; движок довозит тело до диска
 * и обратно целым (save/save_file.h) и хранит правки мира
 * (save/world_delta.h). Полигон пишет самое малое, на чём это видно:
 * какой мир и с каким зерном, где стоят оба участника и куда смотрят,
 * и все правки блоков. Загрузка строит мир заново из зерна и
 * накладывает правки — те же, что вернутся в чанк, ушедший из памяти.
 */
#pragma once
#include "sim.h"
#include "save/save_file.h"
#include <string>

namespace polygon {

/// Версия тела файла. Совместимости со старыми нет (CLAUDE.md).
/// 2 — у правок мира чанка правки растений (save::FloraMod).
constexpr u32 SAVE_VERSION = 2;

save::SaveStatus saveSim(const Sim& sim, const std::string& path);

/// Прочитать файл и поднять из него мир и участников. Мир строится
/// заново, поэтому viewDistance — как у нового.
save::SaveStatus loadSim(Sim& sim, const std::string& path, i32 viewDistance);

} // namespace polygon
