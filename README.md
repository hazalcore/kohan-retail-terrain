# Kohan Retail Terrain

Rebuild the Super1 terrain grid from seed `0x652A8570` using the recorded settings for Kohan: Ahriman's Gift. The generated grid matches the retained Retail 1.3.7AG capture across all 65,536 tiles. This comparison covers the terrain codes recorded at the end of the terrain correction pass.

![Retail and generated 256 by 256 terrain grids shown side by side, with 65,536 of 65,536 tiles matching](media/super1-comparison.png)

Watch the [12-second English demo](https://github.com/hazalcore/kohan-retail-terrain/releases/latest/download/super1-retail-terrain-demo.mp4).

## Run the comparison

Download and extract [the Windows x64 bundle](https://github.com/hazalcore/kohan-retail-terrain/releases/latest/download/kohan-terrain-windows-x64.zip). Open PowerShell in the extracted directory and run:

```powershell
.\kohan-terrain.exe --verify-super1
```

Expected output:

```text
Seed 0x652A8570 | 256x256 | Super1 terrain settings
Retail comparison: 65536/65536 terrain tiles identical (0 differences).
```

Add `--out super1-generated.raw` to export the generated terrain. Each file stores one unsigned byte per tile in row-major order. A mismatch exits with status 1 and reports the first differing tile. Invalid arguments and file errors exit with status 2.

To try a different hexadecimal seed with the same climate, weights, water, and mountains:

```powershell
.\kohan-terrain.exe --seed 0x12345678 --out candidate.raw
```

Pass `--reference capture.raw` to compare with a Retail capture of that setup.

## Capture and scope

| Input | Value |
| --- | --- |
| Retail build | Kohan: Ahriman's Gift 1.3.7AG |
| Terrain grid | 256 × 256 |
| Seed and climate index | `0x652A8570` and `0` |
| Water and mountains | `2.0` and `1.0` |
| Terrain weights | `100, 0, 24, 0, 0, 0` |
| Branch length, degree, and levels | `3–5`, `5–7`, `2–3` |
| Capture point | Terrain correction exit, `0x004D62D0` |
| SHA-256 of both terrain grids | `d93a0a5f45e03c2261e9e8afb488067239483e3aa13b8f2e1c399475e2d849ee` |

Two retained Retail runs produced identical terrain grids. The demo reads the capture and the independently generated grid, mapping terrain codes to a common palette. The Windows comparison ran offline. Passability, objects, settlements, and replay simulation are outside this comparison.

## Build from source

From the repository root, using MinGW-w64 GCC on Windows:

```powershell
g++ -std=c++20 -O2 -static -Isrc src/main.cpp src/map/retail_terrain_gen.cpp -o kohan-terrain.exe
.\kohan-terrain.exe --verify-super1
```

The source uses the C++ standard library and includes the reconstructed terrain generator, settings routines, and numeric vector table used by the generator.

The original replay work is linked in the [Kohan Citadel TGF pull request](https://github.com/Kohan-Citadel/kohan-re/pull/1). To suggest a second Retail validation case, [open an issue](https://github.com/hazalcore/kohan-retail-terrain/issues/new) with the seed, game build, and the map settings or a shareable replay.
