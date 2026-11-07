/**
 * @file director.cpp
 * @brief Презентация: камера ищет живое (DECISIONS Р22, задача 3.6.6).
 */
#include "director.h"
#include "../world/chunk_manager.h"
#include "../world/voxel_world.h"
#include "../physics/raycast.h"
#include "../ecs/components.h"
#include "../ecs/registry.h"
#include "../mobs/mob_ai.h"
#include "../mobs/mob_def.h"
#include "../npc/npc_ai.h"
#include <algorithm>
#include <cmath>

namespace present {

namespace {

/// Грудь от ступней: камера смотрит в лицо, а не под ноги.
constexpr f32 CHEST = 1.1f;
/// Сколько ближних к месту сценария берётся в толпу: жители у колодца,
/// стадо. Больше — центр уползает к тем, кто бредёт с краю.
constexpr u32 CROWD = 4;
/// Сколько секунд подряд заслонённый со всех высот взгляд держит стрелу
/// прежней длины, прежде чем она укоротится к цели.
constexpr f32 BLOCKED_GRACE_S = 1.f;
/// Заслонённая камера поднимается над целью шагами по столько,
/// радианы (5°), не больше RISE_STEPS шагов и не выше RISE_TOP.
constexpr f32 RISE_STEP = 0.0873f;
constexpr int RISE_STEPS = 12;
constexpr f32 RISE_TOP = 1.40f;
/// Как быстро заслонённая камера поднимается, радиан в секунду: 60° —
/// за ~0,4 с.
constexpr f32 RISE_RATE = 2.6f;
/// И не быстрее этого по дуге, блоков в секунду: на длинной стреле
/// (отступ к толпе у колодца — три десятка блоков) RISE_RATE — это три
/// блока за кадр, скачок в кадр (стража стартовой деревни у околицы
/// раздвинула толпу, и взгляд упёрся в дом, 19 октября 2026).
constexpr f32 RISE_SPEED = 24.f;
/// Перелёт идёт над твёрдым с таким запасом, блоков.
constexpr f32 FLIGHT_CLEAR = 1.5f;
/// Выше этого перелёт над препятствием не поднимается.
constexpr f32 FLIGHT_LIFT_MAX = 24.f;
/// Как быстро подъём перелёта растёт в пути, блоков в секунду: конец
/// пути движется за целью, и новое препятствие на пути не подбрасывает
/// камеру скачком.
constexpr f32 FLIGHT_LIFT_GROW = 8.f;
/// Над камерой в кадре — столько воздуха, блоков: под свесом кровли
/// она не встаёт, и перелёт к ней не задевает кровлю дугой.
constexpr f32 HEADROOM = 2.f;
/// Точек пути, по которым ищется препятствие.
constexpr int FLIGHT_PROBES = 16;

/// Доля пути к цели за `dt` при скорости догона `rate`: от частоты
/// кадров не зависит.
f32 follow(f32 rate, f32 dt) { return 1.f - std::exp(-rate * std::max(dt, 0.f)); }

bool alive(ecs::Registry& reg, ecs::Entity e) {
    if (!e.valid() || !reg.alive(e)) return false;
    const auto* h = reg.get<ecs::Health>(e);
    return !h || h->current > 0.f;
}

/// Живая цель: середина и сколько от неё до самого дальнего края.
struct Focus {
    glm::vec3 at{ 0.f };
    f32 spread = 0.f;
};

/// Середина нескольких ближних к `place` из пула `Tag`, кого пропускает
/// `keep`, не дальше FOCUS_REACH. Нет никого — нет и цели.
template <class Tag, class Keep>
bool crowd(ecs::Registry& reg, const glm::vec3& place, Keep keep, Focus& out) {
    glm::vec3 pos[CROWD]{};
    f32 d2[CROWD]{};
    u32 n = 0;
    auto& pool = reg.pool<Tag>();
    for (usize i = 0; i < pool.size(); ++i) {
        const ecs::Entity e = pool.entityAt((u32)i);
        if (!alive(reg, e) || !keep(e)) continue;
        const auto* tf = reg.get<ecs::Transform>(e);
        if (!tf) continue;
        const glm::vec3 d = tf->position - place;
        const f32 dd = glm::dot(d, d);
        if (dd > FOCUS_REACH * FOCUS_REACH) continue;
        // Вставка в короткий список ближних, по возрастанию.
        u32 k = n < CROWD ? n++ : CROWD;
        if (k == CROWD) {
            if (dd >= d2[CROWD - 1]) continue;
            k = CROWD - 1;
        }
        while (k > 0 && d2[k - 1] > dd) { d2[k] = d2[k - 1]; pos[k] = pos[k - 1]; --k; }
        d2[k] = dd;
        pos[k] = tf->position;
    }
    if (n == 0) return false;
    glm::vec3 sum{ 0.f };
    for (u32 k = 0; k < n; ++k) sum += pos[k];
    const glm::vec3 mid = sum / (f32)n;
    out.spread = 0.f;
    for (u32 k = 0; k < n; ++k) out.spread = std::max(out.spread, glm::length(pos[k] - mid));
    out.at = mid + glm::vec3(0.f, CHEST, 0.f);
    return true;
}

/// Дуга перелёта: 0 на концах, 1 посередине; скорость подъёма на концах
/// нулевая, и дуга не ломает хода.
f32 arcAt(f32 s01) {
    const f32 a = std::sin(PI * s01);
    return a * a;
}

/// Как высоко поднять середину перелёта от `a` к `b`, чтобы путь шёл
/// над твёрдым — скалой, домом, холмом — с запасом FLIGHT_CLEAR.
/// Путь — тот же, что в перелёте: смягчённый ход и дуга arcAt.
///
/// Препятствие — только твёрдое на высоте самого пути: кровля над
/// ним не мешает, путь проходит под ней. Концы пути не смотрятся:
/// это места, где камера стоит в кадре, и дуга у них почти нулевая —
/// подъём ради кровли у самого конца вышел бы в десятки блоков.
f32 clearLift(world::ChunkManager& world, const glm::vec3& a, const glm::vec3& b) {
    world::VoxelReader rd(world);
    f32 need = 0.f;
    for (int k = 2; k <= FLIGHT_PROBES - 2; ++k) {
        const f32 s01 = (f32)k / (f32)FLIGHT_PROBES;
        const glm::vec3 p = glm::mix(a, b, smooth(s01));
        const i32 x = (i32)std::floor(p.x), z = (i32)std::floor(p.z);
        // Чанк не построен — мир считает его камнем; над ним не летим.
        if (!world.isReadyAt(x, z)) continue;
        // Есть ли твёрдое у пути; есть — до какого верха оно идёт.
        i32 y = (i32)std::floor(p.y - FLIGHT_CLEAR);
        const i32 y1 = (i32)std::floor(p.y + FLIGHT_CLEAR);
        while (y <= y1 && !rd.isSolid(x, y, z)) ++y;
        if (y > y1) continue;
        const i32 cap = y + (i32)FLIGHT_LIFT_MAX;
        while (y < cap && rd.isSolid(x, y + 1, z)) ++y;
        const f32 over = (f32)(y + 1) + FLIGHT_CLEAR - p.y;
        need = std::max(need, over / arcAt(s01));
    }
    return std::min(need, FLIGHT_LIFT_MAX);
}

/// Есть ли у кадра живая цель вообще. У неба, рек и растений её нет:
/// они и есть то, что показано, и рисунок сценария не сдвигается.
bool lively(Beat b) {
    switch (b) {
        case Beat::Village: case Beat::Mining: case Beat::Crafting: case Beat::Items:
        case Beat::Creatures: case Beat::Combat: case Beat::Night:
            return true;
        default:
            return false;
    }
}

/// Живая цель кадра рядом с местом сценария `place`.
bool liveFocus(ecs::Registry& reg, const Cast& cast, Beat beat, const glm::vec3& place, Focus& out) {
    const glm::vec3 hero = cast.hero + glm::vec3(0.f, CHEST, 0.f);
    out.spread = 0.f;
    switch (beat) {
        case Beat::Village:
            // Жители у колодца — кто ближе к площади.
            return crowd<npc::NpcAI>(reg, place, [](ecs::Entity) { return true; }, out);
        case Beat::Creatures:
            // Стадо: мирные твари, а не волк, что ходит поодаль.
            return crowd<mobs::MobTag>(reg, place, [&](ecs::Entity e) {
                const auto* t = reg.get<mobs::MobTag>(e);
                return t && mobs::mobRegistry().get(t->id).category == mobs::MobCategory::Passive;
            }, out);
        case Beat::Mining: case Beat::Items: case Beat::Night:
            // Герой и то, над чем он работает: руда, стол, колодец.
            out.at = glm::mix(place, hero, 0.5f);
            return true;
        case Beat::Crafting:
            out.at = hero;
            return true;
        case Beat::Combat:
            // Оба бойца: пока твари нет — герой, который её ждёт.
            if (alive(reg, cast.foe))
                if (const auto* tf = reg.get<ecs::Transform>(cast.foe)) {
                    const glm::vec3 foe = tf->position + glm::vec3(0.f, CHEST, 0.f);
                    out.at = glm::mix(hero, foe, 0.5f);
                    // Полрасстояния и тело бойца сверху: в кадре оба целиком.
                    out.spread = 0.5f * glm::length(foe - hero) + 0.8f;
                    return true;
                }
            out.at = hero;
            return true;
        default:
            return false;
    }
}

} // namespace

f32 riseToward(f32 rise, f32 goal, f32 len, f32 dt) {
    // Предел угла за кадр: RISE_RATE, а на длинной стреле — RISE_SPEED по
    // дуге. Вверх — быстро, но не скачком в кадр (до 60° разом дёргало
    // камеру, хвосты #181); вниз — плавно, и тоже не быстрее предела:
    // на стреле длиннее ~31 блока (MAX_PULL такое допускает) плавный
    // спуск перешёл бы порог шага глаза testPresentationRuns.
    const f32 step = std::min(RISE_RATE, RISE_SPEED / std::max(len, 1.f)) * std::max(dt, 0.f);
    if (goal > rise) return std::min(goal, rise + step);
    return std::max(goal, rise + std::max(-step, (goal - rise) * follow(FOLLOW_RATE, dt)));
}

void Director::place(world::ChunkManager& world, ecs::Registry& reg, const Cast& cast,
                     u32 shot, f32 local, f32 dt, bool fresh, View& out)
{
    const Shot& sh = shots()[shot];
    const f32 f = std::clamp(local / sh.hold, 0.f, 1.f);
    const glm::vec3 eyeS  = glm::mix(sh.eyeA, sh.eyeB, f);
    const glm::vec3 lookS = glm::mix(sh.lookA, sh.lookB, f);

    // Сдвиг рисунка к цели: не дальше MAX_DRIFT, а цель за FOCUS_REACH
    // — не цель (герой ещё идёт сюда, стадо ушло за холм).
    glm::vec3 want{ 0.f };
    Focus at;
    live_ = lively(sh.beat) && liveFocus(reg, cast, sh.beat, lookS, at) &&
            glm::length(at.at - lookS) <= FOCUS_REACH;
    if (live_) {
        focus_ = at.at;
        want = at.at - lookS;
        const f32 len = glm::length(want);
        if (len > MAX_DRIFT) want *= MAX_DRIFT / len;
    }
    // Цель в твёрдом (середина между бойцами на склоне) — поднять саму
    // цель, а не только сдвиг: иначе догон тянул сдвиг обратно в склон,
    // подъём ниже выталкивал его наверх, и взгляд дёргался пилой
    // (хвосты #181).
    if (lively(sh.beat)) {
        world::VoxelReader rd(world);
        for (int k = 0; k < 8; ++k) {
            const glm::vec3 p = lookS + want;
            if (!rd.isSolid((i32)std::floor(p.x), (i32)std::floor(p.y), (i32)std::floor(p.z))) break;
            want.y = std::floor(p.y) + 1.05f - lookS.y;
        }
    }
    drift_ = fresh ? want : drift_ + (want - drift_) * follow(FOLLOW_RATE, dt);

    // Взгляд — в воздух: середина между бойцами на склоне, путь
    // вдогонку цели через столешницу или гребень уходят в твёрдое, а
    // луч оттуда упирается сразу, и камере не от чего отступать.
    // Подъём остаётся в сдвиге: на следующем кадре не съезжать обратно.
    if (lively(sh.beat)) {
        world::VoxelReader rd(world);
        for (int k = 0; k < 8; ++k) {
            const glm::vec3 p = lookS + drift_;
            if (!rd.isSolid((i32)std::floor(p.x), (i32)std::floor(p.y), (i32)std::floor(p.z))) break;
            drift_.y = std::floor(p.y) + 1.05f - lookS.y;
        }
    }

    // Цель шире кадра — отступить вдоль того же взгляда и подняться:
    // низкий отступ упёрся бы в первый же холм между камерой и целью.
    const glm::vec3 off = eyeS - lookS;
    const f32 offLen = glm::length(off);
    f32 pull = 1.f;
    if (live_ && at.spread > 0.f && offLen > 1e-3f)
        pull = std::clamp((at.spread / std::tan(FRAME_HALF) + 1.f) / offLen, 1.f, MAX_PULL);
    pull_ = fresh ? pull : pull_ + (pull - pull_) * follow(FOLLOW_RATE, dt);

    out.look = lookS + drift_;
    out.eye  = out.look + off * pull_ + glm::vec3(0.f, (pull_ - 1.f) * offLen * 0.5f, 0.f);

    // Стена между целью и камерой: камера поднимается по дуге над
    // целью до первого чистого взгляда — сразу, а опускается плавно.
    // Подходить к цели, как камера игрока, облёту нельзя: холм на
    // пути то заслоняет, то нет, и камера прыгала бы туда-сюда на
    // десяток блоков. Не нашлось чистого и на самом верху — тогда уже
    // ближе к цели (physics::cameraBoom). Рисунки без живой цели
    // сценарий выверил сам, их не трогаем.
    if (lively(sh.beat)) {
        const glm::vec3 back = out.eye - out.look;
        const f32 len = glm::length(back);
        if (len > 1e-3f) {
            const f32 yaw = std::atan2(back.x, back.z);
            const f32 pitch = std::asin(std::clamp(back.y / len, -1.f, 1.f));
            auto dirAt = [&](f32 rise) {
                const f32 p = std::min(pitch + rise, RISE_TOP);
                return glm::vec3(std::cos(p) * std::sin(yaw), std::sin(p), std::cos(p) * std::cos(yaw));
            };
            f32 need = -1.f;
            for (int k = 0; k <= RISE_STEPS; ++k) {
                const f32 rise = (f32)k * RISE_STEP;
                // Чуть дальше глаза: камера — не точка, и блок вплотную
                // к ней лезет в кадр.
                const glm::vec3 d = dirAt(rise);
                if (physics::raycastVoxels(world, out.look, d, len + 0.4f).hit) continue;
                if (physics::raycastVoxels(world, out.look + d * len, glm::vec3(0.f, 1.f, 0.f), HEADROOM).hit)
                    continue;
                need = rise;
                break;
            }
            const f32 goal = need < 0.f ? (f32)RISE_STEPS * RISE_STEP : need;
            rise_ = fresh ? goal : riseToward(rise_, goal, len, dt);
            const glm::vec3 dir = dirAt(rise_);
            // Чистого вида нет ни на какой высоте — стрела к цели короче
            // (cameraBoom). Но не сразу: взгляд, что смещается к толпе,
            // проходит и сквозь дом, и на долю секунды заслонён со всех
            // сторон, — стрела рывком прыгала к цели и обратно, шаг глаза
            // в полтора десятка блоков. Короткий заслон камера пережидает
            // на прежней длине, долгий — подходит ближе.
            blockedFor_ = need < 0.f ? blockedFor_ + std::max(dt, 0.f) : 0.f;
            const bool shorten = need < 0.f && (fresh || blockedFor_ > BLOCKED_GRACE_S);
            out.eye = out.look + dir * (shorten ? physics::cameraBoom(world, out.look, dir, len) : len);
        }
    }

    out.timeOfDay = dayForward(sh.dayA, sh.dayB, f);
    out.cloud   = glm::mix(sh.cloudA, sh.cloudB, f);
    out.rain    = glm::mix(sh.rainA, sh.rainB, f);
    out.rainbow = glm::mix(sh.rainbowA, sh.rainbowB, f);
}

void Director::frame(world::ChunkManager& world, ecs::Registry& reg, const Cast& cast, f32 dt, Sample& s) {
    const u32 n = shotCount();
    const u32 shot = s.shot % n;
    const bool fresh = !have_ || shot != shot_;
    View v;

    if (s.transition) {
        // ---- Перелёт к кадру `shot` ----
        //
        // Начало — где камера стоит сейчас, конец — живое место нового
        // кадра в начале его показа: оно может сдвигаться, пока летим,
        // и камера прилетает туда, где цель окажется.
        const bool start = capture_ || !flying_ || fresh;
        View to;
        place(world, reg, cast, shot, 0.f, dt, fresh, to);
        if (start) from_ = have_ ? last_ : to;

        const f32 T = transitionAfter((shot + n - 1) % n);
        const f32 s01 = std::clamp((s.local + T) / T, 0.f, 1.f);
        const f32 u = smooth(s01);

        v.eye = glm::mix(from_.eye, to.eye, u);
        // Дугой вверх, как в сценарии, — и не ниже того, что стоит на
        // пути: скалы, дома, холма. Подъём считается в начале
        // перелёта; дальше конец пути движется за целью, и подъём только
        // растёт, и не скачком (FLIGHT_LIFT_GROW).
        const f32 dist = glm::length(to.eye - from_.eye);
        const f32 lift = std::max(std::clamp(dist * 0.18f, 0.f, 18.f), clearLift(world, from_.eye, to.eye));
        if (start) lift_ = lift;
        else if (lift > lift_) lift_ = std::min(lift, lift_ + FLIGHT_LIFT_GROW * dt);
        v.eye.y += lift_ * arcAt(s01);
        // Концы пути подъём не смотрит (clearLift), и спуск к кадру мимо
        // свеса кровли проходил сквозь солому. Камера в твёрдом — над
        // ним: на блок-два, а не дугой в десятки.
        {
            world::VoxelReader rd(world);
            for (int k = 0; k < 4; ++k) {
                const i32 x = (i32)std::floor(v.eye.x), y = (i32)std::floor(v.eye.y),
                          z = (i32)std::floor(v.eye.z);
                if (!world.isReadyAt(x, z) || !rd.isSolid(x, y, z)) break;
                v.eye.y = (f32)y + 1.05f;
            }
        }

        // Взгляд поворачивается углом по кратчайшей дуге, а не ведётся
        // точкой — то же правило, что у перехода сценария (turnLook).
        v.look = turnLook(from_.eye, from_.look, to.eye, to.look, v.eye, u);

        // Небо — от того, что было видно, к небу кадра: после «Далее»
        // из ночи в день — через рассвет, а не вспышкой.
        v.timeOfDay = dayForward(from_.timeOfDay, to.timeOfDay, u);
        v.cloud   = glm::mix(from_.cloud, to.cloud, u);
        v.rain    = glm::mix(from_.rain, to.rain, u);
        v.rainbow = glm::mix(from_.rainbow, to.rainbow, u);
        flying_ = true;
    } else {
        place(world, reg, cast, shot, s.local, dt, fresh, v);
        flying_ = false;
    }

    capture_ = false;
    shot_ = shot;
    have_ = true;
    last_ = v;

    s.eye = v.eye;
    s.look = v.look;
    lookAngles(s.eye, s.look, s.yaw, s.pitch);
    s.timeOfDay = v.timeOfDay;
    s.cloud = v.cloud;
    s.rain = v.rain;
    s.rainbow = v.rainbow;
}

} // namespace present
