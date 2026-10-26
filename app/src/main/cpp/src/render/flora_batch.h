/**
 * @file flora_batch.h
 * @brief Рендер: сборка кадра растений — экземпляры по мешам, без видеокарты.
 *
 * Растение в чанке — запись в десять байт (world::FloraInstance), а
 * модель у вида одна на весь мир (render/flora_catalog.h). Кадр
 * собирается так: по видимым чанкам записи превращаются в экземпляры
 * по 20 байт, экземпляры раскладываются по мешам (модель × ступень
 * детальности), и каждый меш рисуется одним вызовом на все свои
 * экземпляры (render/flora_renderer.h).
 *
 * Мелочь видна вблизи, деревья — до тумана: у каждого класса своя
 * дальность, и за ней записи класса даже не перебираются (в чанке они
 * лежат по классам). У границы дальности трава и цветы не выскакивают
 * из земли разом, а вырастают — размер плавно идёт от нуля.
 */
#pragma once
#include "../core/types.h"
#include "../world/flora_kinds.h"
#include "../config/graphics.h"
#include "../world/block_light.h"
#include <glm/glm.hpp>
#include <vector>

namespace render {

/// Экземпляр растения на видеокарте: 20 байт.
struct FloraGpuInstance {
    glm::vec3 pos;      ///< основание модели в мире
    /// Байты в порядке чтения видеокартой: поворот (доля оборота),
    /// размер (доля FLORA_MAX_SCALE), гибкость на ветру, оттенок.
    u32       params;
    /// Свет светильников из сетки (ROADMAP 3.5.10): r, g, b — корень из
    /// линейной яркости, как у вершины мира (render::VoxelLight); 0 —
    /// растение в темноте или чанк без света.
    u32       light = 0;
};
static_assert(sizeof(FloraGpuInstance) == 20);

/// Наибольший размер экземпляра: байт размера — его доля. Совпадает
/// с MAX_SCALE в shaders/flora.vert.
constexpr f32 FLORA_MAX_SCALE = 1.5f;

/// Дальности по классам, в блоках по горизонтали: до какой видно и
/// где меняются ступени детальности.
struct FloraRange {
    f32 visible;
    f32 lod1;   ///< дальше — вторая ступень
    f32 lod2;   ///< дальше — третья
    f32 lod3;   ///< дальше — четвёртая
};
constexpr FloraRange FLORA_RANGES[(u32)world::FloraClass::Count] = {
    { 1e9f, 22.f, 60.f, 130.f },   // деревья — до тумана
    { 64.f, 24.f, 1e9f, 1e9f  },   // кусты, камни, коряги
    { 40.f, 18.f, 1e9f, 1e9f  },   // трава, цветы, камешки
};

/// Качество растительности и детализация объектов (config/graphics.h)
/// — в числа для сборки кадра.
///
/// Растительность меняет, СКОЛЬКО растений рисуется: дальность и
/// густоту подлеска и мелочи. Детализация — насколько подробна каждая
/// модель: ступени детальности наступают ближе. Генерация мира не
/// меняется ни тем, ни другим: те же записи в чанках, другое их
/// прочтение.
struct FloraQuality {
    /// Множитель дальности по классам (деревья, подлесок, мелочь).
    f32  range[(u32)world::FloraClass::Count]   = { 1.f, 1.f, 1.f };
    /// Доля экземпляров по классам. Отбор стабилен — по месту растения,
    /// а не по кадру: прорежённая трава не мерцает.
    f32  density[(u32)world::FloraClass::Count] = { 1.f, 1.f, 1.f };
    /// Множитель расстояний ступеней детальности (< 1 — грубее ближе).
    f32  lodScale = 1.f;
    /// Карта теней — той же ступенью, что кадр («Полные тени растений»,
    /// GraphicsSettings::shadowFlora); иначе — на ступень грубее.
    bool shadowSameLod = false;
    /// lodScale без ступеней: первая ступень дальше любой дальности.
    /// Конечное число, а не бесконечность: сборка — с -ffast-math.
    static constexpr f32 LOD_OFF = 1e6f;
};

/// Правило одно на игру и тесты. VegetationQuality::Off гасит подлесок
/// и мелочь, но НЕ деревья: у дерева в сетке мира есть ствол из
/// невидимых твёрдых блоков, и дерево без модели было бы невидимой
/// стеной, в которую упирается игрок.
/// `lodDistance` — где кончается полная детальность, метров
/// (GraphicsSettings::lodDistance); по умолчанию — прежнее расстояние,
/// ступени — как были. `far` — «Растительность дальше» (подлесок и
/// мелочь в FLORA_FAR_SCALE раз дальше), `shadowFull` — «Полные тени
/// растений» (ROADMAP 3.5.1).
FloraQuality floraQuality(config::VegetationQuality v, config::ObjectDetail d,
                          i32 lodDistance = config::LOD_DISTANCE_BASE, bool far = false,
                          bool shadowFull = false);

/// Сборка кадра без видеокарты — отдельно, чтобы проверять.
class FloraBatch {
public:
    struct Draw { u32 mesh = 0, first = 0, count = 0; };

    /// Предел экземпляров на кадр: страховка от неожиданно густого
    /// леса, а не рабочая граница (обычный кадр — единицы тысяч).
    static constexpr u32 MAX_INSTANCES = 1u << 16;

    void begin(const glm::vec3& camera, const FloraQuality& q = FloraQuality{});
    /// Кадр для карты теней: только деревья и подлесок (мелочь тени,
    /// видимой с высоты карты, не даёт), до range блоков от камеры, на
    /// ступень грубее — карта теней мельче экрана.
    void beginShadow(const glm::vec3& camera, f32 range, const FloraQuality& q = FloraQuality{});
    /// Снимок без перспективы (render/iso_snapshot.h): блок на картинке
    /// одного размера везде, и расстояние до камеры не значит ничего.
    /// Рисуется всё, что дали, без дальности и без «вырастания» у её
    /// границы; ступень детальности — по размеру вокселя в пикселях
    /// (orthoLod). Предел экземпляров — ORTHO_MAX_INSTANCES.
    void beginOrtho(f32 pixelsPerBlock);

    /// Воксель мельче стольких пикселей — берётся ступень крупнее:
    /// вокселя в долю пикселя на снимке не различить, а стоит он как
    /// любой другой.
    static constexpr f32 ORTHO_MIN_VOXEL_PX = 1.5f;
    /// Снимок берёт территорию до 512 блоков в сторону целиком: трава
    /// там считается сотнями тысяч, а не тысячами, как в кадре.
    static constexpr u32 ORTHO_MAX_INSTANCES = 1u << 21;
    /// Ступень вида на снимке с таким масштабом.
    static u32 orthoLod(world::FloraKind k, f32 pixelsPerBlock);
    /// Где стоит основание растения в мире: дерево — ровно на своём
    /// стволе, мелочь сдвинута внутри блока. origin — угол чанка.
    static glm::vec3 basePosition(const glm::vec3& origin, const world::FloraInstance& f);
    /// Растения чанка с началом origin (мировые координаты угла).
    /// light — свет у каждого растения по порядку (ChunkMesh::floraLight);
    /// nullptr или пусто — без света.
    void addChunk(const glm::vec3& origin, const std::vector<world::FloraInstance>& list,
                  const std::vector<world::CornerLight>* light = nullptr);
    /// Разложить по мешам. meshQuads — квадов в каждом меше (номер
    /// модели * FLORA_LODS + ступень): пустые меши
    /// пропускаются, сумма идёт в сводку. nullptr — не пропускать.
    void finish(const std::vector<u32>* meshQuads);

    const std::vector<FloraGpuInstance>& instances() const { return sorted_; }
    const std::vector<Draw>& draws() const { return draws_; }
    u32 quads() const { return quads_; }

private:
    glm::vec3 camera_{0.f};
    FloraQuality quality_{};
    bool shadow_ = false;
    f32  shadowRange_ = 0.f;
    bool ortho_ = false;
    f32  orthoPx_ = 0.f;
    struct Pending { u32 key; FloraGpuInstance inst; };
    std::vector<Pending> pending_;
    std::vector<u32> counts_;   ///< начало каждого ключа; последний — всего
    std::vector<u32> cursor_;
    std::vector<FloraGpuInstance> sorted_;
    std::vector<Draw> draws_;
    u32 quads_ = 0;
};

} // namespace render
