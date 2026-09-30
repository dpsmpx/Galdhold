/**
 * @file palette.cpp
 * @brief Полигон: своя палитра блоков из polygon/data/content/palette.toml.
 */
#include "palette.h"
#include "core/log.h"
#include "data/toml.h"
#include "world/block.h"
#include <deque>
#include <string>

namespace polygon {

namespace {

Palette gPalette;

world::BlockDef readBlock(data::Table& t, data::Errors& err) {
    world::BlockDef d{};
    // Подпись живёт до конца процесса: реестр блоков хранит указатель,
    // а дек не двигает прежние строки, добавляя новые.
    static std::deque<std::string> names;
    names.push_back(t.string("name", err));
    d.name = names.back().c_str();

    const bool solid = t.boolean("solid", true, err);
    const world::Liquid liquid = (world::Liquid)t.choice(
        "liquid", { "none", "water", "lava" }, (u32)world::Liquid::None, err);
    const i64 light = t.integer("light", 0, err);
    if (light < 0 || light > 15) t.fail(err, "light", "свечение — от 0 до 15");

    d.colorTop    = t.color("top", err);
    d.colorSide   = t.has("side")   ? t.color("side", err)   : d.colorTop;
    d.colorBottom = t.has("bottom") ? t.color("bottom", err) : d.colorSide;

    d.isSolid      = solid;
    d.hasCollision = solid;
    d.liquid       = liquid;
    d.isEmissive   = light > 0;
    d.emitsLight   = light > 0;
    d.lightLevel   = (u8)light;
    // Сквозь блок видно — мешер не склеивает его грани с соседями.
    d.isTransparent = world::isSeeThrough(d) || liquid != world::Liquid::None;

    const i64 jitter = t.integer("jitter", 0, err);
    if (jitter < 0 || jitter > 3) t.fail(err, "jitter", "крапчатость — от 0 до 3");
    d.colorJitter = (u8)(jitter & 3);
    d.hardness = t.number("hardness", 1.f, err);
    d.footing = (world::Footing)t.choice("footing", { "never", "ground", "built" },
                                         (u32)world::Footing::Never, err);
    t.finish(err);
    return d;
}

} // namespace

bool loadPalette(const platform::Assets& assets, data::Errors& err) {
    const usize before = err.count();
    data::Document doc;
    if (!doc.load(assets, "content/palette.toml", err)) return false;
    data::Table root = doc.root();

    struct Want { const char* key; u16* slot; };
    Palette p;
    const Want wants[] = {
        { "tile_light", &p.tileLight }, { "tile_dark", &p.tileDark },
        { "rock", &p.rock }, { "turf", &p.turf }, { "soil", &p.soil },
        { "glass", &p.glass }, { "water", &p.water }, { "lamp", &p.lamp },
        { "mark_red", &p.markRed }, { "mark_blue", &p.markBlue },
        { "bedrock", &p.bedrock },
    };

    world::BlockRegistry& reg = world::blocks();
    bool used[world::BlockRegistry::MAX_BLOCKS] = {};
    for (const std::string& k : root.keys()) {
        data::Table t = root.table(k, err);
        if (!t.valid()) continue;
        const i64 id = t.integer("id", err);
        if (id < 1 || id >= (i64)world::BlockRegistry::MAX_BLOCKS) {
            t.fail(err, "id", "номер блока — от 1: 0 у движка занят воздухом");
            continue;
        }
        if (used[id]) {
            t.fail(err, "id", "этот номер уже занят другим блоком");
            continue;
        }
        used[id] = true;
        reg.registerBlock((u16)id, readBlock(t, err));
        for (const Want& w : wants)
            if (k == w.key) *w.slot = (u16)id;
    }
    for (const Want& w : wants)
        if (*w.slot == 0)
            err.add(doc.name() + ": блока [" + w.key + "] нет, а тестовым мирам он нужен");

    gPalette = p;
    const bool ok = err.count() == before;
    LOGI("полигон: палитра из %s — %u блоков%s", doc.name().c_str(), reg.count() - 1,
         ok ? "" : ", с ошибками");
    return ok;
}

const Palette& palette() { return gPalette; }

} // namespace polygon
