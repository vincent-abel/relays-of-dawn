# Relays of Dawn

**Reignite the Network. Awaken the Cosmos.**

An open-universe 3D space exploration, base-building, and persistent multiplayer game written in C++20 and OpenGL 4.5 — flying seamlessly from intergalactic space down to planetary surfaces with zero loading screens.

---

## Features

- **Infinite Procedural Universe** — Billions of galaxies (including the Milky Way with Sol and real bright stars) and trillions of deterministic star systems, nebulae, ringed gas giants, and true-scale black holes.
- **Interstellar Relay Network** — Monolithic basalt-and-gold **Dawn Relays**, high-tech **Wormhole Relays** in Sci-Fi Metropolises, and traversable **Orbital Wormholes**, all addressable by immutable alphanumeric codes.
- **Seamless Flight & On-Foot Exploration** — 3 player ship designs (`modern`, `classic`, `runic`) with full 3D PBR interior cockpits (`V`), manual atmospheric entry and landing, and on-foot exploration.
- **EVE-Style 3D Probe Scanning** — Deploy multi-probe formations (`Y` / `U` / `I`) to triangulate inhabited worlds, dormant relays, ancient ruins, player outposts, and orbital wormholes.
- **Living Worlds & 4 Civilization Eras** — Wild biomes with polar auroras, animated oceans, cloud shadows, flora & fauna, alongside **Prehistoric**, **Medieval**, **Industrial**, and **Sci-Fi Metropolis** settlements with realistic night light pollution.
- **Modular Outposts (3 Styles)** — Claim parcels (`P`) on any world and build (`K`) modular bases in **Orbital Clean**, **Frontier Composite**, or **Basalt Monolith** styles (`Y` in build mode), synced across players.
- **Dynamic Economy, Contracts & Quests** — 8 trade commodities with era-based supply/demand pricing (`M`), courier contracts, ship upgrades, and the optional **Find Earth (Lost)** triangulation quest (`--lost-earth`).
- **Contextual Score & Onboard Radio** — Twelve synthesised themes follow what you do, or play the one you pick (`Esc` > Audio); footsteps sound like the ground you walk on.
- **Persistent Public Multiplayer** — Dedicated TCP + SQLite server (`relays-of-dawn-server`) syncing real-time ships, chat, world naming, relit relays, player outposts, and shared planetary markets.

---

## Download (Windows)

Pre-built Windows x64 archives (`relays-of-dawn-windows`) are built automatically on every push to `main`:

1. Open the [**Windows Build** workflow on GitHub Actions](https://github.com/vincent-abel/relays-of-dawn/actions/workflows/windows.yml).
2. Click the latest green run (`✓`) and download the **`relays-of-dawn-windows`** artifact.
3. Unzip and run **`relays-of-dawn.exe`** (all DLLs, 3D models, and the dedicated server `relays-of-dawn-server.exe` are bundled).

*(Optional: run `python tools/fetch_assets.py` and `python tools/fetch_sky.py` inside the unzipped folder to download CC0 Poly Haven surface materials and skyboxes.)*

---

## Build from Source

### Linux (Ubuntu / Debian)

```bash
sudo apt install build-essential cmake pkg-config libglfw3-dev libepoxy-dev libpng-dev libjpeg-turbo8-dev libsqlite3-dev
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
```

### Windows (MSYS2 UCRT64)

```bash
pacman -S mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-cmake mingw-w64-ucrt-x86_64-ninja \
          mingw-w64-ucrt-x86_64-pkgconf mingw-w64-ucrt-x86_64-glfw mingw-w64-ucrt-x86_64-libepoxy \
          mingw-w64-ucrt-x86_64-sqlite3 mingw-w64-ucrt-x86_64-libpng mingw-w64-ucrt-x86_64-libjpeg-turbo
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

### Run & Test

```bash
./build/relays-of-dawn                          # Launch the game (title menu)
ctest --test-dir build --output-on-failure      # Run all unit tests (no GPU required)
```

---

## Multiplayer Server

```bash
./build/relays-of-dawn-server --port 7777 --db relays-of-dawn-server.db
./build/relays-of-dawn --server 127.0.0.1:7777 --name Explorer
```

You can also connect directly from **Title Menu → Multiplayer**.

---

## Essential Controls

| Context | Key | Action |
|---|---|---|
| **Flight** | `W/S`, `A/D`, `R/F`, `←/→`, Mouse | Thrust, turn, rise / sink, roll, steer |
| | `J` / `V` | Hyperdrive jump / Toggle 3D cockpit |
| | `Y` / `U` / `I` | D-Scan / Launch probes / Analyze triangulation |
| | `M` / `N` / `O` | Contracts & Market / Bookmark / Bookmarks list |
| | `L` / `T` | Galactic Directory / Multiplayer Chat |
| **On Foot** | `E` / `C` | Exit or board ship / Call ship |
| | `P` / `K` / `Y` | Claim parcel / Build mode / Cycle outpost style |
| **General** | `F5` / `F9` / `Esc` | Quick save / Quick load / Pause menu & keybinds |

Run `./build/relays-of-dawn --help` for all CLI flags (`--seed`, `--ship`, `--outpost-style`, `--gate-style`, `--lost-earth`, `--scene`, `--size`, `--aa`, etc.).

---

## Project Layout

- `src/core/` — Deterministic RNG, math, UTF-8 paths, disk shader/texture cache
- `src/galaxy/` — Infinite galaxy stream, Milky Way + Yale BSC5 star catalog, planetary systems
- `src/planet/` — Quadtree terrain, rivers, biomes, wild flora/fauna, 4-era settlements, collisions
- `src/world/` — Immutable addresses, relay states, EVE triangulation probes, trade economy, contracts, quests
- `src/build/` — Modular parcel claims, 12 prefabs, 3 architectural styles, OBB placement collision
- `src/render/` — OpenGL 4.5 PBR renderer, glTF loader, shadows, SSAO, bloom, auroras, water, cockpits
- `src/net/` & `src/server/` — Non-blocking TCP protocol, SQLite persistent world & shared market server
- `src/audio/` — Pure procedural synthesizer (12-theme soundtrack, Foley footsteps, relay & ambient audio)
- `tools/` — Blender PBR `.glb` generators and CC0 Poly Haven asset fetch scripts
