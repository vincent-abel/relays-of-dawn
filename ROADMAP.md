# Relays of Dawn — Roadmap

> Living development roadmap and gap review for **Relays of Dawn**.
> Baseline verified at `main`: Release build **0 warnings** (`-Wall -Wextra -Wpedantic`), **78/78** unit tests green (`ctest`).

---

## Completed

### Universe, Navigation & Exploration
- [x] Infinite deterministic galaxies, Milky Way + Yale BSC5 real stars + Sol starting system (`src/galaxy/`)
- [x] True-scale planets, ringed gas giants, nebulae, and Kerr black holes with gravitational lensing
- [x] Immutable Crockford Base32 addressing (`XXXX-XXXX`, galactic prefixes, planet suffixes) (`src/world/address.{h,cpp}`)
- [x] EVE-style 3D triangulation probe scanning (`Y` / `U` / `I`) across system & galactic scales (`src/scan/probes.{h,cpp}`)
- [x] Multi-hop Galactic Route Planner (`src/galaxy/route_planner.{h,cpp}`) with corridor A*, HUD `NAV ROUTE` strip, auto-advance on jump arrival, and **3D Galaxy Route Line Rendering** (cyan/gold/teal/amber segments, near-plane + screen clipping, numbered hop diamonds)
- [x] Persistent 31-entry Explorer's Codex & Galactic Records (`src/world/codex.{h,cpp}`) with discovery bounties and `Codex` tab in `L`
- [x] Optional **Find Earth (Lost)** triangulation quest (`--lost-earth`)

### Relays, Planets & Living Worlds
- [x] Cathedral Basalt **Dawn Relays** (`prismatic_arch.glb`), Sci-Fi Wormhole Relays, and **True Traversable Space Wormholes** (`src/world/wormholes.{h,cpp}`) with `WH-XXXX-XXXX` Crockford codes, gravitic probe signatures, iridescent vortex/ring rendering, and zero-fuel bidirectional traversal
- [x] Dormant vs active relays (`1%` initially lit), Energy Core harvesting & installation to reignite the network
- [x] **Ancient Ruins Lore Tablets** (`src/world/lore.{h,cpp}`): 12 Dawn Chronicles (`DAWN-01..12`), persistent `lore_mask`, interactable ruins monoliths (`E`) with `--lost-earth` Sol hints, and Dawn Chronicles Codex section
- [x] 4 Civilization Eras (**Prehistoric**, **Medieval**, **Industrial**, **Sci-Fi Metropolis**) with 24 PBR city GLBs & realistic night light pollution
- [x] Living planet visuals: volumetric polar auroras, 5-octave animated oceans & Beer-Lambert absorption, smooth beaches/riverbanks, coastal cliffs, dense conifers/flora
- [x] Deterministic Dynamic Planetary Weather & **Volumetric Weather Atmosphere** (`src/planet/weather.{h,cpp}`): `Clear`, `Overcast`, `Rain`, `Snow`, `DustStorm`, `AshWind`, subtle flight turbulence, wind audio modulation, volumetric terrain/sky fog coupling (`uWeatherFogBoost`/`uWeatherFogTint`/`uWeatherHaze`), 3D world-space camera-anchored precipitation, 2D overlay & HUD badge
- [x] **Suit Thermal/Environmental Survival & Shelter** (`src/planet/hazards.{h,cpp}`): extreme-world hazard drain, `HabitatPod` shelter recharge, Emergency Recall to ship, and `SHELTERED` / suit shield HUD bar
- [x] **Dynamic Moons & Orbital Motion** (`src/galaxy/orbits.{h,cpp}`): curated Sol moons + deterministic procedural moons, PBR moon rendering in space & planetary skies, and live solar eclipse sunlight dimming with HUD indicator
- [x] **Richer Surface Ecosystems** (`src/planet/landmarks.{h,cpp}`, `src/planet/fauna.{h,cpp}`): biome-specific geological landmarks (`Canyon`, `ImpactCrater`, `ThermalGeyser`, `CrystalCavern`) with terrain carving, geyser steam plumes, `+50%` crystal rare drops, HUD readouts, and fauna behavior state machine (`Grazing`, `Herding`, `Fleeing`, `Curious`)

### Outposts, Economy & Progression
- [x] Modular parcel claiming (`P`) and building (`K`) with 14 prefabs across 3 AAA architectural styles (**Orbital Clean**, **Frontier Composite**, **Basalt Monolith**, `Y` live switcher)
- [x] Functional Outpost Modules & **Power/Storage Grid** (`src/build/outpost_ops.{h,cpp}`):
  - `HabitatPod` passive credit/material yield + collectable storage
  - `LandingPad` free instant refuel + `-15%` ship upgrade workshop discount
  - `WatchTower` system-wide probe scan strength & D-Scan boost
  - `BeaconPylon` trade margin bonus & high-visibility nav beacon
  - `SolarArray` (`+25 MW` power generation) & `StorageCrate` (`+100 cr` / `+15 mat` storage expansion) with `powerEfficiency` scaling and `OUTPOST OPS` HUD `POWER`/`STORAGE` readouts
- [x] **Multi-Resource Gathering & Blueprint Crafting** (`src/world/crafting.{h,cpp}`): biome-weighted `Silicates`, `RareMetals`, `CryoIce`, and `ExoticShards` + 4 craftable blueprints in the `Crafting` tab (`M`)
- [x] Dynamic 8-commodity trade economy (`src/world/trade.{h,cpp}`) + courier contracts (`src/world/contracts.{h,cpp}`)
- [x] **NPC / Automated Trade Traffic** (`src/world/npc_traffic.{h,cpp}`): ambient deterministic NPC freighters shuttling between active Dawn Relays, Sci-Fi Metropolises, and populated worlds with 3D ship rendering, `[NPC]` HUD brackets, and `Shift+T` funded Automated Outpost Trade Links (`+40%` yield)
- [x] **8 × 5-Tier Ship Upgrades**: `fuelEfficiency`, `cargoCapacity`, `scannerSpeed`, `hyperdriveRange`, `probeStrength`, `thrusterOverdrive`, `fuelScoop` (Solar Corona Fuel Scooping), `extractorRig`, with live `SHIP TELEMETRY` in `M`
- [x] Explorer Reputation & 6 Ranks (*Drifter → Dawn Architect*) with rank perks and "Reignite the Network" bounties (`src/world/reputation.{h,cpp}`)
- [x] 5-Stage Guided Core-Loop Milestone Tracker (`src/world/milestones.{h,cpp}`)

### Ships, Audio & Multiplayer (Protocol v15)
- [x] 3 AAA PBR ship designs (`modern`, `classic`, `runic`) + full 3D interior cockpits (`V`)
- [x] **Ship Livery & Cockpit HUD Themes** (`src/world/livery.{h,cpp}`): 6 selectable hull liveries (*Default*, *Dawn Gold*, *Obsidian*, *Cobalt*, *Crimson*, *Pearl*) and cockpit MFD accent themes, persisted in `settings.txt`, selectable via menu / `--livery`, and synced to peers in Protocol v10+
- [x] Procedural 12-theme contextual soundtrack + onboard radio (`Esc > Audio`), per-surface Foley footsteps, and occluded sun lens glare
- [x] Dedicated TCP + SQLite server (`relays-of-dawn-server`) with Protocol v15:
  - Real-time ships/avatars (including hull livery sync), chat, world discovery/naming, relit relays, modular outposts & live style sync, shared commodity markets
  - Explorer Rank sync on nameplates & chat, `Shift+B` Co-op Waypoint Beacons with 3D diamonds, and `Online` roster tab in `L`
  - Co-op Relay Reignition announcements & system-wide bonuses, plus Visitor-Open `LandingPad` free refuel & owner hospitality tips
  - **Persistent Server-Side Outpost Yield & Parcel Permissions**: SQLite-backed `collectParcelYield`, `ParcelAccessPolicy` (`Private`/`Visitors`/`OpenBuild`/`Squad`), `Shift+P` owner policy toggle, and Protocol v11+ messages (`SetParcelPolicy`, `CollectOutpostYield`, `OutpostYieldResult`)
  - **Squads / Explorer Guilds**: SQLite `squads` & `squad_members`, `/squad` chat commands, `ParcelAccessPolicy::Squad` shared outpost building, `[TAG]` in chat & Online roster, and Protocol v12 (`SquadAction`, `SquadUpdate`)
  - **Galactic Community Events**: Rotating server-driven galactic goals (`src/world/community_event.{h,cpp}`) persisted in SQLite `community_events`, Protocol v12 `CommunityEventSync` broadcasts, offline solo challenge progression, and `GALACTIC EVENT` progress strip in `L`
  - **Server-Authoritative Economy & Anti-Cheat**: SQLite `player_wallets`, atomic trade/structure/yield/bonus validation in `WorldStore`, and Protocol v13 `MsgType::WalletSync` synchronization
  - **Persistent Pilots & Accounts**: `players` table keyed by a per-server secret (`src/game/server_identity.{h,cpp}`), and Protocol v14 `AccountAction` for purchases, contracts, mining, crafting and rewards; the solo purse is kept apart
  - **Accounts & Encryption**: TLS 1.3 on every connection with a key per server remembered by the game (`src/net/tls.{h,cpp}`), optional login and password per server (Protocol v15 `AccountSign`), scrypt password storage
  - **LAN UDP Server Discovery & Browser**: Cross-platform POSIX/Winsock2 UDP auto-discovery (`src/net/lan_discovery.{h,cpp}`), server `LanResponder` on UDP port `7778`, and live `LanBrowser` in `Title Menu -> Multiplayer`
- [x] **EN/FR Localization** (`src/ui/i18n.{h,cpp}`): 89 ASCII-safe UI keys, persisted in `settings.txt`, `--lang en|fr` CLI override, and live `Language` menu toggle
- [x] **Gamepad / Controller Support** (`src/game/gamepad.{h,cpp}`): GLFW gamepad polling, radial deadzones, analog flight & on-foot blending, rising-edge actions, and live `Gamepad:` status in the Controls menu
- [x] **Automated Release Packaging CI & Docs** (`.github/workflows/release.yml`, `README.md`, `CHANGELOG.md`): tagged Linux tar.gz & Windows x64 zip releases via GitHub Actions

---

## Missing & Next Milestones (Gap Review)

### Priority 1 — Polish, Immersion & Visual Feedback
- [x] **3D Galaxy Route Line Rendering**: Draw the plotted multi-hop `activeRoute_` hops as glowing cyan/gold segments directly in the 3D galaxy view.
- [x] **Ship Livery & Cockpit HUD Themes**: Selectable hull paint schemes (*Dawn Gold*, *Obsidian*, *Cobalt*, *Crimson*, *Pearl*) and cockpit MFD accent colors, persisted in `settings.txt` and synced to peers in Protocol v10.
- [x] **Volumetric Weather Atmosphere**: Couple `WeatherState::visibilityFactor` directly into the planet terrain/sky fog shader and add 3D world-space rain/snow/dust particles in addition to the 2D overlay.
- [ ] **Full End-to-End Live Playtest Pass**: Hands-on verification of manual flight, atmospheric entry, landing, on-foot traversal, probe triangulation, outpost building, and 2-client LAN multiplayer (currently verified via unit tests and headless renders).

### Priority 2 — Deep Colonization, Economy & Crafting
- [x] **Multi-Resource Gathering & Blueprint Crafting**: Expand beyond single `"Materials"` into distinct mined resources (e.g. *Silicates*, *Rare Metals*, *Cryo-Ice*, *Exotic Shards*) used to craft high-tier ship modules and advanced outpost prefabs.
- [x] **Outpost Power & Storage Grid**: Add a `SolarArray` / `FusionGenerator` power budget so high-tier outpost facilities (`WatchTower`, `BeaconPylon`, `HabitatPod`) require balanced power + storage modules.
- [x] **Persistent Server-Side Outpost Yield & Parcel Permissions**: Move outpost yield accrual onto `WorldStore` in multiplayer and let owners toggle parcel permissions (*Private*, *Squad*, *Public Visitors*).
- [x] **NPC / Automated Trade Traffic**: Visible ambient freighters landing at Sci-Fi Metropolises and bustling relays, plus optional player-funded automated trade links between owned outposts.

### Priority 3 — World Variety, Mysteries & Exploration Depth
- [x] **True Traversable Space Wormholes**: Free-floating spatial anomalies with stable bidirectional destinations, detectable via gravitic probe signatures and shareable via immutable codes (from `specs/task-breakdown.md`).
- [x] **Ancient Ruins Lore & Glyph Decoding**: Interactable monoliths and data terminals in ruined civilizations that reveal procedural/authored lore entries in the Codex and grant hints toward rare relays or the Lost Earth quest.
- [x] **Suit Survival & Planetary Hazards**: Thermal/radiation/storm pressure on extreme worlds (Lava, Ice Blizzard, High-G) with craftable suit upgrades and shelter inside `HabitatPod`s.
- [x] **Dynamic Moons & Orbital Motion**: True orbiting moons around gas giants/terrestrial planets, eclipses, and time-varying planetary alignments.
- [x] **Richer Surface Ecosystems**: Distinct fauna behaviors (herding, fleeing, ambient calls) and biome-specific geological landmarks (canyons, craters, geysers, crystal caves).

### Priority 4 — Social Multiplayer & Endgame
- [x] **Squads / Explorer Guilds**: Form persistent squads/factions with shared outpost building rights, squad-only chat/beacons, and guild tags in the Galactic Directory.
- [x] **Server-Authoritative Economy & Anti-Cheat**: Validate player credits, cargo, materials, and upgrade purchases server-side in `WorldStore` (currently client-trusted for early alpha).
- [x] **Galactic Community Events**: Periodic server-driven goals (e.g. *"Reignite 10 Dormant Relays in Sector Orion"* or *"Deliver 5,000 Alloys to Frontier Hub"*) with shared progress bars and exclusive cosmetics/titles.
- [x] **Public Server Browser & Discovery**: Lightweight server list / LAN UDP auto-discovery in the Title Menu so players can join local or public universes without typing IP:port.

### Priority 5 — Release, UX & Distribution
- [x] **Gamepad / HOTAS & Steam Deck Support**: Full controller mapping for flight, on-foot movement, radial quick-menus, and UI navigation.
- [x] **Localization (EN / FR)**: Externalize UI strings so players can switch cleanly between English and French in `Esc > Settings`.
- [x] **Packaging & Releases**: Automated tagged GitHub Releases with Windows zip/installer, Linux AppImage/Flatpak, and optional bundled Poly Haven CC0 material pack.
