/**
 * @file rig.h
 * @brief Оснастка сущности: иерархия частей и поза.
 */
#pragma once
#include "../core/types.h"
#include "../core/orientation.h"
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <algorithm>
#include <cmath>

namespace entity {

// ============================================================
// Зачем это есть
// ============================================================
//
// Прежняя оснастка была плоским списком коробок со смещением от
// начала сущности. Ни родителя, ни собственной системы координат у
// части. Собрать «торс → бедро → голень» было не на чем, и анимация
// СДВИГАЛА коробку вперёд-назад вместо поворота в суставе: нога ехала
// параллельно себе, отсюда «плывущая» походка.
//
// Причина была глубже лени. Формат инстанса нёс ровно один угол на
// всю коробку — повёрнутую конечность он физически не мог выразить.
// Поэтому вместе с иерархией меняется и формат: часть получает
// кватернион.

constexpr u8 MAX_PARTS = 20;

/// Что это за часть. Нужно анимации: она вращает суставы по роли, а
/// не по номеру, и одна и та же походка ложится на разные скелеты.
enum class PartRole : u8 {
    Root = 0,     ///< таз/корпус целиком
    Torso,
    Head,
    Ear,
    Snout,
    UpperArmL, UpperArmR,
    LowerArmL, LowerArmR,
    HandL,     HandR,
    UpperLegFL, UpperLegFR, UpperLegBL, UpperLegBR,
    LowerLegFL, LowerLegFR, LowerLegBL, LowerLegBR,
    Tail,
    Wing,
    Horn,
    Prop,         ///< оружие, поклажа — крепится, но не анимируется
    Count
};

// ============================================================
// Облик: что нарисовано на частях вокселями
// ============================================================
//
// Часть рисуется воксельной моделью (entity::partModel), и её цвет —
// только заливка. Глаза, копыта, пояс, руно — это узор, а узор
// принадлежит ВИДУ, а не части: глаза у овцы и у волка рисует одно
// и то же правило, отличаются цвет и форма головы. Поэтому облик
// описан один раз на оснастку, а часть получает свой узор по роли.

/// Что нарисовано на голове (у комка — прямо на теле).
enum class Face : u8 {
    None = 0,
    Human,     ///< глаза, рот, волосы
    Skull,     ///< пустые глазницы, провал носа, оскал
    Beast,     ///< глаза по бокам головы
    Bird,      ///< глаза по бокам и гребешок
    Blob,      ///< глаза и рот прямо на теле
};

/// Узор туловища.
enum class Coat : u8 {
    Plain = 0,
    Belted,    ///< рубаха: пояс и вырез ворота
    Wool,      ///< руно клочьями, неровные края
    Patched,   ///< крупные пятна
    Ridge,     ///< гребень по хребту и светлое брюхо
    Ribs,      ///< рёбра и хребет
    Stone,     ///< камень: пятна и трещины
};

/// Что на концах ног.
enum class Feet : u8 { Plain = 0, Boots, Hooves, Paws, Talons };

struct Look {
    Face face = Face::None;
    Coat coat = Coat::Plain;
    Feet feet = Feet::Plain;
    u32 eye      = 0x1C1A20FFu;  ///< зрачок; светящиеся глаза — светлым
    u32 hair     = 0;            ///< 0 — волос нет
    u32 mark     = 0;            ///< второй цвет узора: пояс, пятна, гребень
    u32 feetColor = 0;           ///< копыта, сапоги; 0 — темнее самой ноги
    u32 hands    = 0;            ///< кисти двуногого; 0 — рука до конца в рукаве
    u32 tailTip  = 0;            ///< кончик хвоста; 0 — как сам хвост
    u32 nose     = 0;            ///< пятачок: передняя грань морды; 0 — как морда
};

/// Часть оснастки.
///
/// `pivot` — положение СУСТАВА в системе родителя. Вокруг него часть
/// и вращается. `boxOffset` — смещение центра коробки от сустава:
/// бедро вращается у таза, а коробка бедра висит ниже.
struct Part {
    i8        parent    = -1;      ///< -1 — крепится к корню сущности
    PartRole  role      = PartRole::Root;
    glm::vec3 pivot{0};
    glm::vec3 boxOffset{0};
    glm::vec3 size{0};
    u32       color     = 0xFFFFFFFFu;
    /// Часть без коробки (чистый сустав) не рисуется.
    bool visible = true;
};

/// Поза — поворот каждого сустава в системе родителя.
///
/// Углы, а не кватернионы: анимация задаёт качание в одной плоскости,
/// и три угла читаются человеком, а четыре компоненты кватерниона —
/// нет.
struct Pose {
    glm::vec3 euler[MAX_PARTS]{};   ///< pitch (X), yaw (Y), roll (Z)

    void clear() {
        for (u8 i = 0; i < MAX_PARTS; ++i) euler[i] = glm::vec3(0.f);
    }
};

/// Оснастка — описание, общее для всех особей вида.
struct Rig {
    Part parts[MAX_PARTS]{};
    u8   count = 0;

    /// На сколько поднять оснастку, чтобы она встала на опору.
    ///
    /// Начало сущности совпадает с точкой опоры: контроллер ставит
    /// position.y ровно на пол. Значит низ модели в покое обязан быть
    /// у нуля — и сборщик оснастки выводит это значение из геометрии,
    /// одним правилом для всех видов. Плоские определения выдерживали
    /// его не везде: Каменный страж стоял по щиколотку в полу.
    ///
    /// Летающие и плавающие переопределяют поле явно, после сборки.
    /// Это единственное законное место для такой поправки: подгонять
    /// высоту в рендере нельзя.
    f32 groundOffset = 0.f;

    /// Путь, который модель проходит за полный цикл шага, метры.
    ///
    /// Свойство модели, а не состояния: у курицы и у коровы он разный
    /// просто потому, что ноги разной длины. Выводится из геометрии
    /// при сборке оснастки, чтобы фазу шага можно было считать путём,
    /// а не подбирать множитель к времени.
    f32 strideLength = 1.6f;

    /// Поза покоя — постоянный наклон суставов модели.
    ///
    /// Висячее ухо, поднятый хвост, склонённая шея — это НАКЛОН
    /// СУСТАВА, а не другая коробка. Разница видна в движении: поза
    /// покоя качается вместе со всем остальным, а вторая коробка
    /// стояла бы неподвижно.
    ///
    /// Анимация кладётся ПОВЕРХ этой позы, а не вместо неё.
    Pose rest{};

    /// Поправка ориентации модели, если её «вперёд» не совпадает с +Z.
    ///
    /// Единственное законное место для такой поправки. Прятать её в
    /// рендере или в ИИ нельзя: именно так и появляются «этому мобу
    /// +90 градусов».
    f32 modelYawOffset = 0.f;

    /// Облик: глаза, копыта, пояс. См. Look.
    Look look{};

    /// Какая часть держит предмет: в нижнем конце её коробки — кисть.
    /// -1 — держать нечем (зверь, комок).
    ///
    /// Оружие в оснастку не вшито. Раньше оно было частью скелета —
    /// серой коробкой заданной длины, — и у игрока его не было вовсе:
    /// то, что у него в руке, меняется посреди игры, а оснастка
    /// строится один раз. Теперь в руке рисуется модель самого
    /// предмета, та же, что лежит на земле, — и у стражника, и у
    /// игрока.
    i8 hand = -1;

    u8 add(const Part& p) {
        if (count >= MAX_PARTS) return (u8)(count - 1);
        parts[count] = p;
        return count++;
    }
};

/// Разрешённая часть: где коробка в мире и как повёрнута.
struct ResolvedPart {
    glm::vec3 center{0};
    glm::vec3 size{0};
    glm::quat rot{1, 0, 0, 0};
    u32       color = 0xFFFFFFFFu;
};

/// Кватернион сустава из углов позы.
inline glm::quat jointRotation(const glm::vec3& e) {
    // Порядок Y→X→Z: сначала разворот, потом качание, потом наклон.
    // Для конечностей значим только X, поэтому порядок почти не
    // виден; для головы важно, чтобы разворот шёл первым.
    return glm::angleAxis(e.y, glm::vec3(0, 1, 0)) *
           glm::angleAxis(e.x, glm::vec3(1, 0, 0)) *
           glm::angleAxis(e.z, glm::vec3(0, 0, 1));
}

/// Собрать позу в мировые коробки.
///
/// Части обязаны идти так, чтобы родитель стоял РАНЬШЕ ребёнка —
/// тогда обход в один проход, без рекурсии и без сортировки. За этим
/// следит проверка.
///
/// Возвращает число заполненных элементов `out`.
inline u8 resolve(const Rig& rig, const Pose& pose,
                  const glm::vec3& rootPos, f32 rootYaw,
                  ResolvedPart* out, u8 outMax)
{
    glm::quat worldRot[MAX_PARTS];
    glm::vec3 worldPivot[MAX_PARTS];

    const glm::quat base =
        glm::angleAxis(rootYaw + rig.modelYawOffset, glm::vec3(0, 1, 0));
    const glm::vec3 origin = rootPos + glm::vec3(0.f, rig.groundOffset, 0.f);

    u8 written = 0;
    for (u8 i = 0; i < rig.count && i < MAX_PARTS; ++i) {
        const Part& p = rig.parts[i];

        const glm::quat parentRot = (p.parent >= 0 && p.parent < (i8)i)
                                  ? worldRot[p.parent] : base;
        const glm::vec3 parentPos = (p.parent >= 0 && p.parent < (i8)i)
                                  ? worldPivot[p.parent] : origin;

        worldRot[i]   = parentRot * jointRotation(pose.euler[i]);
        worldPivot[i] = parentPos + parentRot * p.pivot;

        if (!p.visible || written >= outMax) continue;
        out[written].center = worldPivot[i] + worldRot[i] * p.boxOffset;
        out[written].size   = p.size;
        out[written].rot    = worldRot[i];
        out[written].color  = p.color;
        ++written;
    }
    return written;
}

/// Привести геометрию оснастки к целым вокселям модели.
///
/// Каждая видимая часть рисуется воксельной моделью, а у модели не
/// бывает дробного числа вокселей: коробка в 0.37 блока — это 11.84
/// вокселя, и нарисовать её нечем. Здесь каждая коробка в позе без
/// поворотов получает углы на решётке вокселя, отсчитанной от начала
/// сущности. Округляются УГЛЫ, а не размер: части, сходившиеся в одной
/// точке (торс и голова, бедро и голень), сходятся и после, — округли
/// размер и середину по отдельности, и между ними откроется щель в
/// воксель.
///
/// Суставы не трогаются: часть вращается вокруг того же места, что и
/// раньше, — меняется только, где висит её коробка.
inline void voxelize(Rig& rig, f32 vs) {
    glm::vec3 pivot[MAX_PARTS];
    for (u8 i = 0; i < rig.count && i < MAX_PARTS; ++i) {
        Part& p = rig.parts[i];
        const glm::vec3 base = (p.parent >= 0 && p.parent < (i8)i)
                             ? pivot[p.parent] : glm::vec3(0.f);
        pivot[i] = base + p.pivot;
        if (!p.visible) continue;

        const glm::vec3 c = pivot[i] + p.boxOffset;
        glm::vec3 lo = c - p.size * 0.5f;
        glm::vec3 hi = c + p.size * 0.5f;
        for (int a = 0; a < 3; ++a) {
            const f32 l = std::round(lo[a] / vs) * vs;
            f32 h = std::round(hi[a] / vs) * vs;
            // Тоньше вокселя части не бывает: иначе её нет вовсе.
            if (h - l < vs * 0.5f) h = l + vs;
            lo[a] = l;
            hi[a] = h;
        }
        p.size      = hi - lo;
        p.boxOffset = (lo + hi) * 0.5f - pivot[i];
    }
}

/// Сколько вокселей в части по каждой оси. Часть после voxelize —
/// целое число вокселей; округление здесь снимает только погрешность
/// сложения.
inline glm::ivec3 voxelDims(const Part& p, f32 vs) {
    return glm::ivec3(std::max(1, (int)std::lround(p.size.x / vs)),
                      std::max(1, (int)std::lround(p.size.y / vs)),
                      std::max(1, (int)std::lround(p.size.z / vs)));
}

/// Где кисть и как она повёрнута в позе: нижний конец коробки части
/// `rig.hand` по её собственной оси −Y.
struct Grip {
    bool      valid = false;
    glm::vec3 pos{0};
    glm::quat rot{1, 0, 0, 0};
};

inline Grip resolveGrip(const Rig& rig, const Pose& pose,
                        const glm::vec3& rootPos, f32 rootYaw)
{
    Grip g;
    if (rig.hand < 0 || rig.hand >= (i8)rig.count) return g;

    const glm::quat base =
        glm::angleAxis(rootYaw + rig.modelYawOffset, glm::vec3(0, 1, 0));
    const glm::vec3 origin = rootPos + glm::vec3(0.f, rig.groundOffset, 0.f);

    glm::quat rot[MAX_PARTS];
    glm::vec3 piv[MAX_PARTS];
    for (u8 i = 0; i <= (u8)rig.hand; ++i) {
        const Part& p = rig.parts[i];
        const bool hasParent = p.parent >= 0 && p.parent < (i8)i;
        const glm::quat pr = hasParent ? rot[p.parent] : base;
        const glm::vec3 pp = hasParent ? piv[p.parent] : origin;
        rot[i] = pr * jointRotation(pose.euler[i]);
        piv[i] = pp + pr * p.pivot;
    }
    const Part& h = rig.parts[rig.hand];
    g.valid = true;
    g.rot   = rot[rig.hand];
    g.pos   = piv[rig.hand] +
              g.rot * (h.boxOffset - glm::vec3(0.f, h.size.y * 0.5f, 0.f));
    return g;
}

/// Верхняя точка оснастки в позе — для сверки с ростом коллайдера.
///
/// Считает по МАКУШКЕ, то есть с ушами и рогами: силуэт — это то, что
/// видно, а не то, что осталось после вычитания примет.
inline f32 highestPoint(const Rig& rig, const Pose& pose, f32 rootYaw) {
    ResolvedPart tmp[MAX_PARTS];
    const u8 n = resolve(rig, pose, glm::vec3(0.f), rootYaw, tmp, MAX_PARTS);
    f32 hi = 0.f;
    for (u8 i = 0; i < n; ++i) {
        const glm::vec3 h = tmp[i].size * 0.5f;
        f32 ext = 0.f;
        for (int sx = -1; sx <= 1; sx += 2)
        for (int sy = -1; sy <= 1; sy += 2)
        for (int sz = -1; sz <= 1; sz += 2) {
            const glm::vec3 c = tmp[i].rot *
                glm::vec3(h.x * (f32)sx, h.y * (f32)sy, h.z * (f32)sz);
            if (c.y > ext) ext = c.y;
        }
        const f32 top = tmp[i].center.y + ext;
        if (i == 0 || top > hi) hi = top;
    }
    return hi;
}

/// Нижняя точка оснастки в позе — для проверки опоры.
inline f32 lowestPoint(const Rig& rig, const Pose& pose, f32 rootYaw) {
    ResolvedPart tmp[MAX_PARTS];
    const u8 n = resolve(rig, pose, glm::vec3(0.f), rootYaw, tmp, MAX_PARTS);
    f32 lo = 0.f;
    bool first = true;
    for (u8 i = 0; i < n; ++i) {
        // Коробка повёрнута, поэтому берём её габарит по Y честно.
        const glm::vec3 h = tmp[i].size * 0.5f;
        f32 ext = 0.f;
        for (int sx = -1; sx <= 1; sx += 2)
        for (int sy = -1; sy <= 1; sy += 2)
        for (int sz = -1; sz <= 1; sz += 2) {
            const glm::vec3 c = tmp[i].rot *
                glm::vec3(h.x * (f32)sx, h.y * (f32)sy, h.z * (f32)sz);
            if (c.y < ext) ext = c.y;
        }
        const f32 bottom = tmp[i].center.y + ext;
        if (first || bottom < lo) { lo = bottom; first = false; }
    }
    return lo;
}

/// Длина шага по геометрии оснастки.
///
/// Шаг соразмерен ноге: у курицы и у коровы он разный просто потому,
/// что ноги разной длины. За полный цикл нога делает два шага, каждый
/// примерно в 0.8 своей длины — отсюда множитель.
inline f32 strideFromLegs(const Rig& rig) {
    f32 hip = 0.f;
    Pose rest;
    ResolvedPart p[MAX_PARTS];
    const u8 n = resolve(rig, rest, glm::vec3(0.f), 0.f, p, MAX_PARTS);
    u8 w = 0;
    for (u8 i = 0; i < rig.count && w < n; ++i) {
        if (!rig.parts[i].visible) continue;
        switch (rig.parts[i].role) {
            case PartRole::UpperLegFL: case PartRole::UpperLegFR:
            case PartRole::UpperLegBL: case PartRole::UpperLegBR:
                hip = std::max(hip, p[w].center.y + p[w].size.y * 0.5f);
                break;
            default: break;
        }
        ++w;
    }
    // Оснастка без ног (рыба, призрак) — шага у неё нет, но делить на
    // ноль нельзя: берём заметную величину.
    if (hip < 0.05f) return 1.6f;
    return hip * 1.6f;
}

} // namespace entity
