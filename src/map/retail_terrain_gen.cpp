#include "map/retail_terrain_gen.h"

#include <cmath>

namespace kohan {
namespace {

#include "map/retail_unit_vectors.inc"

// FUN_005566d4. The CRT helper forces the x87 rounding mode to truncate before
// fistpll, so this is C's ordinary float->int conversion, not round-to-nearest.
inline std::int32_t RetailFtol(long double value) {
    return static_cast<std::int32_t>(value);
}

// The literal .rdata doubles the generator divides by and multiplies with.
constexpr double kRngDivisor = 4294967295.0;    // 0x0056e4d0
constexpr double kDegreesToRadians = 0.0174532925199;  // 0x0056e5b8
constexpr float kRidgeTurnSpan = 90.0f;         // 0x005771d0
constexpr double kForestSplit = 0.5;            // 0x0056e6e0

// rng() normalised to [0,1]. Retail widens the u32 through a double and then
// divides on the x87 stack at extended precision before the single rounding to
// float, so the intermediate has to stay wider than float here too.
inline float RetailRngUnit(CountingRetailRng& rng) {
    const double raw = static_cast<double>(rng());
    return static_cast<float>(static_cast<long double>(raw) /
                              static_cast<long double>(kRngDivisor));
}

// FUN_005552d7: one draw, low seven bits index the unit-vector table.
struct RetailVec2 {
    float x = 0.0f;
    float y = 0.0f;
};

inline RetailVec2 RetailRandomVector(CountingRetailRng& rng) {
    const std::uint32_t index = rng() & 0x7Fu;
    return RetailVec2{kRetailUnitVectorBits[index][0], kRetailUnitVectorBits[index][1]};
}

// FUN_005551ac. sin/cos are evaluated in double and narrowed to float, then the
// products and the sum/difference stay on the stack through one rounding.
inline RetailVec2 RetailRotateVector(const RetailVec2& in, double radians) {
    const float s = static_cast<float>(std::sin(radians));
    const float c = static_cast<float>(std::cos(radians));
    RetailVec2 out;
    out.x = static_cast<float>(static_cast<long double>(c) * in.x -
                               static_cast<long double>(s) * in.y);
    out.y = static_cast<float>(static_cast<long double>(s) * in.x +
                               static_cast<long double>(c) * in.y);
    return out;
}

// The flood fill's priority queue lives at retail .data 0x00670888 with a fixed
// capacity; a push past the cap is dropped rather than growing the queue, which
// is what bounds blob growth on dense maps.
constexpr int kRetailHeapCapacity = 0x1F9C;

struct RetailHeapNode {
    int x = 0;
    int y = 0;
    float priority = 0.0f;
};

class RetailMinHeap {
public:
    void clear() { m_count = 0; }

    // FUN_004d6825.
    bool push(const RetailHeapNode& node) {
        if (m_count == kRetailHeapCapacity)
            return false;
        int index = m_count;
        while (index > 0) {
            const int parent = (index - 1) / 2;
            if (!(node.priority < m_nodes[parent].priority))
                break;
            m_nodes[index] = m_nodes[parent];
            index = parent;
        }
        m_nodes[index] = node;
        ++m_count;
        return true;
    }

    // FUN_004d6897.
    bool pop(RetailHeapNode& out) {
        if (m_count == 0)
            return false;
        out = m_nodes[0];
        const int last = m_count - 1;
        const RetailHeapNode tail = m_nodes[last];
        int index = 0;
        for (;;) {
            int child = index * 2 + 1;
            if (child >= last)
                break;
            const int right = index * 2 + 2;
            if (right < last && m_nodes[right].priority < m_nodes[child].priority)
                child = right;
            if (!(m_nodes[child].priority < tail.priority))
                break;
            m_nodes[index] = m_nodes[child];
            index = child;
        }
        m_nodes[index] = tail;
        m_count = last;
        return true;
    }

private:
    std::array<RetailHeapNode, kRetailHeapCapacity> m_nodes{};
    int m_count = 0;
};

struct BlobContext {
    std::uint8_t type = 0;
    int placed = 0;
    int budget = 0;
};

// FUN_004d67e4.
void RetailBlobVisit(RetailMapGrid& grid, BlobContext& ctx, int x, int y) {
    if (grid.at(x, y) == ctx.type)
        return;
    --ctx.budget;
    ++ctx.placed;
    grid.setTerrain(x, y, ctx.type);
}

// FUN_004d66ca. Scores a candidate by how many of its eight neighbours already
// carry the target terrain, so growth stays compact. Note that a draw is spent
// on every in-bounds neighbour whether or not it matches - the score only uses
// the matching ones, but the RNG sequence depends on all of them.
void RetailBlobEnqueue(RetailMapGrid& grid, RetailMinHeap& heap, CountingRetailRng& rng,
                       const BlobContext& ctx, int x, int y) {
    if (grid.at(x, y) == ctx.type)
        return; // returns before touching the RNG

    float score = RetailRngUnit(rng);
    for (int k = 0; k < 8; ++k) {
        const int nx = x + kRetailNeighbourDx[k];
        const int ny = y + kRetailNeighbourDy[k];
        if (nx < 0 || ny < 0 || nx >= grid.width || ny >= grid.height)
            continue;
        if (nx == x && ny == y)
            continue;
        const float sample = RetailRngUnit(rng);
        if (grid.at(nx, ny) == ctx.type) {
            score = static_cast<float>(static_cast<long double>(sample) *
                                           kRetailNeighbourAffinity +
                                       static_cast<long double>(score));
        }
    }
    heap.push(RetailHeapNode{x, y, -score});
}

// FUN_004d6600.
int RetailFloodFillBlob(RetailMapGrid& grid, CountingRetailRng& rng, int x, int y,
                        std::uint8_t type, int size) {
    BlobContext ctx;
    ctx.type = type;
    ctx.budget = size;

    RetailMinHeap heap;
    heap.clear();
    heap.push(RetailHeapNode{x, y, 0.0f});

    RetailHeapNode node;
    while (heap.pop(node)) {
        if (ctx.budget <= 0)
            break;
        RetailBlobVisit(grid, ctx, node.x, node.y);
        for (int k = 0; k < 8; ++k) {
            const int nx = node.x + kRetailNeighbourDx[k];
            const int ny = node.y + kRetailNeighbourDy[k];
            if (nx < 0 || ny < 0 || nx >= grid.width || ny >= grid.height)
                continue;
            RetailBlobEnqueue(grid, heap, rng, ctx, nx, ny);
        }
    }
    return ctx.placed;
}

// FUN_004d571e. Rasterises a band `width` tiles thick along the major axis.
// The y-major branch is a textbook Bresenham; the x-major branch is not - it
// has no error term at all and only advances the minor axis when dy >= 0. That
// asymmetry is a retail defect, and it shapes every ridge and branch on the
// map, so it is reproduced exactly rather than corrected.
int RetailDrawThickLine(RetailMapGrid& grid, int x0, int y0, int x1, int y1,
                        std::uint8_t type, int width) {
    const int dx = x1 - x0;
    const int dy = y1 - y0;
    const int adx2 = (dx < 0 ? -dx : dx) * 2;
    const int ady2 = (dy < 0 ? -dy : dy) * 2;
    const int stepX = dx >= 0 ? 1 : -1;
    const int stepY = dy >= 0 ? 1 : -1;

    int painted = 0;
    if (adx2 > ady2) {
        int x = x0;
        int brush = y0 - 2;
        for (;;) {
            if (width >= 5) {
                painted += grid.setTerrain(x, brush + 4, type) ? 1 : 0;
                painted += grid.setTerrain(x, brush, type) ? 1 : 0;
            }
            if (width >= 3) {
                painted += grid.setTerrain(x, brush + 3, type) ? 1 : 0;
                painted += grid.setTerrain(x, brush + 1, type) ? 1 : 0;
            }
            painted += grid.setTerrain(x, brush + 2, type) ? 1 : 0;
            if (x == x1)
                break;
            if (dy >= 0)
                brush += stepY; // no error term, and nothing at all when dy < 0
            x += stepX;
        }
    } else {
        int y = y0;
        int brush = x0 - 2;
        int error = adx2 - ady2 / 2;
        for (;;) {
            if (width >= 5) {
                painted += grid.setTerrain(brush + 4, y, type) ? 1 : 0;
                painted += grid.setTerrain(brush, y, type) ? 1 : 0;
            }
            if (width >= 3) {
                painted += grid.setTerrain(brush + 3, y, type) ? 1 : 0;
                painted += grid.setTerrain(brush + 1, y, type) ? 1 : 0;
            }
            painted += grid.setTerrain(brush + 2, y, type) ? 1 : 0;
            if (y == y1)
                break;
            if (error >= 0) {
                brush += stepX;
                error -= ady2;
            }
            y += stepY;
            error += adx2;
        }
    }
    return painted;
}

// FUN_004d4867: integer pow, guarding exponent <= 0 as 1.
int RetailIntPow(int base, int exponent) {
    int result = 1;
    for (int i = exponent; i > 0; --i)
        result *= base;
    return result;
}

// FUN_004d487d. Grows a fractal tree of thick lines. Every node inherits its
// parent's segment length: only the root's children draw a fresh length, which
// makes every branch in one tree the same size.
int RetailBranchGenerator(RetailMapGrid& grid, CountingRetailRng& rng,
                          const RetailGeneratorTunables& tunables, int x, int y,
                          std::uint8_t type) {
    const int levels =
        static_cast<int>(rng() % static_cast<std::uint32_t>(tunables.branchLevelsMax -
                                                            tunables.branchLevelsMin + 1)) +
        tunables.branchLevelsMin;
    const int degree =
        static_cast<int>(rng() % static_cast<std::uint32_t>(tunables.branchDegreeMax -
                                                            tunables.branchDegreeMin + 1)) +
        tunables.branchDegreeMin;

    int nodeCount = 0;
    for (int i = 0; i < levels; ++i)
        nodeCount += RetailIntPow(degree, i);
    if (nodeCount <= 0)
        return 0;

    struct BranchNode {
        int x = 0;
        int y = 0;
        int length = 0;
    };
    std::vector<BranchNode> nodes(static_cast<std::size_t>(nodeCount));
    nodes[0].x = x;
    nodes[0].y = y;

    int writeIndex = 1;
    int painted = 0;
    for (int i = 0; i < nodeCount; ++i) {
        const int px = nodes[static_cast<std::size_t>(i)].x;
        const int py = nodes[static_cast<std::size_t>(i)].y;
        for (int k = 0; k < degree; ++k) {
            const RetailVec2 dir = RetailRandomVector(rng);
            int length = 0;
            if (i == 0) {
                length = static_cast<int>(
                             rng() % static_cast<std::uint32_t>(tunables.branchLengthMax -
                                                                tunables.branchLengthMin + 1)) +
                         tunables.branchLengthMin;
            } else {
                length = nodes[static_cast<std::size_t>(i)].length;
            }
            const float flen = static_cast<float>(length);
            const int nx = px + RetailFtol(static_cast<long double>(flen) * dir.x);
            const int ny = py + RetailFtol(static_cast<long double>(flen) * dir.y);
            painted += RetailDrawThickLine(grid, px, py, nx, ny, type, 3);
            if (writeIndex < nodeCount) {
                nodes[static_cast<std::size_t>(writeIndex)] = BranchNode{nx, ny, length};
                ++writeIndex;
            }
        }
    }
    return painted;
}

// FUN_004d55b8. Both coordinates are reduced modulo the map *width*; the height
// is never consulted. Harmless while retail only ships square maps, but it is
// load-bearing for RNG parity, so it is kept.
struct RetailPoint {
    int x = 0;
    int y = 0;
};

RetailPoint RetailRandomTile(const RetailMapGrid& grid, CountingRetailRng& rng, int filter) {
    RetailPoint pt;
    const std::uint32_t modulus = static_cast<std::uint32_t>(grid.width);
    if (filter == -1) {
        pt.x = static_cast<int>(rng() % modulus);
        pt.y = static_cast<int>(rng() % modulus);
        return pt;
    }
    for (;;) {
        pt.x = static_cast<int>(rng() % modulus);
        pt.y = static_cast<int>(rng() % modulus);
        if (grid.at(pt.x, pt.y) == static_cast<std::uint8_t>(filter))
            return pt;
    }
}

// FUN_004d5495. Squaring the uniform sample and then mirroring it on a coin
// flip pushes the result toward one edge or the other, which is how water ends
// up hugging the map border.
RetailPoint RetailEdgeBiasedPoint(const RetailMapGrid& grid, CountingRetailRng& rng) {
    float u = RetailRngUnit(rng);
    float v = RetailRngUnit(rng);
    u = u * u;
    v = v * v;
    u = (rng() & 1u) ? (u - 1.0f) : (1.0f - u);
    v = (rng() & 1u) ? (v - 1.0f) : (1.0f - v);

    const float halfW = static_cast<float>(grid.width / 2);
    const float halfH = static_cast<float>(grid.height / 2);
    int x = RetailFtol((static_cast<long double>(u) + 1.0f) * halfW);
    int y = RetailFtol((static_cast<long double>(v) + 1.0f) * halfH);

    if (x < 0)
        x = 0;
    else if (x > grid.width - 1)
        x = grid.width - 1;
    if (y < 0)
        y = 0;
    else if (y > grid.height - 1)
        y = grid.height - 1;
    return RetailPoint{x, y};
}

// FUN_004d47bd. Water always grows as one large blob; every other terrain flips
// a coin between a fractal branch and a mid-sized blob.
int RetailPlaceTerrain(RetailMapGrid& grid, CountingRetailRng& rng,
                       const RetailGeneratorTunables& tunables, const RetailPoint& pt,
                       std::uint8_t type, int budget) {
    if (budget < 0x50)
        budget = 0x50;

    int size = 0;
    if (type == kRetailTerrainWater) {
        size = static_cast<int>(rng() % 0x191u) + 600;
        if (budget < size)
            size = budget;
    } else {
        if ((rng() & 1u) != 0)
            return RetailBranchGenerator(grid, rng, tunables, pt.x, pt.y, type);
        size = static_cast<int>(rng() % 0x97u) + 0x96;
        if (budget < size)
            size = budget;
    }
    return RetailFloodFillBlob(grid, rng, pt.x, pt.y, type, size);
}

// FUN_004d529b. Walks a chain of thick segments, turning by a random angle in
// [-spread, 90-spread] degrees at every joint.
int RetailMountainGenerator(RetailMapGrid& grid, CountingRetailRng& rng,
                            std::uint8_t baseTerrain) {
    const RetailPoint start = RetailRandomTile(grid, rng, -1);
    float fx = static_cast<float>(start.x);
    float fy = static_cast<float>(start.y);

    rng(); // drawn and discarded before the spread roll
    const int spread = static_cast<int>(rng() % 0x1Fu) + 0x1E;
    const float fSpread = static_cast<float>(spread);

    RetailVec2 dir = RetailRandomVector(rng);
    const int segments = static_cast<int>(rng() % 5u) + 3;
    if (segments <= 0)
        return 0;

    std::uint8_t type = kRetailTerrainMountain;
    if (baseTerrain == 8 || baseTerrain == 9)
        type = kRetailTerrainMountainAlt;
    else if (baseTerrain == 5)
        type = kRetailTerrainMountainSnow;

    int painted = 0;
    for (int i = 0; i < segments; ++i) {
        const int step = static_cast<int>(rng() % 9u) + 2;
        const float fStep = static_cast<float>(step);

        const float offsetY = dir.y * fStep;
        const float offsetX = dir.x * fStep;
        const float ny = offsetY + fy;
        const float nx = offsetX + fx;

        painted += RetailDrawThickLine(grid, RetailFtol(fx), RetailFtol(fy), RetailFtol(nx),
                                       RetailFtol(ny), type, 5);
        fx = nx;
        fy = ny;

        const float sample = RetailRngUnit(rng);
        const float degrees = static_cast<float>(static_cast<long double>(sample) *
                                                     kRidgeTurnSpan -
                                                 static_cast<long double>(fSpread));
        dir = RetailRotateVector(dir, static_cast<double>(degrees) * kDegreesToRadians);
    }
    return painted;
}

// FUN_004d5ffe. Six in-place sweeps that force the base terrain into any tile
// whose predecessor along the sweep is a *different* non-base terrain, so no two
// placed terrains ever touch - orthogonally or diagonally. Consumes no RNG.
//
// The Ghidra decompilation of this function stops after the first two sweeps.
// The disassembly at 0x4d5ffe-0x4d62d0 has six, and the four diagonal ones are
// what break corner contacts: without them the map keeps ~100 tiles that retail
// clears, every one of them diagonally adjacent to a different terrain.
//
// Two details are load-bearing and asymmetric between the groups:
//   * the orthogonal sweeps never reset `previous`, so it carries across column
//     and row boundaries and from sweep 1 into sweep 2 (0x4d6009 is the only
//     initialisation);
//   * each diagonal line starts fresh (`xorb %cl,%cl` inside the outer loop at
//     0x4d60fb / 0x4d6175 / 0x4d61e9 / 0x4d625a).
void RetailCorrectMap(RetailMapGrid& grid, std::uint8_t baseTerrain) {
    const int width = grid.width;
    const int height = grid.height;

    const auto step = [&](int x, int y, std::uint8_t& previous) {
        std::uint8_t current = grid.at(x, y);
        if (previous != current && current != baseTerrain && previous != baseTerrain) {
            grid.setTerrain(x, y, baseTerrain);
            current = baseTerrain;
        }
        previous = current;
    };

    // 1: columns, top to bottom (0x4d6018)
    std::uint8_t carried = 0;
    for (int x = 0; x < width; ++x) {
        for (int y = 0; y < height; ++y)
            step(x, y, carried);
    }
    // 2: rows, left to right, continuing sweep 1's `previous` (0x4d608c)
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x)
            step(x, y, carried);
    }
    // 3: anti-diagonals (+1,-1) seeded along the bottom row (0x4d60f8)
    for (int startX = width - 1; startX >= 0; --startX) {
        std::uint8_t previous = 0;
        for (int x = startX, y = height - 1; y >= 0 && x < width; ++x, --y)
            step(x, y, previous);
    }
    // 4: anti-diagonals (+1,-1) seeded along the left column (0x4d6172)
    for (int startY = height - 1; startY >= 0; --startY) {
        std::uint8_t previous = 0;
        for (int x = 0, y = startY; x < width && y >= 0; ++x, --y)
            step(x, y, previous);
    }
    // 5: main diagonals (+1,+1) seeded along the left column (0x4d61e9)
    for (int startY = height - 1; startY >= 0; --startY) {
        std::uint8_t previous = 0;
        for (int x = 0; x < width; ++x) {
            const int y = startY + x;
            if (y >= height)
                break;
            step(x, y, previous);
        }
    }
    // 6: main diagonals (+1,+1) seeded along the top row (0x4d6257)
    for (int startX = 0; startX < width; ++startX) {
        std::uint8_t previous = 0;
        for (int x = startX, y = 0; y < height && x < width; ++x, ++y)
            step(x, y, previous);
    }
}

void Capture(RetailTerrainResult& result, const char* name, const CountingRetailRng& rng) {
    RetailGenCheckpoint cp;
    cp.name = name;
    cp.rngState = rng.state();
    cp.rngDraws = rng.draws();
    cp.terrainHash = RetailHashTerrain(result.grid);
    for (std::uint8_t code : result.grid.terrain)
        ++cp.histogram[code];
    result.checkpoints.push_back(std::move(cp));
}

} // namespace

std::array<std::array<float, 2>, 128> RetailUnitVectorTable() {
    std::array<std::array<float, 2>, 128> table{};
    for (std::size_t i = 0; i < table.size(); ++i) {
        table[i][0] = kRetailUnitVectorBits[i][0];
        table[i][1] = kRetailUnitVectorBits[i][1];
    }
    return table;
}

std::uint64_t RetailHashTerrain(const RetailMapGrid& grid) {
    std::uint64_t hash = 1469598103934665603ull;
    for (std::uint8_t code : grid.terrain) {
        hash ^= code;
        hash *= 1099511628211ull;
    }
    return hash;
}

RetailTerrainResult GenerateRetailTerrain(const RetailRandomMapSettings& settings,
                                          const RetailGeneratorTunables& tunables,
                                          bool expansionContent) {
    RetailTerrainResult result;

    RetailRandomMapSettings effective = settings;
    if (effective.climate > 5)
        effective.climate = 5;
    if (!expansionContent && (effective.climate == 4 || effective.climate == 5))
        effective.climate = 0;
    if (effective.mapSize == 0)
        effective.mapSize = 64;

    const int width = effective.mapSize;
    const int height = effective.mapSize;

    CountingRetailRng rng(effective.seed);
    result.plan = RetailBuildTerrainPlan(effective, width, height);
    result.grid.reset(width, height, result.plan.baseTerrain);
    Capture(result, "CP02_base_fill", rng);

    std::array<float, 6> placed{};
    for (;;) {
        bool outstanding = false;
        for (std::size_t i = 0; i < 6; ++i) {
            if (placed[i] < result.plan.tileTarget[i]) {
                outstanding = true;
                break;
            }
        }
        if (!outstanding)
            break;

        const std::size_t slot = static_cast<std::size_t>(rng() % 6u);
        if (!(placed[slot] < result.plan.tileTarget[slot]))
            continue;
        if (slot == result.plan.baseSlot)
            continue;

        const RetailPoint pt =
            RetailRandomTile(result.grid, rng, static_cast<int>(result.plan.baseTerrain));

        std::uint8_t type = result.plan.terrainType[slot];
        if (type == kRetailTerrainForest || type == kRetailTerrainForestAlt) {
            const float roll = RetailRngUnit(rng);
            type = (static_cast<double>(roll) < kForestSplit) ? kRetailTerrainForest
                                                              : kRetailTerrainForestAlt;
        }

        const int budget = RetailFtol(static_cast<long double>(result.plan.tileTarget[slot]) -
                                      static_cast<long double>(placed[slot]));
        const int n = RetailPlaceTerrain(result.grid, rng, tunables, pt, type, budget);
        placed[slot] = static_cast<float>(n) + placed[slot];
    }
    for (std::size_t i = 0; i < 6; ++i)
        result.sliderPlaced[i] = placed[i];
    Capture(result, "CP03_slider_terrain", rng);

    float mountainCount = 0.0f;
    while (mountainCount < result.plan.mountainTarget) {
        const int n = RetailMountainGenerator(result.grid, rng, result.plan.baseTerrain);
        mountainCount = static_cast<float>(n) + mountainCount;
    }
    result.mountainPlaced = mountainCount;
    Capture(result, "CP04_mountains", rng);

    float waterCount = 0.0f;
    while (waterCount < result.plan.waterTarget) {
        const RetailPoint pt = RetailEdgeBiasedPoint(result.grid, rng);
        const int budget = RetailFtol(static_cast<long double>(result.plan.waterTarget) -
                                      static_cast<long double>(waterCount));
        const int n = RetailPlaceTerrain(result.grid, rng, tunables, pt, kRetailTerrainWater,
                                         budget);
        waterCount = static_cast<float>(n) + waterCount;
    }
    result.waterPlaced = waterCount;
    Capture(result, "CP05_water", rng);

    RetailCorrectMap(result.grid, result.plan.baseTerrain);
    Capture(result, "CP06_correction", rng);

    result.finalRngState = rng.state();
    result.totalRngDraws = rng.draws();
    return result;
}

} // namespace kohan
