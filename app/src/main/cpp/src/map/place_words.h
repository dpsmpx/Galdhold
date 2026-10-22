/**
 * @file place_words.h
 * @brief Где место — словами: сторона света, даль, ориентир, примета (ROADMAP 3.3.4, шаг 6).
 *
 * Решение автора 21 октября 2026: задание называет место не
 * координатами, а так, как его назвал бы житель, — «Сторожевая башня: к
 * северо-востоку, неблизко, у деревни. Примета: высокая каменная башня
 * с фонарём наверху». Координаты выдавали точку, которую карта нарочно
 * прячет (область места, known_map.h), а разведка в случайную точку
 * без них была ненаходима.
 *
 * Пока участник места не видел, сторона и даль — до середины его
 * области, а не до самого места, и в области сторона не называется:
 * иначе строка на HUD работала бы компасом на точку.
 *
 * Приметы и «рядом с …» — в content/places.toml (Р8).
 */
#pragma once
#include "known_map.h"
#include <string>

namespace data { class Errors; }
namespace platform { class Assets; }

namespace map {

/// Даль словами: ближе NEAR_WORDS — «close by», ближе FAR_WORDS — «a
/// fair walk away», дальше — «far away», блоков. Те же слова — у
/// рассказа жителя (npc::DialogueAction::AskAround).
constexpr f32 NEAR_WORDS = 160.f;
constexpr f32 FAR_WORDS  = 400.f;
/// Ключ перевода дали.
const char* distanceWord(f32 blocks);

/// Прочитать content/places.toml.
bool loadPlaceWords(const platform::Assets& assets, data::Errors& err);
/// «near a watchtower» — ключ перевода; файл не прочитан — "".
const char* placeNear(PlaceKind k);
/// Примета места — ключ перевода; файл не прочитан — "".
const char* placeSign(PlaceKind k);

/// Куда идти — к самому месту или, пока его не видел (km), к середине
/// его области (x, z).
glm::vec2 headingPoint(const Place& p, const KnownMap* km);

/// Сторона света к месту для того, кто стоит в from, — ключ перевода;
/// "" — уже в его области (не видел) или у самого места (видел).
const char* placeHeading(const Place& p, const KnownMap* km, const glm::vec3& from);

/// Где место для того, кто стоит в from, на языке игрока: строка
/// «Название: сторона, даль, ориентир.» и строка «Примета: …», через
/// перевод строки.
std::string placeWay(const Place& p, const KnownMap* km, const glm::vec3& from,
                     u64 seed, const world::TerrainGenerator& terrain);

/// Где цель задания: placeWay её места; места там нет — сторона и
/// даль до цели; у задания без места — пусто.
std::string questWay(const quests::Quest& q, const KnownMap* km, const glm::vec3& from,
                     u64 seed, const world::TerrainGenerator& terrain);

} // namespace map
