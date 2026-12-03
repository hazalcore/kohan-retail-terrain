#include "map/retail_terrain_gen.h"

#include <algorithm>
#include <charconv>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string_view>

namespace {

constexpr std::uint32_t kSuper1Seed = 0x652A8570;
constexpr std::string_view kReference = "fixtures/super1-retail-terrain.raw";

void PrintUsage()
{
    std::cout << "Kohan Retail terrain generator (Super1 terrain settings)\n\n"
              << "Usage:\n"
              << "  kohan-terrain --verify-super1 [--out FILE]\n"
              << "  kohan-terrain --seed HEX --out FILE [--reference FILE]\n";
}

std::uint32_t ParseSeed(std::string_view value)
{
    if (value.starts_with("0x") || value.starts_with("0X"))
        value.remove_prefix(2);
    std::uint32_t seed = 0;
    const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), seed, 16);
    if (error != std::errc{} || end != value.data() + value.size())
        throw std::runtime_error("Seed must be an unsigned 32-bit hexadecimal number.");
    return seed;
}

struct Options {
    bool verifySuper1 = false;
    std::optional<std::uint32_t> seed;
    std::filesystem::path output;
    std::filesystem::path reference;
};

Options ParseOptions(int argc, char** argv)
{
    Options options;
    for (int i = 1; i < argc; ++i) {
        const std::string_view argument = argv[i];
        if (argument == "--verify-super1") {
            options.verifySuper1 = true;
            continue;
        }
        if (argument != "--seed" && argument != "--out" && argument != "--reference")
            throw std::runtime_error("Unknown option " + std::string(argument));
        if (++i == argc)
            throw std::runtime_error("Missing value for " + std::string(argument));
        if (argument == "--seed")
            options.seed = ParseSeed(argv[i]);
        else if (argument == "--out")
            options.output = argv[i];
        else
            options.reference = argv[i];
    }
    if (options.verifySuper1) {
        if (options.seed || !options.reference.empty())
            throw std::runtime_error("--verify-super1 supplies the preset seed and reference.");
        options.seed = kSuper1Seed;
        options.reference = kReference;
    } else if (!options.seed || options.output.empty()) {
        throw std::runtime_error("Supply --verify-super1 or both --seed and --out.");
    }
    return options;
}

kohan::RetailTerrainResult Generate(std::uint32_t seed)
{
    kohan::RetailRandomMapSettings settings;
    settings.seed = seed;
    settings.mapSize = 256;
    settings.climate = 0;
    settings.water = 2.0f;
    settings.mountains = 1.0f;
    settings.terrainWeights = {100.0f, 0.0f, 24.0f, 0.0f, 0.0f, 0.0f};
    const kohan::RetailGeneratorTunables branches{3, 5, 5, 7, 2, 3};
    return kohan::GenerateRetailTerrain(settings, branches);
}

bool Compare(const kohan::RetailMapGrid& grid, const std::filesystem::path& path)
{
    std::vector<std::uint8_t> reference(grid.terrain.size());
    std::ifstream input(path, std::ios::binary);
    if (!input)
        throw std::runtime_error("Cannot open reference " + path.string());
    if (!input.read(reinterpret_cast<char*>(reference.data()), reference.size()) ||
        input.peek() != std::char_traits<char>::eof() || input.bad())
        throw std::runtime_error("Reference must contain exactly one byte per terrain tile.");

    std::size_t differences = 0;
    std::size_t first = reference.size();
    for (std::size_t tile = 0; tile < reference.size(); ++tile) {
        if (reference[tile] != grid.terrain[tile]) {
            first = std::min(first, tile);
            ++differences;
        }
    }

    std::cout << "Retail comparison: " << reference.size() - differences << "/" << reference.size()
              << " terrain tiles identical (" << differences << " differences).\n";
    if (differences != 0) {
        std::cout << "First difference at x=" << first % grid.width
                  << ", y=" << first / grid.width
                  << " (Retail " << unsigned(reference[first])
                  << ", generated " << unsigned(grid.terrain[first]) << ").\n";
    }
    return differences == 0;
}

void WriteGrid(const kohan::RetailMapGrid& grid, const std::filesystem::path& path)
{
    if (std::filesystem::exists(path))
        throw std::runtime_error("Output already exists: " + path.string());
    std::ofstream output(path, std::ios::binary);
    if (!output)
        throw std::runtime_error("Cannot open output " + path.string());
    output.write(reinterpret_cast<const char*>(grid.terrain.data()), grid.terrain.size());
    output.close();
    if (!output) {
        std::error_code ignored;
        std::filesystem::remove(path, ignored);
        throw std::runtime_error("Could not write terrain grid to " + path.string());
    }
    std::cout << "Wrote " << path.string() << '\n';
}

}  // namespace

int main(int argc, char** argv)
{
    if (argc == 1 || (argc == 2 && std::string_view(argv[1]) == "--help")) {
        PrintUsage();
        return 0;
    }
    try {
        const auto options = ParseOptions(argc, argv);
        const auto result = Generate(*options.seed);
        std::cout << "Seed 0x" << std::uppercase << std::hex << std::setw(8) << std::setfill('0')
                  << *options.seed << std::dec << " | " << result.grid.width << 'x'
                  << result.grid.height << " | Super1 terrain settings\n";
        if (!options.reference.empty() && !Compare(result.grid, options.reference))
            return 1;
        if (!options.output.empty())
            WriteGrid(result.grid, options.output);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "kohan-terrain: " << error.what() << '\n';
        return 2;
    }
}
