# Relays of Dawn

**Reignite the Network. Awaken the Cosmos.**

An open-universe 3D space exploration, base-building, and persistent multiplayer game written in C++20 and OpenGL 4.5 — flying seamlessly from intergalactic space down to planetary surfaces with zero loading screens.

---

## Features

- **Infinite Procedural Universe & 3D Route Planner** — Billions of galaxies (Milky Way + Yale BSC5 stars + Sol), ringed gas giants, nebulae, true-scale Kerr black holes, and a multi-hop galactic route planner with glowing 3D route lines.
- **Interstellar Relay Network & Space Wormholes** — Basalt-and-gold **Dawn Relays**, Sci-Fi **Wormhole Relays**, and traversable **Space Wormholes** (`WH-XXXX-XXXX`, zero-fuel bidirectional transit) addressable by immutable codes.
- **Ships, Upgrades & Liveries** — 3 PBR ship designs (`modern`, `classic`, `runic`) with 3D cockpits (`V`), **6 hull liveries & cockpit HUD themes**, **8 × 5-tier ship upgrades**, and **Solar Corona Fuel Scooping**.
- **Probe Scanning, Codex & Lore** — EVE-style 3D probe triangulation (`Y` / `U` / `I`), **31-entry Explorer's Codex**, **12 Ancient Dawn Chronicles** ruins tablets (`E`), **Explorer Reputation (6 Ranks)**, and the optional `--lost-earth` quest.
- **Living Worlds, Volumetric Weather & Survival** — 4 civilization eras (**Prehistoric** to **Sci-Fi Metropolis**), volumetric planetary weather with 3D precipitation/fog, and **suit thermal survival** with `HabitatPod` shelter.
- **Functional Outposts & Crafting** — Claim parcels (`P`), build (`K`) 14 prefabs in 3 styles (**Orbital Clean**, **Frontier Composite**, **Basalt Monolith**, `Y`), balance **Power/Storage Grids** (`SolarArray`, `StorageCrate`), gather biome resources, and craft blueprints (`M`).
- **Dynamic Economy & Audio** — 8 trade commodities, courier contracts, procedural 12-theme contextual score & onboard radio (`Esc > Audio`), per-surface Foley footsteps, **EN/FR localization**, and **gamepad support**.
- **Persistent Multiplayer (Protocol v15)** — Dedicated TCP + SQLite server with real-time ships & liveries, Explorer Ranks, **Co-op Beacons (`Shift+B`)**, **Squads (`/squad`)**, **Parcel Permissions (`Shift+P`)**, **Galactic Community Events**, visitor `LandingPad` refueling, and **LAN UDP Auto-Discovery**.

---

## Download

- **Tagged Releases (Linux & Windows)**: Download `relays-of-dawn-linux-x64.tar.gz` or `relays-of-dawn-windows-x64.zip` from [**GitHub Releases**](https://github.com/vincent-abel/relays-of-dawn/releases) (bundles the game, dedicated server, 3D assets, data, and Windows DLLs).
- **Latest Windows CI Build**: Grab the `relays-of-dawn-windows` artifact from the latest green [**Windows Build**](https://github.com/vincent-abel/relays-of-dawn/actions/workflows/windows.yml) run.

*(Optional: run `python tools/fetch_assets.py` and `python tools/fetch_sky.py` to download CC0 Poly Haven surface materials and skyboxes.)*

---

## Build from Source

### Linux (Ubuntu / Debian)

```bash
sudo apt install build-essential cmake pkg-config libglfw3-dev libepoxy-dev libpng-dev libjpeg-turbo8-dev libsqlite3-dev libssl-dev
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
```

### Windows (MSYS2 UCRT64)

```bash
pacman -S mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-cmake mingw-w64-ucrt-x86_64-ninja \
          mingw-w64-ucrt-x86_64-pkgconf mingw-w64-ucrt-x86_64-glfw mingw-w64-ucrt-x86_64-libepoxy \
          mingw-w64-ucrt-x86_64-sqlite3 mingw-w64-ucrt-x86_64-openssl mingw-w64-ucrt-x86_64-libpng mingw-w64-ucrt-x86_64-libjpeg-turbo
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

Or join local servers automatically via **Title Menu → Multiplayer** (LAN UDP discovery on port `7778`).

The connection is encrypted (TLS 1.3). The server makes its key at its first start, in `relays-of-dawn-server.db.key`: keep it with the database and never share it, since the players know the server by it.

Once connected, **Esc → Multiplayer → Account** protects your pilot with a login and a password, and signs you in from another machine. A forgotten password is replaced by whoever runs the server:

```bash
./build/relays-of-dawn-server --db relays-of-dawn-server.db --reset-password LOGIN
```

---

## Essential Controls

| Context | Key | Action |
|---|---|---|
| **Flight** | `W/S`, `A/D`, `R/F`, `←/→`, Mouse | Thrust, turn, rise / sink, roll, steer |
| | `J` / `V` | Hyperdrive jump / Toggle 3D cockpit |
| | `Y` / `U` / `I` | D-Scan / Launch probes / Analyze triangulation |
| | `M` / `N` / `O` | Market, Upgrades & Crafting / Bookmark / Bookmarks |
| | `L` / `T` | Galactic Directory (Codex, Events, Online) / Chat (`/squad`) |
| | `Shift+B` | Drop Co-op Waypoint Beacon (multiplayer) |
| **On Foot** | `E` / `C` | Board ship or read Ruins Lore / Call ship |
| | `P` / `K` / `Y` | Claim parcel / Build mode / Cycle outpost style |
| | `Shift+P` | Toggle Parcel Permissions (`Private`/`Visitors`/`OpenBuild`/`Squad`) |
| **General** | `F5` / `F9` / `Esc` | Quick save / Quick load / Pause, Settings (EN/FR), Keybinds |

Full gamepad controls are supported for flight, on-foot traversal, and menus. Run `./build/relays-of-dawn --help` for all CLI flags (`--seed`, `--ship`, `--livery`, `--outpost-style`, `--gate-style`, `--lost-earth`, `--aa`, etc.).

---

## Project Layout

- `src/core/` — Deterministic RNG, math, UTF-8 paths, localization, disk shader/texture cache
- `src/galaxy/` — Infinite galaxy stream, Milky Way + Yale BSC5 catalog, multi-hop route planner
- `src/planet/` — Quadtree terrain, rivers, biomes, flora/fauna, 4-era settlements, volumetric weather & hazards
- `src/world/` — Crockford addresses, relays, wormholes, codex, lore, crafting, trade, reputation, community events
- `src/build/` — Modular parcel claims, 14 prefabs, 3 architectural styles, power/storage grid, OBB placement
- `src/render/` — OpenGL 4.5 PBR renderer, glTF loader, shadows, SSAO, bloom, auroras, water, cockpits, 3D routes
- `src/net/` & `src/server/` — Non-blocking TCP Protocol v15, LAN UDP discovery, SQLite persistent world server
- `src/audio/` — Pure procedural synthesizer (12-theme soundtrack, Foley footsteps, weather & relay audio)
- `tools/` — Blender PBR `.glb` generators and CC0 Poly Haven asset fetch scripts
