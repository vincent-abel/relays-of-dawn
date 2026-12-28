# Changelog

All notable changes to **Relays of Dawn** are documented in this file.
The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/).

## [Unreleased]

### Added
- **Accounts**: On a server, the Multiplayer page of the menu has an Account page. A login and a password protect the pilot who is playing, and sign him in from another machine. Playing without an account is still possible. Changing the password makes the other machines sign in again, and repeated wrong passwords have to wait. `relays-of-dawn-server --reset-password LOGIN` gives a new password to a player who has forgotten theirs.
- **Encrypted Connections (Protocol v15)**: Everything between the game and a server goes through TLS 1.3. Each server has a key, made at its first start in a `.key` file beside its database. The game remembers it, and does not join when it has changed unless the player accepts the new one. Building now needs OpenSSL 3.

### Fixed
- **No Profit Without Travelling**: Each unit of a trade order is now paid at the price it finds, so buying and selling back in the same market always loses the merchant's margin. Beacon Pylons reduce that margin (from 4 % to 1 % with four pylons) instead of adding up to 16 % to prices, and the modules of an outpost enlarge its stock without raising its prices.
- **The Same Pilot at Each Connection**: A server recognises a returning pilot by a secret kept in `identities.txt`, a different one for each server, so credits, parcels and squad are found again. `--identity-file` chooses another file, for two pilots on one machine.
- **Accounts Kept by the Server**: Purchases, upgrades, contracts, mining, energy cores, crafting, trade links and one-time rewards go through the server, which works out the prices and keeps the result. The credits, materials, energy cores, upgrades and cargo of the solo game are set aside while online and given back afterwards.

### Changed
- On a server, setting an energy core, picking something up and refuelling at an outpost take being there, and the tip for a visit is given once per outpost and cooldown.
- Servers and games of earlier versions and of Protocol v15 cannot join each other. Parcels and credits left on a server by earlier versions stay there without an owner.

## [0.2.1] — 2026-12-28

### Fixed
- **Same Universe on Every Machine**: The compiler no longer joins a product and a sum into one rounding, which could give slightly different numbers from one build to another and stopped the Linux release.
- **Common 64-bit Processors**: The programs run on any 64-bit PC, whatever processor the build machine targets by default.
- **Windows Tests**: The codex and lore tests pass from a folder whose name has accents.

### Added
- **Version Number**: Shown in the corner of the title menu and of the pause menu.

## [0.2.0] — 2026-12-27

### Gameplay, Ship Systems & Outposts
- **8 × 5-Tier Ship Upgrades & Solar Fuel Scooping**: Added `fuelEfficiency`, `cargoCapacity`, `scannerSpeed`, `hyperdriveRange`, `probeStrength`, `thrusterOverdrive`, `fuelScoop` (corona scooping near stars), and `extractorRig`, with live `SHIP TELEMETRY` in the Market (`M`) and a 5-stage guided Core-Loop Milestone Tracker.
- **6 Hull Liveries & Cockpit HUD Themes**: Selectable paint schemes (*Default*, *Dawn Gold*, *Obsidian*, *Cobalt*, *Crimson*, *Pearl*) and matching cockpit MFD accents persisted in `settings.txt` (`--livery`) and synced to peers.
- **Functional Outposts & Power/Storage Grid**: Added functional benefits for `HabitatPod`, `LandingPad` (free refuel + `-15%` upgrade discount), `WatchTower`, and `BeaconPylon`, plus `SolarArray` (`+25 MW`) and `StorageCrate` capacity modules with `OUTPOST OPS` power/storage HUD readouts.
- **Multi-Resource Gathering & Blueprint Crafting**: Expanded gathering into biome-weighted `Silicates`, `RareMetals`, `CryoIce`, and `ExoticShards` with 4 craftable blueprints in the `Crafting` tab (`M`).
- **Explorer Reputation (6 Ranks)**: Added progression from *Drifter* to *Dawn Architect* with rank perks and "Reignite the Network" relay bounties.

### Universe, Navigation & Planetary Immersion
- **Multi-Hop Galactic Route Planner & 3D Route Lines**: Added corridor A* multi-hop planning, flight `NAV ROUTE` HUD strip with auto-advance, and glowing 3D galaxy route lines with numbered hop diamonds.
- **Traversable Space Wormholes**: Added bidirectional zero-fuel spatial anomalies with Crockford `WH-XXXX-XXXX` codes, gravitic probe signatures, and iridescent vortex rendering.
- **31-Entry Explorer's Codex & 12 Ancient Dawn Chronicles**: Added persistent discovery tracking and galactic records (`Codex` tab in `L`), plus interactable Ancient Ruins monoliths (`E`) unlocking `DAWN-01..12` lore tablets and `--lost-earth` hints.
- **Volumetric Planetary Weather & Suit Thermal Survival**: Added deterministic planetary weather (`Clear`, `Overcast`, `Rain`, `Snow`, `DustStorm`, `AshWind`) with terrain/sky fog coupling, 3D world-space precipitation, wind audio, extreme-world thermal/hazard suit drain, `HabitatPod` shelter recharge, and Emergency Recall.

### Multiplayer (Protocol v9–v12)
- **Protocol v9 — Ranks, Co-op Beacons & Visitor Pads**: Synced Explorer Ranks on nameplates and chat, added `Shift+B` Co-op Waypoint Beacons with 3D diamonds, `Online` roster tab in `L`, co-op relay reignition bonuses, and visitor-open `LandingPad` refueling with hospitality tips.
- **Protocol v10 — Livery Peer Sync**: Broadcast and render remote players' selected ship hull liveries in real time.
- **Protocol v11 — Server-Side Outpost Yield & Parcel Permissions**: Moved multiplayer outpost yield accrual into SQLite `WorldStore` and added `Shift+P` owner parcel policies (`Private`, `Visitors`, `OpenBuild`, `Squad`).
- **Protocol v12 — Squads, Galactic Community Events & LAN Discovery**:
  - Persistent **Squads / Explorer Guilds** with `/squad` commands, `[TAG]` badges, and `Squad` shared outpost building.
  - Rotating **Galactic Community Events** persisted in SQLite with live `GALACTIC EVENT` progress strip in `L` and offline solo progression.
  - Cross-platform **LAN UDP Auto-Discovery** (UDP port `7778`) with a live server browser in **Title Menu → Multiplayer**.

### UX, Accessibility & Release CI
- **EN / FR Localization**: Externalized UI strings with live English / French switching in `Esc > Settings`.
- **Gamepad Support**: Controller mapping for flight, on-foot movement, and menu navigation.
- **Automated Release Packaging CI**: Added `.github/workflows/release.yml` to build, test, and publish tagged GitHub Releases for Linux (`relays-of-dawn-linux-x64.tar.gz`) and Windows (`relays-of-dawn-windows-x64.zip`) with SHA256 checksums.

## [0.1.0] — Foundation

- Infinite deterministic procedural universe (Milky Way + Yale BSC5 stars + Sol, ringed gas giants, nebulae, Kerr black holes).
- Seamless space-to-surface flight with 3 PBR ship designs (`modern`, `classic`, `runic`) and 3D interior cockpits.
- Dawn Relays and Wormhole Relays with Crockford Base32 addressing and EVE-style 3D triangulation probe scanning.
- Living worlds with 4 civilization eras (Prehistoric, Medieval, Industrial, Sci-Fi Metropolis), auroras, oceans, and flora/fauna.
- Modular parcel claiming and outpost building across 3 architectural styles (`Orbital Clean`, `Frontier Composite`, `Basalt Monolith`).
- 8-commodity trade economy, courier contracts, `--lost-earth` quest, procedural 12-theme soundtrack, and dedicated TCP + SQLite multiplayer server.
