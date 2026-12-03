#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>

namespace kohan {

// Exact 60-byte configuration copied by retail RandomMap::Generate
// (FUN_004d4a51). The on-disk representation is little-endian and appears
// verbatim in TGF BHDR headers immediately before the eight player slots.
struct RetailRandomMapSettings {
    static constexpr std::size_t kSerializedSize = 60;

    std::uint16_t mapSize = 64;
    std::uint16_t climate = 0;
    std::uint32_t seed = 0;
    std::uint32_t placeFeatures = 1;
    float water = 15.0f;
    float mountains = 5.0f;
    // UI order: grass, rough, forest, jungle, desert, hills.
    std::array<float, 6> terrainWeights{{50.0f, 20.0f, 40.0f, 0.0f, 20.0f, 30.0f}};
    std::uint32_t generateScenario = 1;
    std::uint32_t mineDensity = 1;
    std::uint32_t neutralCityDensity = 1;
    std::uint32_t lairDensity = 1;

    // The three scenario-density sliders take 0..3, not 0..2. KESİN, from the
    // shipped UI definition plus the widget constructor:
    //
    //   InterfaceData/GENERATORSETTINGS.INI  [ScrollMines]/[ScrollLairs]/
    //   [ScrollCities]  ->  Steps=3
    //   FUN_004692ff (0x004692ff): a scroll button with `Steps` > 0 takes the
    //     Steps branch and calls FUN_0046ab6b(this, 0, Steps, 1, 1)
    //   FUN_0046ab6b (0x0046ab6b): writes +0xA4 = lower = 0, +0xA6 = upper =
    //     Steps, and clamps the current value into [lower, upper]
    //
    // so the reachable values are 0, 1, 2 AND 3. The generator agrees: the
    // three density tables the count accessors index with NO bounds check -
    // FUN_00513117 `fmuls 0x5DBBD8(,eax,4)` (mines, settings+0x30),
    // FUN_00513197 `fmuls 0x5DBBF0(,eax,4)` (settings+0x34) and
    // FUN_0051314e `fmuls 0x5DBBE4(,eax,4)` (settings+0x38) - each carry four
    // initialised floats, {0,1,2,3.5}, {3.5,1.5,2.5,4} and {4,1,1.5,3}, and
    // index 0 is dead because every accessor returns 0 when the field is 0.
    // Index 3 is the top slider position, not an overrun.
    //
    // Capping this at 2 rejected films/zone.TGF's settings block outright
    // (mineDensity=3, the slider at maximum). The film then got a substitute
    // world, the bootstrap allocator was never seeded, and all 78 recorded
    // handles resolved NeverAllocated. Every other retail film in the repo
    // records 2, which is why the wrong bound survived. StepSize/PageSize
    // sliders (Water 0..30, Mountains 0..10) keep their own INI bounds below.
    static constexpr std::uint32_t kMaxDensitySlider = 3;

    bool isPlausible() const {
        const bool validSize = mapSize == 0 || mapSize == 64 || mapSize == 96 ||
                               mapSize == 128 || mapSize == 160 || mapSize == 192 ||
                               mapSize == 256 || mapSize == 320;
        if (!validSize || climate > 5 || placeFeatures > 1 || generateScenario > 1 ||
            mineDensity > kMaxDensitySlider ||
            neutralCityDensity > kMaxDensitySlider ||
            lairDensity > kMaxDensitySlider)
            return false;
        if (!std::isfinite(water) || !std::isfinite(mountains) ||
            water < 0.0f || water > 30.0f || mountains < 0.0f || mountains > 10.0f)
            return false;
        for (float value : terrainWeights) {
            if (!std::isfinite(value) || value < 0.0f || value > 100.0f)
                return false;
        }
        return true;
    }
};

inline std::uint16_t RetailReadU16LE(const std::uint8_t* p) {
    return static_cast<std::uint16_t>(p[0]) |
           static_cast<std::uint16_t>(p[1] << 8);
}

inline std::uint32_t RetailReadU32LE(const std::uint8_t* p) {
    return static_cast<std::uint32_t>(p[0]) |
           (static_cast<std::uint32_t>(p[1]) << 8) |
           (static_cast<std::uint32_t>(p[2]) << 16) |
           (static_cast<std::uint32_t>(p[3]) << 24);
}

inline float RetailReadF32LE(const std::uint8_t* p) {
    const std::uint32_t bits = RetailReadU32LE(p);
    float value = 0.0f;
    static_assert(sizeof(value) == sizeof(bits), "retail float must be 32-bit");
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

inline bool DecodeRetailRandomMapSettings(const std::uint8_t* bytes,
                                          std::size_t size,
                                          RetailRandomMapSettings& out) {
    if (!bytes || size < RetailRandomMapSettings::kSerializedSize)
        return false;
    RetailRandomMapSettings decoded;
    decoded.mapSize = RetailReadU16LE(bytes + 0);
    decoded.climate = RetailReadU16LE(bytes + 2);
    decoded.seed = RetailReadU32LE(bytes + 4);
    decoded.placeFeatures = RetailReadU32LE(bytes + 8);
    decoded.water = RetailReadF32LE(bytes + 12);
    decoded.mountains = RetailReadF32LE(bytes + 16);
    for (std::size_t i = 0; i < decoded.terrainWeights.size(); ++i)
        decoded.terrainWeights[i] = RetailReadF32LE(bytes + 20 + i * 4);
    decoded.generateScenario = RetailReadU32LE(bytes + 44);
    decoded.mineDensity = RetailReadU32LE(bytes + 48);
    decoded.neutralCityDensity = RetailReadU32LE(bytes + 52);
    decoded.lairDensity = RetailReadU32LE(bytes + 56);
    if (!decoded.isPlausible())
        return false;
    out = decoded;
    return true;
}

// Retail's global RNG (FUN_005552ba/FUN_0055528b). operator() returns bits
// 16..47 of the full 64-bit LCG result; the low 32 bits become the next state.
class RetailRandomRng {
public:
    using result_type = std::uint32_t;
    static constexpr result_type min() { return 0; }
    static constexpr result_type max() { return std::numeric_limits<result_type>::max(); }

    explicit RetailRandomRng(std::uint32_t seed = 0) { seedWith(seed); }

    void seedWith(std::uint32_t seed) {
        m_state = ((seed << 16) | seed) ^ 0x8e4b12a5u;
        if (m_state == 0)
            m_state = 0x8e4b12a5u;
    }

    result_type operator()() {
        constexpr std::uint64_t kMultiplier = 0x41c64e6dull;
        constexpr std::uint64_t kIncrement = 0x3039ull;
        const std::uint64_t full = static_cast<std::uint64_t>(m_state) * kMultiplier + kIncrement;
        m_state = static_cast<std::uint32_t>(full);
        return static_cast<std::uint32_t>(full >> 16);
    }

    std::uint32_t state() const { return m_state; }

    // Adopt a state directly. The seeding above folds a seed into a state; a
    // stream restored from a film already is one.
    void setState(std::uint32_t state) { m_state = state; }

private:
    std::uint32_t m_state = 0x8e4b12a5u;
};

// Tables at retail .data 0x005c7418 and 0x005c74a8. Terrain values are the
// AG TGM terrain indices selected for the six generator sliders per climate.
inline constexpr std::array<std::array<std::uint8_t, 6>, 6> kRetailClimateTerrain{{
    {{0, 1, 6, 4, 5, 7}},
    {{5, 2, 4, 1, 0, 7}},
    {{4, 0, 6, 1, 2, 7}},
    {{2, 14, 4, 1, 6, 7}},
    {{6, 8, 9, 1, 0, 7}},
    {{8, 1, 9, 6, 0, 7}},
}};

inline constexpr std::array<std::array<float, 6>, 6> kRetailClimateWeightMultiplier{{
    {{1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f}},
    {{1.0f, 0.1f, 0.5f, 0.1f, 0.1f, 0.1f}},
    {{1.0f, 0.25f, 0.1f, 0.1f, 0.1f, 0.25f}},
    {{1.0f, 1.0f, 0.25f, 0.1f, 0.1f, 0.25f}},
    {{1.0f, 0.35f, 0.35f, 0.35f, 1.0f, 1.0f}},
    {{1.0f, 0.1f, 1.0f, 0.1f, 0.1f, 0.1f}},
}};

// Constants lifted from retail .rdata, verified against _ag.exe:
//   0x00572264 = 20.0f   base-terrain dominance threshold
//   0x005771c0 =  1.3f   over-placement factor (blobs overlap, so retail asks
//                        for 130% of the map to be covered)
//   0x0056e5c0 =  0.01f  percent -> fraction
//   0x005771bc =  0.9f   flood-fill neighbour affinity weight
//   0x0056e4d0 =  4294967295.0 (double) RNG normaliser
inline constexpr float kRetailBaseTerrainThreshold = 20.0f;
inline constexpr float kRetailOverPlacementFactor = 1.3f;
inline constexpr float kRetailPercentToFraction = 0.01f;
inline constexpr float kRetailNeighbourAffinity = 0.9f;
inline constexpr double kRetailRngNormaliser = 4294967295.0;

// Eight-neighbour offsets at retail .data 0x005e57a8 / 0x005e57c8, in the order
// the flood fill visits them. The order is part of the RNG consumption
// sequence, so it must not be reordered.
inline constexpr std::array<int, 8> kRetailNeighbourDx{{-1, 0, 1, 1, 1, 0, -1, -1}};
inline constexpr std::array<int, 8> kRetailNeighbourDy{{1, 1, 1, 0, -1, -1, -1, 0}};

// What RandomMap::Generate decides before it writes a single tile.
struct RetailTerrainPlan {
    std::array<float, 6> weighted{};    // climate multiplier applied
    std::array<float, 6> percent{};     // retail's "perc", sums to 130
    std::array<float, 6> tileTarget{};  // retail's "tiles"; base slot zeroed
    std::array<std::uint8_t, 6> terrainType{};
    std::size_t baseSlot = 0;
    std::uint8_t baseTerrain = 0;
    float waterTarget = 0.0f;
    float mountainTarget = 0.0f;
};

// Mirrors the opening of FUN_004d4a51. Intermediates are kept in long double
// because the 2003 build evaluated them on the x87 stack; rounding only at the
// float stores reproduces retail's exact values.
inline RetailTerrainPlan RetailBuildTerrainPlan(const RetailRandomMapSettings& settings,
                                                int mapWidth, int mapHeight) {
    RetailTerrainPlan plan;
    const std::size_t climate = std::min<std::size_t>(settings.climate, 5);
    for (std::size_t i = 0; i < 6; ++i)
        plan.terrainType[i] = kRetailClimateTerrain[climate][i];

    float total = 0.0f;
    for (std::size_t i = 0; i < 6; ++i) {
        float value = static_cast<float>(
            static_cast<long double>(kRetailClimateWeightMultiplier[climate][i]) *
            static_cast<long double>(settings.terrainWeights[i]));
        if (i == 0 && value < kRetailBaseTerrainThreshold)
            value += kRetailBaseTerrainThreshold;
        plan.weighted[i] = value;
        total += value;
    }

    const float scale = 100.0f / total;
    for (std::size_t i = 0; i < 6; ++i) {
        plan.percent[i] = static_cast<float>(static_cast<long double>(scale) *
                                             static_cast<long double>(plan.weighted[i]) *
                                             static_cast<long double>(kRetailOverPlacementFactor));
    }

    const float tileCount = static_cast<float>(mapWidth * mapHeight);
    for (std::size_t i = 0; i < 6; ++i) {
        plan.tileTarget[i] = static_cast<float>(static_cast<long double>(plan.percent[i]) *
                                                static_cast<long double>(kRetailPercentToFraction) *
                                                static_cast<long double>(tileCount));
    }

    // Dominant slot becomes the fill; ties resolve to the later index because
    // retail compares with <=.
    std::size_t dominant = 0;
    for (std::size_t i = 0; i < 6; ++i) {
        if (plan.percent[dominant] <= plan.percent[i])
            dominant = i;
    }
    float spread = plan.percent[0] - plan.percent[dominant];
    if (spread <= 0.0f)
        spread = -spread;
    if (spread < kRetailBaseTerrainThreshold)
        dominant = 0;

    plan.baseSlot = dominant;
    plan.baseTerrain = plan.terrainType[dominant];
    plan.tileTarget[dominant] = 0.0f; // the fill is not "placed"

    plan.waterTarget = static_cast<float>(static_cast<long double>(settings.water) *
                                          static_cast<long double>(kRetailPercentToFraction) *
                                          static_cast<long double>(tileCount));
    plan.mountainTarget = static_cast<float>(static_cast<long double>(settings.mountains) *
                                             static_cast<long double>(kRetailPercentToFraction) *
                                             static_cast<long double>(tileCount));
    return plan;
}

} // namespace kohan
