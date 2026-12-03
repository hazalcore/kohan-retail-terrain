// retail_terrain_gen.h - behavioural port of retail RandomMap terrain generation.
//
// This is a compatibility implementation, not a reconstruction of the original
// source. The contract is observable equivalence with retail for a given seed:
// the same tile mutations, the same RNG draws in the same order, and the same
// final RNG state. Where retail does something odd, the oddity is reproduced
// and the reason is recorded next to it.
//
// Binary provenance (Kohan Ahriman's Gift _ag.exe, ImageBase 0x00400000):
//   FUN_004d4a51  RandomMap::Generate      - driver
//   FUN_004d5432  fill map with base terrain
//   FUN_004d55b8  random tile filtered by terrain code
//   FUN_004d5495  edge-biased random point (water seeds)
//   FUN_004d47bd  place one terrain patch (dispatch)
//   FUN_004d6600  priority flood fill      - blob growth
//   FUN_004d66ca  flood fill enqueue       - neighbour affinity scoring
//   FUN_004d67e4  flood fill visit
//   FUN_004d487d  fractal branch placer
//   FUN_004d571e  thick line rasteriser
//   FUN_004d529b  mountain ridge walk
//   FUN_004d5ffe  adjacency correction
//   FUN_005552d7  random unit vector (128-entry table at 0x006992B8)
//   FUN_005551ac  2D vector rotate
//   FUN_005566d4  _ftol (truncate toward zero)

#pragma once

#include "map/retail_random_map.h"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace kohan {

// Retail terrain codes that the generator itself emits. Slider terrains come
// from the climate table; these three are chosen by the generator.
inline constexpr std::uint8_t kRetailTerrainWater = 11;
inline constexpr std::uint8_t kRetailTerrainMountain = 12;      // default base
inline constexpr std::uint8_t kRetailTerrainMountainAlt = 10;   // base 8 or 9
inline constexpr std::uint8_t kRetailTerrainMountainSnow = 13;  // base 5

// The two forest codes retail picks between on a coin flip whenever a slider
// resolves to terrain 6 or 15 (threshold 0.5 at .rdata 0x0056e6e0).
inline constexpr std::uint8_t kRetailTerrainForest = 6;
inline constexpr std::uint8_t kRetailTerrainForestAlt = 15;

struct RetailMapGrid {
    int width = 0;
    int height = 0;
    std::vector<std::uint8_t> terrain;

    void reset(int w, int h, std::uint8_t fill) {
        width = w;
        height = h;
        terrain.assign(static_cast<std::size_t>(w) * static_cast<std::size_t>(h), fill);
    }
    bool inBounds(int x, int y) const {
        return x >= 0 && y >= 0 && x < width && y < height;
    }
    std::uint8_t at(int x, int y) const {
        return terrain[static_cast<std::size_t>(y) * width + x];
    }
    // FUN_004d58d1: writes only when the code actually changes, and reports
    // whether it did. Out-of-bounds is a silent no-op (FUN_00405417 returns
    // null), which is what keeps ridges and lines from faulting at the edges.
    bool setTerrain(int x, int y, std::uint8_t code) {
        if (!inBounds(x, y))
            return false;
        std::uint8_t& slot = terrain[static_cast<std::size_t>(y) * width + x];
        if (slot == code)
            return false;
        slot = code;
        return true;
    }
};

// RandomMap instance fields at retail .data 0x00615960. They are zero in the
// image and written during startup, so they are captured from a live retail
// process rather than read out of the exe.
struct RetailGeneratorTunables {
    int branchLengthMin = 0;   // +0x1854
    int branchLengthMax = 0;   // +0x1858
    int branchDegreeMin = 0;   // +0x185c
    int branchDegreeMax = 0;   // +0x1860
    int branchLevelsMin = 0;   // +0x1864
    int branchLevelsMax = 0;   // +0x1868

    bool valid() const {
        return branchLevelsMax >= branchLevelsMin && branchDegreeMax >= branchDegreeMin &&
               branchLengthMax >= branchLengthMin && branchLevelsMin >= 0;
    }
};

// Captured from a live retail process at RandomMap +0x1854..+0x1868 (see
// tests/oracle/random_map/super1/metadata.json). They are startup constants,
// not per-map settings: the same six values were read on every capture, so a
// film that does not carry them still generates the map retail generated.
inline constexpr RetailGeneratorTunables kRetailDefaultGeneratorTunables{3, 5, 5, 7, 2, 3};

// 128 unit vectors at retail .data 0x006992B8, indexed by rng() & 0x7F.
// Zero-filled in the image, built at startup; kRetailUnitVectorTable is the
// analytic reconstruction and is checked against a live capture in tests.
std::array<std::array<float, 2>, 128> RetailUnitVectorTable();

// Fingerprint of one pipeline stage, so retail and V3Re can be compared at the
// same semantic boundaries instead of only at the end.
struct RetailGenCheckpoint {
    std::string name;
    std::uint32_t rngState = 0;
    std::uint64_t rngDraws = 0;
    std::uint64_t terrainHash = 0;
    std::array<int, 256> histogram{};
};

struct RetailTerrainResult {
    RetailMapGrid grid;
    RetailTerrainPlan plan;
    std::vector<RetailGenCheckpoint> checkpoints;
    std::uint32_t finalRngState = 0;
    std::uint64_t totalRngDraws = 0;
    // Retail's own accumulators (RandomMap +0x1878..+0x188C and the two loop
    // counters), kept so the port can be compared on scalars as well as tiles.
    std::array<float, 6> sliderPlaced{};
    float mountainPlaced = 0.0f;
    float waterPlaced = 0.0f;
};

// Counting wrapper so RNG consumption is observable, which the compatibility
// contract treats as part of the ABI: matching tiles with a different number of
// draws still desynchronises every later stage.
class CountingRetailRng {
public:
    explicit CountingRetailRng(std::uint32_t seed) : m_rng(seed) {}
    std::uint32_t operator()() {
        ++m_draws;
        return m_rng();
    }
    std::uint32_t state() const { return m_rng.state(); }
    std::uint64_t draws() const { return m_draws; }
    // Retail's simulation generator is never seeded through the usual folding
    // step: the object manager copies a whole state in from the session
    // settings, and a film serializes that state verbatim. This is how a
    // stream gets adopted rather than started.
    void setState(std::uint32_t state) { m_rng.setState(state); }

private:
    RetailRandomRng m_rng;
    std::uint64_t m_draws = 0;
};

std::uint64_t RetailHashTerrain(const RetailMapGrid& grid);

// The whole terrain pipeline for one seed. Nothing here is keyed on a specific
// seed, map or replay: the settings block is the only input.
RetailTerrainResult GenerateRetailTerrain(const RetailRandomMapSettings& settings,
                                          const RetailGeneratorTunables& tunables,
                                          bool expansionContent = true);

} // namespace kohan
