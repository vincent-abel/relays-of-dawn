#include "server/world_store.h"

#include "net/tls.h"

#include <sqlite3.h>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <utility>

#include "build/outpost_ops.h"
#include "build/prefabs.h"
#include "galaxy/galaxy.h"
#include "galaxy/real_stars.h"
#include "galaxy/system.h"
#include "planet/civilization.h"
#include "planet/landmarks.h"
#include "planet/site.h"
#include "planet/terrain.h"
#include "scan/probes.h"
#include "world/address.h"
#include "world/codex.h"
#include "world/crafting.h"
#include "world/gameplay.h"
#include "world/lore.h"
#include "world/milestones.h"
#include "world/npc_traffic.h"
#include "world/quest.h"
#include "world/reputation.h"
#include "world/resources.h"

namespace wx::server {

namespace {

class Stmt {
public:
    Stmt() = default;
    ~Stmt() { reset(); }
    Stmt(const Stmt&) = delete;
    Stmt& operator=(const Stmt&) = delete;

    bool prepare(sqlite3* db, const char* sql, std::string& error) {
        reset();
        if (sqlite3_prepare_v2(db, sql, -1, &stmt_, nullptr) != SQLITE_OK) {
            error = sqlite3_errmsg(db);
            return false;
        }
        return true;
    }

    sqlite3_stmt* get() const { return stmt_; }

    void reset() {
        if (stmt_) {
            sqlite3_finalize(stmt_);
            stmt_ = nullptr;
        }
    }

private:
    sqlite3_stmt* stmt_ = nullptr;
};

int64_t toSigned64(uint64_t v) { return std::bit_cast<int64_t>(v); }
uint64_t toUnsigned64(int64_t v) { return std::bit_cast<uint64_t>(v); }

void bindText(sqlite3_stmt* s, int idx, const std::string& text) {
    sqlite3_bind_text(s, idx, text.c_str(), int(text.size()), SQLITE_TRANSIENT);
}

std::string colText(sqlite3_stmt* s, int col) {
    const unsigned char* txt = sqlite3_column_text(s, col);
    const int bytes = sqlite3_column_bytes(s, col);
    return txt ? std::string(reinterpret_cast<const char*>(txt), size_t(bytes)) : std::string();
}

void bindPlanet(sqlite3_stmt* s, int startIdx, const PlanetKey& p) {
    sqlite3_bind_int64(s, startIdx + 0, p.galaxy.x);
    sqlite3_bind_int64(s, startIdx + 1, p.galaxy.y);
    sqlite3_bind_int64(s, startIdx + 2, p.galaxy.z);
    sqlite3_bind_int(s, startIdx + 3, p.star.cell.level);
    sqlite3_bind_int(s, startIdx + 4, p.star.cell.x);
    sqlite3_bind_int(s, startIdx + 5, p.star.cell.y);
    sqlite3_bind_int(s, startIdx + 6, p.star.cell.z);
    sqlite3_bind_int64(s, startIdx + 7, int64_t(p.star.index));
    sqlite3_bind_int(s, startIdx + 8, p.planet);
}

PlanetKey colPlanet(sqlite3_stmt* s, int startCol) {
    PlanetKey p;
    p.galaxy.x = sqlite3_column_int64(s, startCol + 0);
    p.galaxy.y = sqlite3_column_int64(s, startCol + 1);
    p.galaxy.z = sqlite3_column_int64(s, startCol + 2);
    p.star.cell.level = sqlite3_column_int(s, startCol + 3);
    p.star.cell.x = sqlite3_column_int(s, startCol + 4);
    p.star.cell.y = sqlite3_column_int(s, startCol + 5);
    p.star.cell.z = sqlite3_column_int(s, startCol + 6);
    p.star.index = uint32_t(sqlite3_column_int64(s, startCol + 7));
    p.planet = sqlite3_column_int(s, startCol + 8);
    return p;
}

bool execSql(sqlite3* db, const char* sql, std::string& error) {
    char* errmsg = nullptr;
    if (sqlite3_exec(db, sql, nullptr, nullptr, &errmsg) != SQLITE_OK) {
        error = errmsg ? errmsg : sqlite3_errmsg(db);
        sqlite3_free(errmsg);
        return false;
    }
    return true;
}

double surfaceDistM(const dvec3& a, const dvec3& b, double radiusKm) {
    const double cosAngle = clampd(dot(a, b), -1.0, 1.0);
    return std::acos(cosAngle) * radiusKm * 1000.0;
}

}  // namespace

WorldStore::~WorldStore() { close(); }

bool WorldStore::open(const std::string& dbPath, uint64_t seed, std::string& error) {
    close();
    seed_ = seed;
    universe_ = std::make_unique<Universe>(seed_);
    planetCache_.clear();
    planetCacheLru_.clear();
    resourceCache_.clear();
    hub_ = findHubPlanet(seed_);
    ledger_.begin(seed_, hub_);

    // The path is UTF-8, which is what sqlite3_open takes on every system (on Windows it opens it
    // through the wide functions itself).
    if (sqlite3_open(dbPath.c_str(), &db_) != SQLITE_OK) {
        error = db_ ? sqlite3_errmsg(db_) : "sqlite3_open failed";
        close();
        return false;
    }

    sqlite3_busy_timeout(db_, 2000);      // a password is reset while the server runs
    if (!execSql(db_, "PRAGMA foreign_keys = ON;", error)) {
        close();
        return false;
    }
    if (dbPath != ":memory:") {
        std::string walErr;
        execSql(db_, "PRAGMA journal_mode = WAL;", walErr);
        execSql(db_, "PRAGMA synchronous = NORMAL;", walErr);
    }

    if (!initSchema(error) || !loadLedger(error)) {
        close();
        return false;
    }
    return true;
}

void WorldStore::close() {
    if (db_) {
        sqlite3_close(db_);
        db_ = nullptr;
    }
    universe_.reset();
    planetCache_.clear();
    planetCacheLru_.clear();
    resourceCache_.clear();
}

bool WorldStore::initSchema(std::string& error) {
    static constexpr const char* kSchemaSql = R"(
        CREATE TABLE IF NOT EXISTS discoveries (
            galaxy_x INTEGER NOT NULL,
            galaxy_y INTEGER NOT NULL,
            galaxy_z INTEGER NOT NULL,
            cell_level INTEGER NOT NULL,
            cell_x INTEGER NOT NULL,
            cell_y INTEGER NOT NULL,
            cell_z INTEGER NOT NULL,
            star_idx INTEGER NOT NULL,
            planet_idx INTEGER NOT NULL,
            custom_name TEXT NOT NULL,
            discoverer_name TEXT NOT NULL,
            discovered_at INTEGER NOT NULL,
            PRIMARY KEY (galaxy_x, galaxy_y, galaxy_z, cell_level, cell_x, cell_y, cell_z, star_idx, planet_idx)
        );
        CREATE TABLE IF NOT EXISTS parcels (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            galaxy_x INTEGER NOT NULL,
            galaxy_y INTEGER NOT NULL,
            galaxy_z INTEGER NOT NULL,
            cell_level INTEGER NOT NULL,
            cell_x INTEGER NOT NULL,
            cell_y INTEGER NOT NULL,
            cell_z INTEGER NOT NULL,
            star_idx INTEGER NOT NULL,
            planet_idx INTEGER NOT NULL,
            owner_id INTEGER NOT NULL,
            owner_name TEXT NOT NULL,
            title TEXT NOT NULL,
            dir_x REAL NOT NULL,
            dir_y REAL NOT NULL,
            dir_z REAL NOT NULL,
            height_km REAL NOT NULL,
            radius_m REAL NOT NULL,
            flags INTEGER NOT NULL,
            created_at INTEGER NOT NULL,
            style INTEGER NOT NULL DEFAULT 0,
            access_policy INTEGER NOT NULL DEFAULT 1,
            last_yield_epoch INTEGER NOT NULL DEFAULT 0
        );
        CREATE INDEX IF NOT EXISTS idx_parcels_planet
            ON parcels(galaxy_x, galaxy_y, galaxy_z, cell_level, cell_x, cell_y, cell_z, star_idx, planet_idx);
        CREATE TABLE IF NOT EXISTS structures (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            parcel_id INTEGER NOT NULL REFERENCES parcels(id) ON DELETE CASCADE,
            prefab_id INTEGER NOT NULL,
            x REAL NOT NULL,
            y REAL NOT NULL,
            z REAL NOT NULL,
            yaw REAL NOT NULL,
            scale REAL NOT NULL,
            material INTEGER NOT NULL,
            color_rgba INTEGER NOT NULL,
            owner_id INTEGER NOT NULL
        );
        CREATE INDEX IF NOT EXISTS idx_structures_parcel ON structures(parcel_id);
        CREATE TABLE IF NOT EXISTS beacons (
            code TEXT PRIMARY KEY,
            galaxy_x INTEGER NOT NULL,
            galaxy_y INTEGER NOT NULL,
            galaxy_z INTEGER NOT NULL,
            cell_level INTEGER NOT NULL,
            cell_x INTEGER NOT NULL,
            cell_y INTEGER NOT NULL,
            cell_z INTEGER NOT NULL,
            star_idx INTEGER NOT NULL,
            planet_idx INTEGER NOT NULL,
            title TEXT NOT NULL,
            owner_name TEXT NOT NULL,
            visits INTEGER NOT NULL DEFAULT 0
        );
        CREATE INDEX IF NOT EXISTS idx_beacons_planet
            ON beacons(galaxy_x, galaxy_y, galaxy_z, cell_level, cell_x, cell_y, cell_z, star_idx, planet_idx);
        CREATE TABLE IF NOT EXISTS gates (
            galaxy_x INTEGER NOT NULL,
            galaxy_y INTEGER NOT NULL,
            galaxy_z INTEGER NOT NULL,
            cell_level INTEGER NOT NULL,
            cell_x INTEGER NOT NULL,
            cell_y INTEGER NOT NULL,
            cell_z INTEGER NOT NULL,
            star_idx INTEGER NOT NULL,
            planet_idx INTEGER NOT NULL,
            cores INTEGER NOT NULL,
            lit_by TEXT NOT NULL,
            lit_at INTEGER NOT NULL,
            PRIMARY KEY (galaxy_x, galaxy_y, galaxy_z, cell_level, cell_x, cell_y, cell_z, star_idx, planet_idx)
        );
        CREATE TABLE IF NOT EXISTS taken (
            galaxy_x INTEGER NOT NULL,
            galaxy_y INTEGER NOT NULL,
            galaxy_z INTEGER NOT NULL,
            cell_level INTEGER NOT NULL,
            cell_x INTEGER NOT NULL,
            cell_y INTEGER NOT NULL,
            cell_z INTEGER NOT NULL,
            star_idx INTEGER NOT NULL,
            planet_idx INTEGER NOT NULL,
            resource_id INTEGER NOT NULL,
            taken_by TEXT NOT NULL,
            taken_at INTEGER NOT NULL,
            PRIMARY KEY (galaxy_x, galaxy_y, galaxy_z, cell_level, cell_x, cell_y, cell_z, star_idx, planet_idx, resource_id)
        );
        CREATE TABLE IF NOT EXISTS market_states (
            galaxy_x INTEGER NOT NULL,
            galaxy_y INTEGER NOT NULL,
            galaxy_z INTEGER NOT NULL,
            cell_level INTEGER NOT NULL,
            cell_x INTEGER NOT NULL,
            cell_y INTEGER NOT NULL,
            cell_z INTEGER NOT NULL,
            star_idx INTEGER NOT NULL,
            planet_idx INTEGER NOT NULL,
            commodity_id INTEGER NOT NULL,
            stock INTEGER NOT NULL,
            price_mult REAL NOT NULL,
            updated_at INTEGER NOT NULL,
            PRIMARY KEY (galaxy_x, galaxy_y, galaxy_z, cell_level, cell_x, cell_y, cell_z, star_idx, planet_idx, commodity_id)
        );
        CREATE TABLE IF NOT EXISTS squads (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            tag TEXT NOT NULL UNIQUE,
            name TEXT NOT NULL,
            leader_id INTEGER NOT NULL,
            created_at INTEGER NOT NULL
        );
        CREATE TABLE IF NOT EXISTS squad_members (
            player_id INTEGER PRIMARY KEY,
            squad_id INTEGER NOT NULL REFERENCES squads(id) ON DELETE CASCADE,
            player_name TEXT NOT NULL
        );
        CREATE INDEX IF NOT EXISTS idx_squad_members_squad ON squad_members(squad_id);
        CREATE TABLE IF NOT EXISTS community_events (
            id INTEGER PRIMARY KEY CHECK (id = 1),
            cycle_id INTEGER NOT NULL,
            kind INTEGER NOT NULL,
            progress INTEGER NOT NULL,
            target INTEGER NOT NULL,
            reward_credits INTEGER NOT NULL,
            reward_xp INTEGER NOT NULL,
            title TEXT NOT NULL
        );
        CREATE TABLE IF NOT EXISTS player_wallets (
            player_id INTEGER PRIMARY KEY,
            credits INTEGER NOT NULL DEFAULT 1000,
            materials REAL NOT NULL DEFAULT 100.0,
            cargo_blob TEXT NOT NULL DEFAULT '0,0,0,0,0,0,0,0',
            rare_blob TEXT NOT NULL DEFAULT '',
            upgrades_blob TEXT NOT NULL DEFAULT '',
            contract BLOB,
            cores INTEGER NOT NULL DEFAULT 0
        );
        CREATE TABLE IF NOT EXISTS players (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            token TEXT UNIQUE,
            name TEXT NOT NULL,
            seen_at INTEGER NOT NULL
        );
        CREATE TABLE IF NOT EXISTS player_tokens (
            token_digest TEXT PRIMARY KEY,
            player_id INTEGER NOT NULL,
            seen_at INTEGER NOT NULL
        );
        CREATE INDEX IF NOT EXISTS idx_player_tokens_player ON player_tokens(player_id);
        CREATE TABLE IF NOT EXISTS accounts (
            player_id INTEGER PRIMARY KEY,
            login TEXT NOT NULL UNIQUE,
            password TEXT NOT NULL,
            created_at INTEGER NOT NULL
        );
        CREATE TABLE IF NOT EXISTS player_claims (
            player_id INTEGER NOT NULL,
            claim TEXT NOT NULL,
            PRIMARY KEY (player_id, claim)
        );
        CREATE TABLE IF NOT EXISTS player_links (
            player_id INTEGER NOT NULL,
            galaxy_x INTEGER NOT NULL,
            galaxy_y INTEGER NOT NULL,
            galaxy_z INTEGER NOT NULL,
            cell_level INTEGER NOT NULL,
            cell_x INTEGER NOT NULL,
            cell_y INTEGER NOT NULL,
            cell_z INTEGER NOT NULL,
            star_idx INTEGER NOT NULL,
            planet_idx INTEGER NOT NULL,
            PRIMARY KEY (player_id, galaxy_x, galaxy_y, galaxy_z, cell_level, cell_x, cell_y, cell_z, star_idx, planet_idx)
        );
        CREATE TABLE IF NOT EXISTS mined (
            player_id INTEGER NOT NULL,
            galaxy_x INTEGER NOT NULL,
            galaxy_y INTEGER NOT NULL,
            galaxy_z INTEGER NOT NULL,
            cell_level INTEGER NOT NULL,
            cell_x INTEGER NOT NULL,
            cell_y INTEGER NOT NULL,
            cell_z INTEGER NOT NULL,
            star_idx INTEGER NOT NULL,
            planet_idx INTEGER NOT NULL,
            resource_id INTEGER NOT NULL,
            units REAL NOT NULL,
            PRIMARY KEY (player_id, galaxy_x, galaxy_y, galaxy_z, cell_level, cell_x, cell_y, cell_z, star_idx, planet_idx, resource_id)
        );
    )";
    if (!execSql(db_, kSchemaSql, error)) return false;

    // Databases made just before kept the tokens themselves, one for each pilot.
    std::vector<std::pair<std::string, PlayerId>> plainTokens;
    {
        Stmt q;
        if (!q.prepare(db_, "SELECT token, id FROM players WHERE token IS NOT NULL;", error)) return false;
        while (sqlite3_step(q.get()) == SQLITE_ROW) plainTokens.emplace_back(colText(q.get(), 0), toUnsigned64(sqlite3_column_int64(q.get(), 1)));
    }
    for (const auto& [token, id] : plainTokens) {
        if (!bindToken(token, id, 0)) {
            error = "cannot keep the pilots of this database";
            return false;
        }
    }
    if (!plainTokens.empty() && !execSql(db_, "UPDATE players SET token=NULL;", error)) return false;

    // Backwards-compatible migration for existing DBs created before parcels.style / access_policy / last_yield_epoch existed.
    bool hasStyleCol = false;
    bool hasAccessPolicyCol = false;
    bool hasLastYieldEpochCol = false;
    {
        Stmt info;
        if (!info.prepare(db_, "PRAGMA table_info(parcels);", error)) return false;
        while (sqlite3_step(info.get()) == SQLITE_ROW) {
            const std::string col = colText(info.get(), 1);
            if (col == "style") hasStyleCol = true;
            else if (col == "access_policy") hasAccessPolicyCol = true;
            else if (col == "last_yield_epoch") hasLastYieldEpochCol = true;
        }
    }
    if (!hasStyleCol) {
        if (!execSql(db_, "ALTER TABLE parcels ADD COLUMN style INTEGER NOT NULL DEFAULT 0;", error)) return false;
    }
    if (!hasAccessPolicyCol) {
        if (!execSql(db_, "ALTER TABLE parcels ADD COLUMN access_policy INTEGER NOT NULL DEFAULT 1;", error)) return false;
    }
    if (!hasLastYieldEpochCol) {
        if (!execSql(db_, "ALTER TABLE parcels ADD COLUMN last_yield_epoch INTEGER NOT NULL DEFAULT 0;", error)) return false;
    }

    // Accounts of before protocol 14 held no more than credits, materials and cargo.
    bool hasAccountCols = false;
    {
        Stmt info;
        if (!info.prepare(db_, "PRAGMA table_info(player_wallets);", error)) return false;
        while (sqlite3_step(info.get()) == SQLITE_ROW) hasAccountCols |= colText(info.get(), 1) == "contract";
    }
    if (!hasAccountCols && !execSql(db_,
                                    "ALTER TABLE player_wallets ADD COLUMN rare_blob TEXT NOT NULL DEFAULT '';"
                                    "ALTER TABLE player_wallets ADD COLUMN upgrades_blob TEXT NOT NULL DEFAULT '';"
                                    "ALTER TABLE player_wallets ADD COLUMN contract BLOB;"
                                    "ALTER TABLE player_wallets ADD COLUMN cores INTEGER NOT NULL DEFAULT 0;",
                                    error)) {
        return false;
    }
    // Their player numbers started again at 1 with each run of the server: the first number given now
    // comes after all of those, so that nobody inherits what a stranger left.
    return execSql(db_,
                   "INSERT INTO sqlite_sequence (name, seq) SELECT 'players', MAX(id) FROM ("
                   "SELECT player_id AS id FROM player_wallets UNION ALL SELECT owner_id FROM parcels UNION ALL "
                   "SELECT owner_id FROM structures UNION ALL SELECT player_id FROM squad_members) "
                   "WHERE NOT EXISTS (SELECT 1 FROM sqlite_sequence WHERE name = 'players') HAVING MAX(id) > 0;",
                   error);
}

PlanetKey WorldStore::findHubPlanet(uint64_t seed) {
    Universe u(seed);
    const GalaxyDesc homeDesc = u.home();
    const Galaxy g(homeDesc.params);
    if (g.params().isMilkyWay) return kEarthPlanetKey;

    std::optional<PlanetKey> fallbackGate;
    // Scan level-1 cells near the solar neighbourhood first, then near the core.
    const int baseX[] = {398, 406, 128, 0};
    for (int bx : baseX) {
        for (int r = 0; r <= 12; ++r) {
            for (int dx = -r; dx <= r; ++dx) {
                for (int dz = -r; dz <= r; ++dz) {
                    if (std::max(std::abs(dx), std::abs(dz)) != r) continue;
                    const CellKey cell{1, bx + dx, 0, dz};
                    GateWorld gw;
                    if (!gateWorldOfCell(g, cell, gw)) continue;
                    const StarSystem sys = generateSystem(g, gw.star, gw.starData);
                    if (gw.planet >= 0 && size_t(gw.planet) < sys.planets.size()) {
                        const Planet& p = sys.planets[size_t(gw.planet)];
                        if (p.city) return PlanetKey{homeDesc.cell, gw.star, gw.planet};
                        if (!fallbackGate) fallbackGate = PlanetKey{homeDesc.cell, gw.star, gw.planet};
                    }
                }
            }
        }
    }
    if (fallbackGate) return *fallbackGate;
    return PlanetKey{homeDesc.cell, StarId{{1, 398, 0, 0}, 0}, 0};
}

bool WorldStore::systemAt(const GalaxyCell& galaxy, const StarId& star, StarSystem& out) {
    if (!universe_ || star.cell.level < 0 || star.cell.level >= kLevels) return false;
    const auto gal = universe_->galaxyAt(galaxy);
    if (!gal) return false;
    const Galaxy g(gal->params);
    const std::vector<Star> stars = g.generateCell(star.cell);
    if (star.index >= stars.size()) return false;
    out = generateSystem(g, star, stars[star.index]);
    return true;
}

bool WorldStore::systemOf(const PlanetKey& planet, StarSystem& out) {
    return planet.planet >= 0 && systemAt(planet.galaxy, planet.star, out) && size_t(planet.planet) < out.planets.size();
}

void WorldStore::setMaxPlanetCacheEntries(size_t maxEntries) {
    maxPlanetCacheEntries_ = maxEntries;
    while (planetCache_.size() > maxPlanetCacheEntries_ && !planetCacheLru_.empty()) {
        planetCache_.erase(planetCacheLru_.back());
        planetCacheLru_.pop_back();
    }
}

PlanetGeometry WorldStore::resolvePlanet(const PlanetKey& planet) {
    if (planet.planet < 0 || !universe_) return {};
    if (auto it = planetCache_.find(planet); it != planetCache_.end()) {
        planetCacheLru_.splice(planetCacheLru_.begin(), planetCacheLru_, it->second.second);
        return it->second.first;
    }

    PlanetGeometry geom;
    StarSystem sys;
    if (systemOf(planet, sys)) {
        const Planet& p = sys.planets[size_t(planet.planet)];
        const Terrain t(p);
        geom.valid = true;
        geom.landable = t.solid();
        geom.radiusKm = p.radiusKm;
        geom.hasGateSite = t.hasSite();
        geom.gateSiteDir = t.siteDir();
        geom.hasGate = p.gate;
    }
    if (maxPlanetCacheEntries_ > 0) {
        while (planetCache_.size() >= maxPlanetCacheEntries_ && !planetCacheLru_.empty()) {
            planetCache_.erase(planetCacheLru_.back());
            planetCacheLru_.pop_back();
        }
        planetCacheLru_.push_front(planet);
        planetCache_.emplace(planet, std::make_pair(geom, planetCacheLru_.begin()));
    }
    return geom;
}

bool WorldStore::findDiscovery(const PlanetKey& planet, std::optional<DiscoveryRecord>& out, std::string& error) {
    out.reset();
    Stmt st;
    if (!st.prepare(db_,
                    "SELECT custom_name, discoverer_name, discovered_at FROM discoveries "
                    "WHERE galaxy_x=? AND galaxy_y=? AND galaxy_z=? AND cell_level=? "
                    "AND cell_x=? AND cell_y=? AND cell_z=? AND star_idx=? AND planet_idx=?;",
                    error)) {
        return false;
    }
    bindPlanet(st.get(), 1, planet);
    const int rc = sqlite3_step(st.get());
    if (rc == SQLITE_ROW) {
        out = DiscoveryRecord{planet, colText(st.get(), 0), colText(st.get(), 1), toUnsigned64(sqlite3_column_int64(st.get(), 2))};
    } else if (rc != SQLITE_DONE) {
        error = sqlite3_errmsg(db_);
        return false;
    }
    return true;
}

bool WorldStore::loadPlanetSnapshot(const PlanetKey& planet, net::PlanetSnapshotMsg& out, std::string& error) {
    out = net::PlanetSnapshotMsg{};
    out.planet = planet;
    if (!db_) {
        error = "database not open";
        return false;
    }

    {
        std::optional<DiscoveryRecord> discovery;
        if (!findDiscovery(planet, discovery, error)) return false;
        out.hasDiscovery = discovery.has_value();
        if (discovery) out.discovery = *discovery;
    }

    {
        Stmt st;
        if (!st.prepare(db_,
                        "SELECT id, owner_id, owner_name, title, dir_x, dir_y, dir_z, height_km, radius_m, flags, created_at, style, access_policy "
                        "FROM parcels "
                        "WHERE galaxy_x=? AND galaxy_y=? AND galaxy_z=? AND cell_level=? "
                        "AND cell_x=? AND cell_y=? AND cell_z=? AND star_idx=? AND planet_idx=? "
                        "ORDER BY id ASC;",
                        error)) {
            return false;
        }
        bindPlanet(st.get(), 1, planet);
        int rc = SQLITE_OK;
        while ((rc = sqlite3_step(st.get())) == SQLITE_ROW) {
            ParcelRecord pr;
            pr.id = toUnsigned64(sqlite3_column_int64(st.get(), 0));
            pr.planet = planet;
            pr.ownerId = toUnsigned64(sqlite3_column_int64(st.get(), 1));
            pr.ownerName = colText(st.get(), 2);
            pr.title = colText(st.get(), 3);
            pr.anchorDir = {sqlite3_column_double(st.get(), 4), sqlite3_column_double(st.get(), 5), sqlite3_column_double(st.get(), 6)};
            pr.anchorHeightKm = sqlite3_column_double(st.get(), 7);
            pr.radiusM = float(sqlite3_column_double(st.get(), 8));
            pr.flags = uint32_t(sqlite3_column_int64(st.get(), 9));
            pr.createdAt = toUnsigned64(sqlite3_column_int64(st.get(), 10));
            const int rawStyle = sqlite3_column_int(st.get(), 11);
            pr.style = (rawStyle >= 0 && size_t(rawStyle) < build::kOutpostStyleCount) ? uint8_t(rawStyle) : 0;
            const int rawPolicy = sqlite3_column_int(st.get(), 12);
            pr.accessPolicy = (rawPolicy >= 0 && isValidParcelAccessPolicy(uint8_t(rawPolicy)))
                                  ? uint8_t(rawPolicy)
                                  : uint8_t(ParcelAccessPolicy::Visitors);
            out.parcels.push_back(std::move(pr));
        }
        if (rc != SQLITE_DONE) {
            error = sqlite3_errmsg(db_);
            return false;
        }
    }

    {
        Stmt st;
        if (!st.prepare(db_,
                        "SELECT s.id, s.parcel_id, s.prefab_id, s.x, s.y, s.z, s.yaw, s.scale, s.material, s.color_rgba, s.owner_id "
                        "FROM structures s JOIN parcels p ON s.parcel_id = p.id "
                        "WHERE p.galaxy_x=? AND p.galaxy_y=? AND p.galaxy_z=? AND p.cell_level=? "
                        "AND p.cell_x=? AND p.cell_y=? AND p.cell_z=? AND p.star_idx=? AND p.planet_idx=? "
                        "ORDER BY s.id ASC;",
                        error)) {
            return false;
        }
        bindPlanet(st.get(), 1, planet);
        int rc = SQLITE_OK;
        while ((rc = sqlite3_step(st.get())) == SQLITE_ROW) {
            StructureRecord sr;
            sr.id = toUnsigned64(sqlite3_column_int64(st.get(), 0));
            sr.parcelId = toUnsigned64(sqlite3_column_int64(st.get(), 1));
            sr.prefabId = uint16_t(sqlite3_column_int(st.get(), 2));
            sr.x = float(sqlite3_column_double(st.get(), 3));
            sr.y = float(sqlite3_column_double(st.get(), 4));
            sr.z = float(sqlite3_column_double(st.get(), 5));
            sr.yaw = float(sqlite3_column_double(st.get(), 6));
            sr.scale = float(sqlite3_column_double(st.get(), 7));
            sr.material = uint8_t(sqlite3_column_int(st.get(), 8));
            sr.colorRgba = uint32_t(sqlite3_column_int64(st.get(), 9));
            sr.ownerId = toUnsigned64(sqlite3_column_int64(st.get(), 10));
            out.structures.push_back(sr);
        }
        if (rc != SQLITE_DONE) {
            error = sqlite3_errmsg(db_);
            return false;
        }
    }

    return true;
}

ActionError WorldStore::claimPlanet(const PlanetKey& planet, const std::string& typed, const std::string& discovererName,
                                    uint64_t nowMs, DiscoveryRecord& outRecord, std::string& outMsg) {
    if (!db_) {
        outMsg = "database unavailable";
        return ActionError::InternalError;
    }
    const std::string customName = cleanWorldName(typed);
    if (customName.empty()) {
        outMsg = "a name is made of letters, digits, spaces and hyphens";
        return ActionError::InvalidArgument;
    }
    if (isSolPlanet(planet)) {
        outMsg = "the planets of Sol have their names already";
        return ActionError::ProtectedZone;
    }
    const PlanetGeometry geom = resolvePlanet(planet);
    if (!geom.valid) {
        outMsg = "unknown planet";
        return ActionError::NotFound;
    }

    std::string sqlErr;
    std::optional<DiscoveryRecord> first;
    if (!findDiscovery(planet, first, sqlErr)) {
        outMsg = sqlErr;
        return ActionError::InternalError;
    }
    if (first) {
        outRecord = *first;
        outMsg = first->discovererName + " named it first: " + first->customName;
        return ActionError::AlreadyExists;
    }

    Stmt ins;
    if (!ins.prepare(db_,
                     "INSERT INTO discoveries "
                     "(galaxy_x, galaxy_y, galaxy_z, cell_level, cell_x, cell_y, cell_z, star_idx, planet_idx, "
                     "custom_name, discoverer_name, discovered_at) VALUES (?,?,?,?,?,?,?,?,?,?,?,?);",
                     sqlErr)) {
        outMsg = sqlErr;
        return ActionError::InternalError;
    }
    bindPlanet(ins.get(), 1, planet);
    bindText(ins.get(), 10, customName);
    bindText(ins.get(), 11, discovererName.substr(0, kMaxPlayerNameLen));
    sqlite3_bind_int64(ins.get(), 12, toSigned64(nowMs));
    if (sqlite3_step(ins.get()) != SQLITE_DONE) {
        outMsg = sqlite3_errmsg(db_);
        return ActionError::InternalError;
    }

    outRecord = {planet, customName, discovererName.substr(0, kMaxPlayerNameLen), nowMs};
    outMsg = "World named " + customName;
    return ActionError::Ok;
}

ActionError WorldStore::claimParcel(const PlanetKey& planet, uint64_t ownerId, const std::string& ownerName, const std::string& title,
                                    const dvec3& anchorDir, double anchorHeightKm, float radiusM, uint32_t flags, uint64_t nowMs,
                                    ParcelRecord& outRecord, std::string& outMsg, uint8_t style, uint64_t yieldEpochSec) {
    if (!db_) {
        outMsg = "database unavailable";
        return ActionError::InternalError;
    }
    if (!build::isValidOutpostStyle(style)) {
        outMsg = "invalid outpost style";
        return ActionError::InvalidArgument;
    }
    if (title.empty() || title.size() > kMaxTitleLen) {
        outMsg = "invalid parcel title";
        return ActionError::InvalidArgument;
    }
    if (!std::isfinite(anchorHeightKm) || !std::isfinite(radiusM) || radiusM < kMinParcelRadiusM || radiusM > kMaxParcelRadiusM) {
        outMsg = "invalid parcel radius or height";
        return ActionError::InvalidArgument;
    }
    if (!std::isfinite(anchorDir.x) || !std::isfinite(anchorDir.y) || !std::isfinite(anchorDir.z) || length(anchorDir) < 1e-9) {
        outMsg = "invalid anchor direction";
        return ActionError::InvalidArgument;
    }

    const PlanetGeometry geom = resolvePlanet(planet);
    if (!geom.valid) {
        outMsg = "unknown planet";
        return ActionError::NotFound;
    }
    if (!geom.landable) {
        outMsg = "planet has no solid surface";
        return ActionError::InvalidArgument;
    }

    const dvec3 dir = normalize(anchorDir);
    if (geom.hasGateSite) {
        const double distM = surfaceDistM(dir, geom.gateSiteDir, geom.radiusKm);
        const double minSafeM = kPlazaRadiusM + kGateProtectedMarginM + double(radiusM);
        if (distM < minSafeM) {
            outMsg = "too close to gate plaza";
            return ActionError::ProtectedZone;
        }
    }

    std::string sqlErr;
    {
        Stmt q;
        if (!q.prepare(db_,
                       "SELECT dir_x, dir_y, dir_z, radius_m FROM parcels "
                       "WHERE galaxy_x=? AND galaxy_y=? AND galaxy_z=? AND cell_level=? "
                       "AND cell_x=? AND cell_y=? AND cell_z=? AND star_idx=? AND planet_idx=?;",
                       sqlErr)) {
            outMsg = sqlErr;
            return ActionError::InternalError;
        }
        bindPlanet(q.get(), 1, planet);
        int rc = SQLITE_OK;
        while ((rc = sqlite3_step(q.get())) == SQLITE_ROW) {
            const dvec3 otherDir = normalize({sqlite3_column_double(q.get(), 0), sqlite3_column_double(q.get(), 1),
                                              sqlite3_column_double(q.get(), 2)});
            const double otherR = sqlite3_column_double(q.get(), 3);
            const double distM = surfaceDistM(dir, otherDir, geom.radiusKm);
            if (distM < otherR + double(radiusM)) {
                outMsg = "overlaps an existing parcel";
                return ActionError::Overlap;
            }
        }
        if (rc != SQLITE_DONE) {
            outMsg = sqlite3_errmsg(db_);
            return ActionError::InternalError;
        }
    }

    const uint8_t accessPolicy = (flags & kParcelCommunityBuild) ? uint8_t(ParcelAccessPolicy::OpenBuild)
                                 : (flags & kParcelPublicVisit)  ? uint8_t(ParcelAccessPolicy::Visitors)
                                                                 : uint8_t(ParcelAccessPolicy::Private);
    const uint64_t initYieldEpoch = yieldEpochSec > 0 ? yieldEpochSec
                                                      : (nowMs >= 1000000000000ull ? (nowMs / 1000ull) : 0ull);
    {
        Stmt ins;
        if (!ins.prepare(db_,
                         "INSERT INTO parcels "
                         "(galaxy_x, galaxy_y, galaxy_z, cell_level, cell_x, cell_y, cell_z, star_idx, planet_idx, "
                         "owner_id, owner_name, title, dir_x, dir_y, dir_z, height_km, radius_m, flags, created_at, style, "
                         "access_policy, last_yield_epoch) "
                         "VALUES (?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?);",
                         sqlErr)) {
            outMsg = sqlErr;
            return ActionError::InternalError;
        }
        bindPlanet(ins.get(), 1, planet);
        sqlite3_bind_int64(ins.get(), 10, toSigned64(ownerId));
        bindText(ins.get(), 11, ownerName.substr(0, kMaxPlayerNameLen));
        bindText(ins.get(), 12, title);
        sqlite3_bind_double(ins.get(), 13, dir.x);
        sqlite3_bind_double(ins.get(), 14, dir.y);
        sqlite3_bind_double(ins.get(), 15, dir.z);
        sqlite3_bind_double(ins.get(), 16, anchorHeightKm);
        sqlite3_bind_double(ins.get(), 17, double(radiusM));
        sqlite3_bind_int64(ins.get(), 18, int64_t(flags));
        sqlite3_bind_int64(ins.get(), 19, toSigned64(nowMs));
        sqlite3_bind_int(ins.get(), 20, int(style));
        sqlite3_bind_int(ins.get(), 21, int(accessPolicy));
        sqlite3_bind_int64(ins.get(), 22, toSigned64(initYieldEpoch));
        if (sqlite3_step(ins.get()) != SQLITE_DONE) {
            outMsg = sqlite3_errmsg(db_);
            return ActionError::InternalError;
        }
    }

    const ParcelId parcelId = uint64_t(sqlite3_last_insert_rowid(db_));
    if (flags & kParcelPublicVisit) {
        Stmt b;
        if (b.prepare(db_,
                      "INSERT OR REPLACE INTO beacons "
                      "(code, galaxy_x, galaxy_y, galaxy_z, cell_level, cell_x, cell_y, cell_z, star_idx, planet_idx, "
                      "title, owner_name, visits) VALUES (?,?,?,?,?,?,?,?,?,?,?,?,0);",
                      sqlErr)) {
            const std::string code = "P-" + std::to_string(parcelId);
            bindText(b.get(), 1, code);
            bindPlanet(b.get(), 2, planet);
            bindText(b.get(), 11, title);
            bindText(b.get(), 12, ownerName.substr(0, kMaxPlayerNameLen));
            sqlite3_step(b.get());
        }
    }

    outRecord = {parcelId, planet, ownerId, ownerName.substr(0, kMaxPlayerNameLen), title, dir, anchorHeightKm, radiusM, flags, nowMs, style, accessPolicy};
    outMsg = "parcel claimed";
    return ActionError::Ok;
}

ActionError WorldStore::setParcelStyle(const PlanetKey& planet, uint64_t requesterId, ParcelId parcelId, uint8_t style,
                                       std::string& outMsg) {
    if (!db_) {
        outMsg = "database unavailable";
        return ActionError::InternalError;
    }
    if (!build::isValidOutpostStyle(style)) {
        outMsg = "invalid outpost style";
        return ActionError::InvalidArgument;
    }

    std::string sqlErr;
    uint64_t parcelOwner = 0;
    {
        Stmt q;
        if (!q.prepare(db_,
                       "SELECT owner_id, galaxy_x, galaxy_y, galaxy_z, cell_level, cell_x, cell_y, cell_z, star_idx, planet_idx "
                       "FROM parcels WHERE id=?;",
                       sqlErr)) {
            outMsg = sqlErr;
            return ActionError::InternalError;
        }
        sqlite3_bind_int64(q.get(), 1, toSigned64(parcelId));
        const int rc = sqlite3_step(q.get());
        if (rc == SQLITE_DONE) {
            outMsg = "parcel not found";
            return ActionError::NotFound;
        }
        if (rc != SQLITE_ROW) {
            outMsg = sqlite3_errmsg(db_);
            return ActionError::InternalError;
        }
        parcelOwner = toUnsigned64(sqlite3_column_int64(q.get(), 0));
        PlanetKey parcelPlanet;
        parcelPlanet.galaxy = {sqlite3_column_int64(q.get(), 1), sqlite3_column_int64(q.get(), 2), sqlite3_column_int64(q.get(), 3)};
        parcelPlanet.star.cell = {sqlite3_column_int(q.get(), 4), sqlite3_column_int(q.get(), 5), sqlite3_column_int(q.get(), 6),
                                  sqlite3_column_int(q.get(), 7)};
        parcelPlanet.star.index = uint32_t(sqlite3_column_int64(q.get(), 8));
        parcelPlanet.planet = sqlite3_column_int(q.get(), 9);
        if (parcelPlanet != planet) {
            outMsg = "parcel is on a different planet";
            return ActionError::InvalidArgument;
        }
    }

    if (parcelOwner != requesterId) {
        outMsg = "only the parcel owner can change its style";
        return ActionError::PermissionDenied;
    }

    Stmt upd;
    if (!upd.prepare(db_, "UPDATE parcels SET style=? WHERE id=?;", sqlErr)) {
        outMsg = sqlErr;
        return ActionError::InternalError;
    }
    sqlite3_bind_int(upd.get(), 1, int(style));
    sqlite3_bind_int64(upd.get(), 2, toSigned64(parcelId));
    if (sqlite3_step(upd.get()) != SQLITE_DONE) {
        outMsg = sqlite3_errmsg(db_);
        return ActionError::InternalError;
    }
    outMsg.clear();
    return ActionError::Ok;
}

ActionError WorldStore::setParcelPolicy(const PlanetKey& planet, uint64_t requesterId, ParcelId parcelId,
                                        uint8_t accessPolicy, std::string& outMsg) {
    if (!db_) {
        outMsg = "database unavailable";
        return ActionError::InternalError;
    }
    if (!isValidParcelAccessPolicy(accessPolicy)) {
        outMsg = "invalid parcel access policy";
        return ActionError::InvalidArgument;
    }

    std::string sqlErr;
    uint64_t parcelOwner = 0;
    {
        Stmt q;
        if (!q.prepare(db_,
                       "SELECT owner_id, galaxy_x, galaxy_y, galaxy_z, cell_level, cell_x, cell_y, cell_z, star_idx, planet_idx "
                       "FROM parcels WHERE id=?;",
                       sqlErr)) {
            outMsg = sqlErr;
            return ActionError::InternalError;
        }
        sqlite3_bind_int64(q.get(), 1, toSigned64(parcelId));
        const int rc = sqlite3_step(q.get());
        if (rc == SQLITE_DONE) {
            outMsg = "parcel not found";
            return ActionError::NotFound;
        }
        if (rc != SQLITE_ROW) {
            outMsg = sqlite3_errmsg(db_);
            return ActionError::InternalError;
        }
        parcelOwner = toUnsigned64(sqlite3_column_int64(q.get(), 0));
        const PlanetKey parcelPlanet = colPlanet(q.get(), 1);
        if (parcelPlanet != planet) {
            outMsg = "parcel is on a different planet";
            return ActionError::InvalidArgument;
        }
    }

    if (parcelOwner != requesterId) {
        outMsg = "only the parcel owner can change its access policy";
        return ActionError::PermissionDenied;
    }

    Stmt upd;
    if (!upd.prepare(db_, "UPDATE parcels SET access_policy=? WHERE id=?;", sqlErr)) {
        outMsg = sqlErr;
        return ActionError::InternalError;
    }
    sqlite3_bind_int(upd.get(), 1, int(accessPolicy));
    sqlite3_bind_int64(upd.get(), 2, toSigned64(parcelId));
    if (sqlite3_step(upd.get()) != SQLITE_DONE) {
        outMsg = sqlite3_errmsg(db_);
        return ActionError::InternalError;
    }
    outMsg.clear();
    return ActionError::Ok;
}

ActionError WorldStore::collectParcelYield(const PlanetKey& planet, uint64_t requesterId, ParcelId parcelId,
                                           uint64_t nowEpochSec, net::OutpostYieldResultMsg& outResult) {
    outResult = net::OutpostYieldResultMsg{};
    outResult.parcelId = parcelId;
    if (!db_) {
        outResult.reason = "database unavailable";
        return ActionError::InternalError;
    }
    if (parcelId == 0) {
        outResult.reason = "invalid parcel";
        return ActionError::InvalidArgument;
    }

    std::string sqlErr;
    uint64_t parcelOwner = 0;
    uint64_t lastYieldEpoch = 0;
    {
        Stmt q;
        if (!q.prepare(db_,
                       "SELECT owner_id, last_yield_epoch, "
                       "galaxy_x, galaxy_y, galaxy_z, cell_level, cell_x, cell_y, cell_z, star_idx, planet_idx "
                       "FROM parcels WHERE id=?;",
                       sqlErr)) {
            outResult.reason = sqlErr;
            return ActionError::InternalError;
        }
        sqlite3_bind_int64(q.get(), 1, toSigned64(parcelId));
        const int rc = sqlite3_step(q.get());
        if (rc == SQLITE_DONE) {
            outResult.reason = "parcel not found";
            return ActionError::NotFound;
        }
        if (rc != SQLITE_ROW) {
            outResult.reason = sqlite3_errmsg(db_);
            return ActionError::InternalError;
        }
        parcelOwner = toUnsigned64(sqlite3_column_int64(q.get(), 0));
        lastYieldEpoch = toUnsigned64(sqlite3_column_int64(q.get(), 1));
        const PlanetKey parcelPlanet = colPlanet(q.get(), 2);
        if (parcelPlanet != planet) {
            outResult.reason = "parcel is on a different planet";
            return ActionError::InvalidArgument;
        }
    }

    if (parcelOwner != requesterId) {
        outResult.reason = "only the parcel owner can collect outpost yield";
        return ActionError::PermissionDenied;
    }

    std::vector<StructureRecord> structures;
    {
        Stmt q;
        if (!q.prepare(db_, "SELECT prefab_id FROM structures WHERE parcel_id=?;", sqlErr)) {
            outResult.reason = sqlErr;
            return ActionError::InternalError;
        }
        sqlite3_bind_int64(q.get(), 1, toSigned64(parcelId));
        int rc = SQLITE_OK;
        while ((rc = sqlite3_step(q.get())) == SQLITE_ROW) {
            StructureRecord s;
            s.parcelId = parcelId;
            s.prefabId = uint16_t(sqlite3_column_int(q.get(), 0));
            structures.push_back(s);
        }
        if (rc != SQLITE_DONE) {
            outResult.reason = sqlite3_errmsg(db_);
            return ActionError::InternalError;
        }
    }

    build::OutpostCapabilities caps = build::computeOutpostCapabilities(structures, parcelId);
    if (hasTradeLink(requesterId, planet)) caps.creditsPerMin *= kAutomatedTradeLinkYieldBonus;
    if (caps.habitatCount <= 0) {
        outResult.reason = "no habitat pods on this outpost";
        return ActionError::InvalidArgument;
    }

    if (lastYieldEpoch == 0) {
        Stmt upd;
        if (!upd.prepare(db_, "UPDATE parcels SET last_yield_epoch=? WHERE id=?;", sqlErr)) {
            outResult.reason = sqlErr;
            return ActionError::InternalError;
        }
        sqlite3_bind_int64(upd.get(), 1, toSigned64(nowEpochSec));
        sqlite3_bind_int64(upd.get(), 2, toSigned64(parcelId));
        if (sqlite3_step(upd.get()) != SQLITE_DONE) {
            outResult.reason = sqlite3_errmsg(db_);
            return ActionError::InternalError;
        }
        outResult.ok = false;
        outResult.reason = "no yield ready yet";
        return ActionError::Ok;
    }

    const uint64_t elapsedSec = (nowEpochSec > lastYieldEpoch) ? (nowEpochSec - lastYieldEpoch) : 0;
    const build::OutpostYieldSnapshot snap = build::computeOutpostYield(caps, double(elapsedSec));
    if (snap.credits <= 0 && snap.materials < 0.01) {
        outResult.ok = false;
        outResult.reason = "no yield ready yet";
        return ActionError::Ok;
    }

    {
        Stmt upd;
        if (!upd.prepare(db_, "UPDATE parcels SET last_yield_epoch=? WHERE id=?;", sqlErr)) {
            outResult.reason = sqlErr;
            return ActionError::InternalError;
        }
        sqlite3_bind_int64(upd.get(), 1, toSigned64(nowEpochSec));
        sqlite3_bind_int64(upd.get(), 2, toSigned64(parcelId));
        if (sqlite3_step(upd.get()) != SQLITE_DONE) {
            outResult.reason = sqlite3_errmsg(db_);
            return ActionError::InternalError;
        }
    }

    outResult.ok = true;
    outResult.creditsAwarded = snap.credits;
    outResult.materialsAwarded = snap.materials;
    outResult.reason.clear();
    return ActionError::Ok;
}

ActionError WorldStore::placeStructure(const PlanetKey& planet, uint64_t requesterId, const StructureRecord& req,
                                       StructureRecord& outRecord, std::string& outMsg) {
    if (!db_) {
        outMsg = "database unavailable";
        return ActionError::InternalError;
    }
    if (req.prefabId >= kPrefabCount || req.material >= kBuiltMaterialCount || !std::isfinite(req.x) || !std::isfinite(req.y) ||
        !std::isfinite(req.z) || !std::isfinite(req.yaw) || !std::isfinite(req.scale) || req.scale < 0.25f || req.scale > 4.0f) {
        outMsg = "invalid structure parameters";
        return ActionError::InvalidArgument;
    }

    std::string sqlErr;
    uint64_t parcelOwner = 0;
    float radiusM = 0.0f;
    uint32_t flags = 0;
    uint8_t accessPolicy = uint8_t(ParcelAccessPolicy::Visitors);
    {
        Stmt p;
        if (!p.prepare(db_,
                       "SELECT owner_id, radius_m, flags, access_policy, "
                       "galaxy_x, galaxy_y, galaxy_z, cell_level, cell_x, cell_y, cell_z, star_idx, planet_idx "
                       "FROM parcels WHERE id=?;",
                       sqlErr)) {
            outMsg = sqlErr;
            return ActionError::InternalError;
        }
        sqlite3_bind_int64(p.get(), 1, toSigned64(req.parcelId));
        const int rc = sqlite3_step(p.get());
        if (rc == SQLITE_DONE) {
            outMsg = "parcel not found";
            return ActionError::NotFound;
        }
        if (rc != SQLITE_ROW) {
            outMsg = sqlite3_errmsg(db_);
            return ActionError::InternalError;
        }
        const PlanetKey foundPlanet = colPlanet(p.get(), 4);
        if (foundPlanet != planet) {
            outMsg = "parcel belongs to another planet";
            return ActionError::NotFound;
        }
        parcelOwner = toUnsigned64(sqlite3_column_int64(p.get(), 0));
        radiusM = float(sqlite3_column_double(p.get(), 1));
        flags = uint32_t(sqlite3_column_int64(p.get(), 2));
        const int rawPolicy = sqlite3_column_int(p.get(), 3);
        accessPolicy = (rawPolicy >= 0 && isValidParcelAccessPolicy(uint8_t(rawPolicy)))
                           ? uint8_t(rawPolicy)
                           : uint8_t(ParcelAccessPolicy::Visitors);
    }

    const bool openBuild = (flags & kParcelCommunityBuild) != 0 ||
                           accessPolicy == uint8_t(ParcelAccessPolicy::OpenBuild);
    const bool squadBuild = accessPolicy == uint8_t(ParcelAccessPolicy::Squad) &&
                            areSameSquad(parcelOwner, requesterId);
    if (parcelOwner != requesterId && !openBuild && !squadBuild) {
        outMsg = "parcel owned by another player";
        return ActionError::PermissionDenied;
    }

    if (std::hypot(double(req.x), double(req.z)) > double(radiusM) || req.y < -16.0f || req.y > 512.0f) {
        outMsg = "structure outside parcel bounds";
        return ActionError::OutOfBounds;
    }

    int count = 0;
    {
        Stmt c;
        if (!c.prepare(db_, "SELECT COUNT(*) FROM structures WHERE parcel_id=?;", sqlErr)) {
            outMsg = sqlErr;
            return ActionError::InternalError;
        }
        sqlite3_bind_int64(c.get(), 1, toSigned64(req.parcelId));
        if (sqlite3_step(c.get()) == SQLITE_ROW) count = sqlite3_column_int(c.get(), 0);
    }
    if (count >= kMaxStructuresPerParcel) {
        outMsg = "parcel structure quota exceeded";
        return ActionError::QuotaExceeded;
    }

    {
        Stmt ins;
        if (!ins.prepare(db_,
                         "INSERT INTO structures (parcel_id, prefab_id, x, y, z, yaw, scale, material, color_rgba, owner_id) "
                         "VALUES (?,?,?,?,?,?,?,?,?,?);",
                         sqlErr)) {
            outMsg = sqlErr;
            return ActionError::InternalError;
        }
        sqlite3_bind_int64(ins.get(), 1, toSigned64(req.parcelId));
        sqlite3_bind_int(ins.get(), 2, req.prefabId);
        sqlite3_bind_double(ins.get(), 3, double(req.x));
        sqlite3_bind_double(ins.get(), 4, double(req.y));
        sqlite3_bind_double(ins.get(), 5, double(req.z));
        sqlite3_bind_double(ins.get(), 6, double(req.yaw));
        sqlite3_bind_double(ins.get(), 7, double(req.scale));
        sqlite3_bind_int(ins.get(), 8, req.material);
        sqlite3_bind_int64(ins.get(), 9, int64_t(req.colorRgba));
        sqlite3_bind_int64(ins.get(), 10, toSigned64(requesterId));
        if (sqlite3_step(ins.get()) != SQLITE_DONE) {
            outMsg = sqlite3_errmsg(db_);
            return ActionError::InternalError;
        }
    }

    outRecord = req;
    outRecord.id = uint64_t(sqlite3_last_insert_rowid(db_));
    outRecord.ownerId = requesterId;
    outMsg = "structure placed";
    return ActionError::Ok;
}

ActionError WorldStore::removeStructure(const PlanetKey& planet, uint64_t requesterId, StructureId structureId,
                                        ParcelId& outParcelId, std::string& outMsg, uint16_t* outPrefabId) {
    if (!db_) {
        outMsg = "database unavailable";
        return ActionError::InternalError;
    }

    std::string sqlErr;
    uint64_t structOwner = 0;
    uint64_t parcelOwner = 0;
    uint16_t prefabId = 0;
    uint8_t accessPolicy = uint8_t(ParcelAccessPolicy::Visitors);
    {
        Stmt q;
        if (!q.prepare(db_,
                       "SELECT s.parcel_id, s.owner_id, s.prefab_id, p.owner_id, p.access_policy, "
                       "p.galaxy_x, p.galaxy_y, p.galaxy_z, p.cell_level, p.cell_x, p.cell_y, p.cell_z, p.star_idx, p.planet_idx "
                       "FROM structures s JOIN parcels p ON s.parcel_id = p.id WHERE s.id=?;",
                       sqlErr)) {
            outMsg = sqlErr;
            return ActionError::InternalError;
        }
        sqlite3_bind_int64(q.get(), 1, toSigned64(structureId));
        const int rc = sqlite3_step(q.get());
        if (rc == SQLITE_DONE) {
            outMsg = "structure not found";
            return ActionError::NotFound;
        }
        if (rc != SQLITE_ROW) {
            outMsg = sqlite3_errmsg(db_);
            return ActionError::InternalError;
        }
        const PlanetKey foundPlanet = colPlanet(q.get(), 5);
        if (foundPlanet != planet) {
            outMsg = "structure belongs to another planet";
            return ActionError::NotFound;
        }
        outParcelId = toUnsigned64(sqlite3_column_int64(q.get(), 0));
        structOwner = toUnsigned64(sqlite3_column_int64(q.get(), 1));
        const int rawPrefab = sqlite3_column_int(q.get(), 2);
        prefabId = rawPrefab >= 0 ? uint16_t(rawPrefab) : 0;
        parcelOwner = toUnsigned64(sqlite3_column_int64(q.get(), 3));
        const int rawPolicy = sqlite3_column_int(q.get(), 4);
        accessPolicy = (rawPolicy >= 0 && isValidParcelAccessPolicy(uint8_t(rawPolicy)))
                           ? uint8_t(rawPolicy)
                           : uint8_t(ParcelAccessPolicy::Visitors);
    }

    const bool squadBuild = accessPolicy == uint8_t(ParcelAccessPolicy::Squad) &&
                            areSameSquad(parcelOwner, requesterId);
    if (requesterId != structOwner && requesterId != parcelOwner &&
        accessPolicy != uint8_t(ParcelAccessPolicy::OpenBuild) && !squadBuild) {
        outMsg = "permission denied";
        return ActionError::PermissionDenied;
    }

    Stmt del;
    if (!del.prepare(db_, "DELETE FROM structures WHERE id=?;", sqlErr)) {
        outMsg = sqlErr;
        return ActionError::InternalError;
    }
    sqlite3_bind_int64(del.get(), 1, toSigned64(structureId));
    if (sqlite3_step(del.get()) != SQLITE_DONE) {
        outMsg = sqlite3_errmsg(db_);
        return ActionError::InternalError;
    }

    if (outPrefabId) *outPrefabId = prefabId;
    outMsg = "structure removed";
    return ActionError::Ok;
}

ActionError WorldStore::publishScan(const PlanetKey& planet, const PlanetKey& hub, const std::string& discovererName, BeaconRecord& outRecord,
                                    std::string& outMsg) {
    if (!db_ || !universe_) {
        outMsg = "database unavailable";
        return ActionError::InternalError;
    }
    // The world, and the signature it gives.
    Signature sig;
    bool found = false;
    StarSystem sys;
    if (systemOf(planet, sys)) {
        const Planet& p = sys.planets[size_t(planet.planet)];
        found = planetSignature(p, planet, classifyPlanet(p, planet == hub), sig);
    }
    if (!found) {
        outMsg = "no signature there";
        return ActionError::NotFound;
    }
    std::string code;
    if (!encodePlanetCode(planet, GalaxyCell{0, 0, 0}, code)) {
        outMsg = "no code for that world";
        return ActionError::InvalidArgument;
    }
    std::string sqlErr;
    Stmt b;
    if (!b.prepare(db_,
                   "INSERT OR IGNORE INTO beacons "
                   "(code, galaxy_x, galaxy_y, galaxy_z, cell_level, cell_x, cell_y, cell_z, star_idx, planet_idx, "
                   "title, owner_name, visits) VALUES (?,?,?,?,?,?,?,?,?,?,?,?,0);",
                   sqlErr)) {
        outMsg = sqlErr;
        return ActionError::InternalError;
    }
    const std::string title = (std::string(signatureKindName(sig.kind)) + ", " + sig.place).substr(0, kMaxTitleLen);
    bindText(b.get(), 1, "S-" + code);
    bindPlanet(b.get(), 2, planet);
    bindText(b.get(), 11, title);
    bindText(b.get(), 12, discovererName.substr(0, kMaxPlayerNameLen));
    if (sqlite3_step(b.get()) != SQLITE_DONE) {
        outMsg = sqlite3_errmsg(db_);
        return ActionError::InternalError;
    }
    if (sqlite3_changes(db_) == 0) {
        outMsg = "already in the directory";
        return ActionError::AlreadyExists;
    }
    outRecord = BeaconRecord{};
    outRecord.code = "S-" + code;
    outRecord.planet = planet;
    outRecord.title = title;
    outRecord.ownerName = discovererName.substr(0, kMaxPlayerNameLen);
    outMsg = "Discovery published to the directory: " + title;
    return ActionError::Ok;
}

std::vector<BeaconRecord> WorldStore::listBeacons(uint32_t maxEntries) {
    std::vector<BeaconRecord> out;
    if (!db_ || maxEntries == 0) return out;
    std::string sqlErr;
    Stmt q;
    if (!q.prepare(db_,
                   "SELECT code, galaxy_x, galaxy_y, galaxy_z, cell_level, cell_x, cell_y, cell_z, star_idx, planet_idx, "
                   "title, owner_name, visits, custom_name, discoverer_name FROM beacons LEFT JOIN discoveries "
                   "USING (galaxy_x, galaxy_y, galaxy_z, cell_level, cell_x, cell_y, cell_z, star_idx, planet_idx) "
                   "ORDER BY visits DESC, code ASC LIMIT ?;",
                   sqlErr)) {
        return out;
    }
    sqlite3_bind_int(q.get(), 1, int(std::min<uint32_t>(maxEntries, 512)));
    while (sqlite3_step(q.get()) == SQLITE_ROW) {
        BeaconRecord b;
        b.code = colText(q.get(), 0);
        b.planet = colPlanet(q.get(), 1);
        b.title = colText(q.get(), 10);
        b.ownerName = colText(q.get(), 11);
        b.visits = uint32_t(sqlite3_column_int64(q.get(), 12));
        b.worldName = colText(q.get(), 13);
        b.discoveredBy = colText(q.get(), 14);
        // A world without a name yet: whoever published its scan found it.
        if (b.discoveredBy.empty() && b.code.rfind("S-", 0) == 0) b.discoveredBy = b.ownerName;
        out.push_back(std::move(b));
    }
    return out;
}

void WorldStore::incrementBeaconVisit(const PlanetKey& planet) {
    if (!db_) return;
    std::string sqlErr;
    Stmt u;
    if (!u.prepare(db_,
                   "UPDATE beacons SET visits = visits + 1 "
                   "WHERE galaxy_x=? AND galaxy_y=? AND galaxy_z=? AND cell_level=? "
                   "AND cell_x=? AND cell_y=? AND cell_z=? AND star_idx=? AND planet_idx=?;",
                   sqlErr)) {
        return;
    }
    bindPlanet(u.get(), 1, planet);
    sqlite3_step(u.get());
}

// ---- What travellers have changed --------------------------------------------------------------

bool WorldStore::loadLedger(std::string& error) {
    Stmt g;
    if (!g.prepare(db_,
                   "SELECT galaxy_x, galaxy_y, galaxy_z, cell_level, cell_x, cell_y, cell_z, star_idx, planet_idx, "
                   "cores, lit_by, lit_at FROM gates;",
                   error)) {
        return false;
    }
    int rc = SQLITE_OK;
    while ((rc = sqlite3_step(g.get())) == SQLITE_ROW)
        ledger_.put(GateRecord{colPlanet(g.get(), 0), sqlite3_column_int(g.get(), 9), colText(g.get(), 10),
                               toUnsigned64(sqlite3_column_int64(g.get(), 11))});
    if (rc != SQLITE_DONE) {
        error = sqlite3_errmsg(db_);
        return false;
    }
    Stmt t;
    if (!t.prepare(db_,
                   "SELECT galaxy_x, galaxy_y, galaxy_z, cell_level, cell_x, cell_y, cell_z, star_idx, planet_idx, "
                   "resource_id, taken_at FROM taken;",
                   error)) {
        return false;
    }
    while ((rc = sqlite3_step(t.get())) == SQLITE_ROW)
        ledger_.put(TakenRecord{colPlanet(t.get(), 0), uint32_t(sqlite3_column_int64(t.get(), 9)),
                                toUnsigned64(sqlite3_column_int64(t.get(), 10))});
    if (rc != SQLITE_DONE) {
        error = sqlite3_errmsg(db_);
        return false;
    }
    return true;
}

ActionError WorldStore::installCore(const PlanetKey& gate, const std::string& who, uint64_t now, GateRecord& outRecord, std::string& outMsg) {
    if (!db_) {
        outMsg = "database unavailable";
        return ActionError::InternalError;
    }
    if (!resolvePlanet(gate).hasGate) {
        outMsg = "no gate on that world";
        return ActionError::NotFound;
    }
    const GateRecord* known = ledger_.record(gate);
    const GateRecord before = known ? *known : GateRecord{gate, 0, {}, 0};
    if (ledger_.install(gate, who.substr(0, kMaxPlayerNameLen), now) == InstallResult::AlreadyLit) {
        outMsg = "this gate is lit already";
        return ActionError::AlreadyExists;
    }
    const GateRecord after = *ledger_.record(gate);
    Stmt ins;
    bool kept = ins.prepare(db_,
                            "INSERT OR REPLACE INTO gates "
                            "(galaxy_x, galaxy_y, galaxy_z, cell_level, cell_x, cell_y, cell_z, star_idx, planet_idx, "
                            "cores, lit_by, lit_at) VALUES (?,?,?,?,?,?,?,?,?,?,?,?);",
                            outMsg);
    if (kept) {
        bindPlanet(ins.get(), 1, gate);
        sqlite3_bind_int(ins.get(), 10, after.cores);
        bindText(ins.get(), 11, after.litBy);
        sqlite3_bind_int64(ins.get(), 12, toSigned64(after.litAt));
        kept = sqlite3_step(ins.get()) == SQLITE_DONE;
        if (!kept) outMsg = sqlite3_errmsg(db_);
    }
    if (!kept) {
        ledger_.put(before);     // what is not on disk did not happen
        return ActionError::InternalError;
    }
    outRecord = after;
    outMsg = after.lit() ? "The gate is lit"
                         : "Core installed, " + std::to_string(after.cores) + " of " + std::to_string(play::kCoresPerGate);
    return ActionError::Ok;
}

bool WorldStore::resourceExists(const PlanetKey& planet, uint32_t resource) {
    const PlanetKey key{planet.galaxy, planet.star, -1};
    auto it = resourceCache_.find(key);
    if (it == resourceCache_.end()) {
        StarSystem sys;
        if (!systemOf(planet, sys)) return false;
        bool lit = false;
        for (const Planet& p : sys.planets)
            if (p.gate) lit = gateLitAtStart(seed_, {planet.galaxy, planet.star, p.index}, hub_);
        std::vector<std::pair<int, uint32_t>> ids;
        for (const ResourceNode& n : systemResources(sys, planet.galaxy, hub_, lit)) ids.emplace_back(n.planet, n.id);
        if (resourceCache_.size() >= 1024) resourceCache_.clear();
        it = resourceCache_.emplace(key, std::move(ids)).first;
    }
    return std::find(it->second.begin(), it->second.end(), std::pair<int, uint32_t>(planet.planet, resource)) != it->second.end();
}

ActionError WorldStore::takeResource(const PlanetKey& planet, uint32_t resource, const std::string& who, uint64_t now, TakenRecord& outRecord,
                                     std::string& outMsg) {
    if (!db_) {
        outMsg = "database unavailable";
        return ActionError::InternalError;
    }
    if (!resourceExists(planet, resource)) {
        outMsg = "nothing of the kind lies there";
        return ActionError::NotFound;
    }
    if (!ledger_.take(planet, resource, now)) {
        outMsg = "someone has taken it already";
        return ActionError::AlreadyExists;
    }
    Stmt ins;
    bool kept = ins.prepare(db_,
                            "INSERT OR REPLACE INTO taken "
                            "(galaxy_x, galaxy_y, galaxy_z, cell_level, cell_x, cell_y, cell_z, star_idx, planet_idx, "
                            "resource_id, taken_by, taken_at) VALUES (?,?,?,?,?,?,?,?,?,?,?,?);",
                            outMsg);
    if (kept) {
        bindPlanet(ins.get(), 1, planet);
        sqlite3_bind_int64(ins.get(), 10, int64_t(resource));
        bindText(ins.get(), 11, who.substr(0, kMaxPlayerNameLen));
        sqlite3_bind_int64(ins.get(), 12, toSigned64(now));
        kept = sqlite3_step(ins.get()) == SQLITE_DONE;
        if (!kept) outMsg = sqlite3_errmsg(db_);
    }
    if (!kept) {
        ledger_.put(TakenRecord{planet, resource, 0});     // long ago: it lies there again
        return ActionError::InternalError;
    }
    outRecord = {planet, resource, now};
    outMsg.clear();
    return ActionError::Ok;
}

void WorldStore::purgeTaken(uint64_t now) {
    if (!db_ || now < play::kReturnSeconds) return;
    std::string sqlErr;
    Stmt del;
    if (!del.prepare(db_, "DELETE FROM taken WHERE taken_at <= ?;", sqlErr)) return;
    sqlite3_bind_int64(del.get(), 1, toSigned64(now - play::kReturnSeconds));
    if (sqlite3_step(del.get()) != SQLITE_DONE) return;
    const std::vector<GateRecord> gates = ledger_.gates();
    const std::vector<TakenRecord> taken = ledger_.takenNow(now);
    ledger_.begin(seed_, hub_);
    for (const GateRecord& g : gates) ledger_.put(g);
    for (const TakenRecord& t : taken) ledger_.put(t);
}

std::vector<DiscovererRecord> WorldStore::leaderboard(uint32_t maxEntries) {
    std::vector<DiscovererRecord> out;
    if (!db_ || maxEntries == 0) return out;
    std::string sqlErr;
    Stmt q;
    if (!q.prepare(db_,
                   "SELECT who, SUM(world), SUM(gate) FROM ("
                   "SELECT discoverer_name AS who, 1 AS world, 0 AS gate FROM discoveries "
                   "UNION ALL SELECT lit_by, 0, 1 FROM gates WHERE lit_by <> '') "
                   "GROUP BY who ORDER BY SUM(world) + SUM(gate) DESC, SUM(gate) DESC, who ASC LIMIT ?;",
                   sqlErr)) {
        return out;
    }
    sqlite3_bind_int(q.get(), 1, int(std::min<uint32_t>(maxEntries, 512)));
    while (sqlite3_step(q.get()) == SQLITE_ROW)
        out.push_back({colText(q.get(), 0), uint32_t(sqlite3_column_int64(q.get(), 1)), uint32_t(sqlite3_column_int64(q.get(), 2))});
    return out;
}

bool WorldStore::resolvePlanetMarket(const PlanetKey& planet, MarketProfile& outProfile, int& outModules,
                                     std::string& outName, std::string& error) {
    if (!db_ || !universe_) {
        error = "database unavailable";
        return false;
    }
    StarSystem sys;
    if (!systemOf(planet, sys)) {
        error = "Planet not found";
        return false;
    }
    const Planet& p = sys.planets[size_t(planet.planet)];
    const CivilizationProfile civ = classifyPlanet(p, planet == hub_);
    const bool hasLiving = civ.state == SettlementState::Outpost || civ.state == SettlementState::Metropolis;

    std::optional<DiscoveryRecord> disc;
    std::string discErr;
    const bool gotDisc = findDiscovery(planet, disc, discErr);
    const std::string planetName = (gotDisc && disc && !disc->customName.empty()) ? disc->customName : p.name;

    if (hasLiving) {
        outProfile = marketProfileFor(civ.era, civ.state, false);
        outModules = 0;
        outName = planetName.substr(0, kMaxTitleLen);
        return true;
    }

    int parcelCount = 0;
    std::string firstParcelTitle;
    {
        Stmt st;
        if (!st.prepare(db_,
                        "SELECT title FROM parcels "
                        "WHERE galaxy_x=? AND galaxy_y=? AND galaxy_z=? AND cell_level=? "
                        "AND cell_x=? AND cell_y=? AND cell_z=? AND star_idx=? AND planet_idx=? "
                        "ORDER BY id ASC;",
                        error)) {
            return false;
        }
        bindPlanet(st.get(), 1, planet);
        int rc = SQLITE_OK;
        while ((rc = sqlite3_step(st.get())) == SQLITE_ROW) {
            ++parcelCount;
            if (firstParcelTitle.empty()) firstParcelTitle = colText(st.get(), 0);
        }
        if (rc != SQLITE_DONE) {
            error = sqlite3_errmsg(db_);
            return false;
        }
    }

    if (parcelCount <= 0) {
        error = "No trade market on this planet";
        return false;
    }

    int structureCount = 0;
    {
        Stmt st;
        if (!st.prepare(db_,
                        "SELECT COUNT(*) FROM structures s JOIN parcels p ON s.parcel_id = p.id "
                        "WHERE p.galaxy_x=? AND p.galaxy_y=? AND p.galaxy_z=? AND p.cell_level=? "
                        "AND p.cell_x=? AND p.cell_y=? AND p.cell_z=? AND p.star_idx=? AND p.planet_idx=?;",
                        error)) {
            return false;
        }
        bindPlanet(st.get(), 1, planet);
        if (sqlite3_step(st.get()) == SQLITE_ROW) {
            structureCount = std::max(0, sqlite3_column_int(st.get(), 0));
        }
    }

    outProfile = MarketProfile::PlayerOutpost;
    outModules = structureCount;
    outName = (!firstParcelTitle.empty() ? firstParcelTitle : (planetName + " Outpost")).substr(0, kMaxTitleLen);
    return true;
}

ActionError WorldStore::loadMarketState(const PlanetKey& planet, uint64_t nowSec, MarketState& out,
                                        std::string& outMsg) {
    if (!db_) {
        outMsg = "database unavailable";
        return ActionError::InternalError;
    }
    MarketProfile profile = MarketProfile::PlayerOutpost;
    int modules = 0;
    std::string name;
    if (!resolvePlanetMarket(planet, profile, modules, name, outMsg)) {
        return ActionError::NotFound;
    }

    out = generateMarket(seed_, planet, name, profile, modules, nowSec);

    Stmt st;
    if (!st.prepare(db_,
                    "SELECT commodity_id, stock, price_mult, updated_at FROM market_states "
                    "WHERE galaxy_x=? AND galaxy_y=? AND galaxy_z=? AND cell_level=? "
                    "AND cell_x=? AND cell_y=? AND cell_z=? AND star_idx=? AND planet_idx=?;",
                    outMsg)) {
        return ActionError::InternalError;
    }
    bindPlanet(st.get(), 1, planet);
    int rc = SQLITE_OK;
    while ((rc = sqlite3_step(st.get())) == SQLITE_ROW) {
        const int cid = sqlite3_column_int(st.get(), 0);
        if (cid < 0 || cid >= kCommodityCount) continue;
        MarketCommodityState& item = out.items[size_t(cid)];
        const int maxStock = std::max(item.targetStock * 3, 10);
        const int savedStock = sqlite3_column_int(st.get(), 1);
        const double savedMult = sqlite3_column_double(st.get(), 2);
        const uint64_t updatedAt = toUnsigned64(sqlite3_column_int64(st.get(), 3));

        item.stock = std::clamp(savedStock, 0, maxStock);
        item.priceFactor = std::isfinite(savedMult) ? std::clamp(savedMult, kMinPriceFactor, kMaxPriceFactor) : 1.0;
        recoverCommodity(item, updatedAt, nowSec);
    }
    if (rc != SQLITE_DONE) {
        outMsg = sqlite3_errmsg(db_);
        return ActionError::InternalError;
    }
    out.lastUpdateSec = nowSec;
    outMsg.clear();
    return ActionError::Ok;
}

ActionError WorldStore::loadMarketSnapshot(const PlanetKey& planet, uint64_t nowSec, net::MarketSnapshotMsg& out,
                                           std::string& outMsg) {
    out = net::MarketSnapshotMsg{};
    MarketState market;
    const ActionError err = loadMarketState(planet, nowSec, market, outMsg);
    if (err != ActionError::Ok) return err;

    out.planet = planet;
    out.profile = uint8_t(market.profile);
    out.outpostModules = market.outpostModules;
    out.marketName = market.name;
    out.updatedAt = nowSec;
    out.items.reserve(size_t(kCommodityCount));
    for (int i = 0; i < kCommodityCount; ++i) {
        const MarketCommodityState& item = market.items[size_t(i)];
        out.items.push_back({uint8_t(i), item.stock, item.targetStock, item.priceFactor});
    }
    return ActionError::Ok;
}

ActionError WorldStore::previewMarketTrade(const PlanetKey& planet, uint8_t commodityId, int32_t quantity, bool isBuy,
                                           uint64_t nowSec, int64_t& outTotal, std::string& outMsg, double marginBonus) {
    outTotal = 0;
    if (!db_) {
        outMsg = "database unavailable";
        return ActionError::InternalError;
    }
    if (!isValidCommodityId(commodityId)) {
        outMsg = "Invalid commodity";
        return ActionError::InvalidArgument;
    }
    if (quantity <= 0 || quantity > kMaxTradeQuantityPerTx) {
        outMsg = "Invalid trade quantity";
        return ActionError::InvalidArgument;
    }

    MarketState market;
    const ActionError loadErr = loadMarketState(planet, nowSec, market, outMsg);
    if (loadErr != ActionError::Ok) return loadErr;

    const Commodity com = Commodity(commodityId);
    const MarketCommodityState& item = market.items[size_t(commodityId)];
    if (isBuy) {
        if (quantity > item.stock) {
            outMsg = "Insufficient market stock";
            return ActionError::OutOfBounds;
        }
    }
    outTotal = marketOrderTotal(market, seed_, com, quantity, isBuy, marginBonus);
    outMsg.clear();
    return ActionError::Ok;
}

ActionError WorldStore::executeMarketTrade(const PlanetKey& planet, uint8_t commodityId, int32_t quantity, bool isBuy,
                                           const std::string& traderName, uint64_t nowSec,
                                           net::MarketUpdateMsg& outUpdate, int64_t& outTotal,
                                           std::string& outMsg, double marginBonus) {
    outUpdate = net::MarketUpdateMsg{};
    outTotal = 0;
    if (!db_) {
        outMsg = "database unavailable";
        return ActionError::InternalError;
    }
    if (!isValidCommodityId(commodityId)) {
        outMsg = "Invalid commodity";
        return ActionError::InvalidArgument;
    }
    if (quantity <= 0 || quantity > kMaxTradeQuantityPerTx) {
        outMsg = "Invalid trade quantity";
        return ActionError::InvalidArgument;
    }

    MarketState market;
    const ActionError loadErr = loadMarketState(planet, nowSec, market, outMsg);
    if (loadErr != ActionError::Ok) return loadErr;

    const Commodity com = Commodity(commodityId);
    MarketCommodityState& item = market.items[size_t(commodityId)];
    outTotal = marketOrderTotal(market, seed_, com, quantity, isBuy, marginBonus);
    if (isBuy) {
        if (quantity > item.stock) {
            outMsg = "Insufficient market stock";
            return ActionError::OutOfBounds;
        }
        item.stock -= quantity;
        item.priceFactor = std::clamp(item.priceFactor + marketPriceShiftStep(marketDepth(market, seed_, com), quantity),
                                      kMinPriceFactor, kMaxPriceFactor);
    } else {
        const int maxStock = std::max(item.targetStock * 3, 10);
        item.stock = std::min(maxStock, item.stock + quantity);
        item.priceFactor = std::clamp(item.priceFactor - marketPriceShiftStep(marketDepth(market, seed_, com), quantity),
                                      kMinPriceFactor, kMaxPriceFactor);
    }

    Stmt ins;
    if (!ins.prepare(db_,
                     "INSERT OR REPLACE INTO market_states "
                     "(galaxy_x, galaxy_y, galaxy_z, cell_level, cell_x, cell_y, cell_z, star_idx, planet_idx, "
                     "commodity_id, stock, price_mult, updated_at) VALUES (?,?,?,?,?,?,?,?,?,?,?,?,?);",
                     outMsg)) {
        return ActionError::InternalError;
    }
    bindPlanet(ins.get(), 1, planet);
    sqlite3_bind_int(ins.get(), 10, int(commodityId));
    sqlite3_bind_int(ins.get(), 11, item.stock);
    sqlite3_bind_double(ins.get(), 12, item.priceFactor);
    sqlite3_bind_int64(ins.get(), 13, toSigned64(nowSec));
    if (sqlite3_step(ins.get()) != SQLITE_DONE) {
        outMsg = sqlite3_errmsg(db_);
        return ActionError::InternalError;
    }

    outUpdate.planet = planet;
    outUpdate.commodityId = commodityId;
    outUpdate.stock = item.stock;
    outUpdate.targetStock = item.targetStock;
    outUpdate.priceFactor = item.priceFactor;
    outUpdate.updatedAt = nowSec;
    outUpdate.traderName = traderName.substr(0, kMaxPlayerNameLen);
    outMsg = isBuy ? "Purchase completed" : "Sale completed";
    return ActionError::Ok;
}

std::string WorldStore::systemNameOf(const PlanetKey& planet) {
    StarSystem sys;
    if (systemOf(planet, sys) && !sys.name.empty()) return sys.name;
    return "Unknown System";
}

ActionError WorldStore::validateVisitorRefuel(const PlanetKey& planet, ParcelId parcelId, PlayerId expectedOwnerId,
                                              std::string& outMsg) {
    if (!db_) {
        outMsg = "database unavailable";
        return ActionError::InternalError;
    }
    if (parcelId == 0 || expectedOwnerId == 0) {
        outMsg = "invalid parcel or owner";
        return ActionError::InvalidArgument;
    }

    std::string sqlErr;
    {
        Stmt q;
        if (!q.prepare(db_,
                       "SELECT owner_id, access_policy, galaxy_x, galaxy_y, galaxy_z, cell_level, cell_x, cell_y, cell_z, star_idx, planet_idx "
                       "FROM parcels WHERE id=?;",
                       sqlErr)) {
            outMsg = sqlErr;
            return ActionError::InternalError;
        }
        sqlite3_bind_int64(q.get(), 1, toSigned64(parcelId));
        const int rc = sqlite3_step(q.get());
        if (rc == SQLITE_DONE) {
            outMsg = "parcel not found";
            return ActionError::NotFound;
        }
        if (rc != SQLITE_ROW) {
            outMsg = sqlite3_errmsg(db_);
            return ActionError::InternalError;
        }
        const PlayerId actualOwner = toUnsigned64(sqlite3_column_int64(q.get(), 0));
        const int rawPolicy = sqlite3_column_int(q.get(), 1);
        const uint8_t accessPolicy = (rawPolicy >= 0 && isValidParcelAccessPolicy(uint8_t(rawPolicy)))
                                         ? uint8_t(rawPolicy)
                                         : uint8_t(ParcelAccessPolicy::Visitors);
        const PlanetKey actualPlanet = colPlanet(q.get(), 2);
        if (actualPlanet != planet) {
            outMsg = "parcel belongs to another planet";
            return ActionError::NotFound;
        }
        if (actualOwner != expectedOwnerId) {
            outMsg = "parcel owner mismatch";
            return ActionError::InvalidArgument;
        }
        if (accessPolicy == uint8_t(ParcelAccessPolicy::Private)) {
            outMsg = "parcel is private";
            return ActionError::PermissionDenied;
        }
    }

    {
        Stmt q;
        if (!q.prepare(db_, "SELECT COUNT(*) FROM structures WHERE parcel_id=? AND prefab_id=?;", sqlErr)) {
            outMsg = sqlErr;
            return ActionError::InternalError;
        }
        sqlite3_bind_int64(q.get(), 1, toSigned64(parcelId));
        sqlite3_bind_int(q.get(), 2, int(build::kPrefabLandingPad));
        const int rc = sqlite3_step(q.get());
        if (rc != SQLITE_ROW) {
            outMsg = sqlite3_errmsg(db_);
            return ActionError::InternalError;
        }
        if (sqlite3_column_int(q.get(), 0) <= 0) {
            outMsg = "outpost has no landing pad";
            return ActionError::InvalidArgument;
        }
    }

    outMsg = "ok";
    return ActionError::Ok;
}

ActionError WorldStore::createSquad(PlayerId leaderId, const std::string& leaderName, const std::string& rawTag,
                                    const std::string& name, uint64_t nowMs, SquadInfo& outSquad, std::string& outMsg) {
    outSquad = SquadInfo{};
    if (!db_) {
        outMsg = "database unavailable";
        return ActionError::InternalError;
    }
    if (leaderId == 0) {
        outMsg = "invalid player";
        return ActionError::InvalidArgument;
    }
    const std::string tag = normalizeSquadTag(rawTag);
    if (tag.empty()) {
        outMsg = "squad tag must be 1-5 uppercase letters/digits";
        return ActionError::InvalidArgument;
    }
    size_t ns = 0;
    while (ns < name.size() && (name[ns] == ' ' || name[ns] == '\t')) ++ns;
    size_t ne = name.size();
    while (ne > ns && (name[ne - 1] == ' ' || name[ne - 1] == '\t')) --ne;
    const std::string cleanName = (ne > ns) ? name.substr(ns, std::min(ne - ns, kMaxTitleLen)) : std::string();
    if (cleanName.empty()) {
        outMsg = "squad name cannot be empty";
        return ActionError::InvalidArgument;
    }

    SquadInfo existing;
    if (getPlayerSquad(leaderId, existing)) {
        outMsg = "already in squad [" + existing.tag + "]; leave it first";
        return ActionError::AlreadyExists;
    }

    std::string sqlErr;
    {
        Stmt checkTag;
        if (!checkTag.prepare(db_, "SELECT id FROM squads WHERE tag=?;", sqlErr)) {
            outMsg = sqlErr;
            return ActionError::InternalError;
        }
        bindText(checkTag.get(), 1, tag);
        const int rc = sqlite3_step(checkTag.get());
        if (rc == SQLITE_ROW) {
            outMsg = "squad tag [" + tag + "] is already taken";
            return ActionError::AlreadyExists;
        }
        if (rc != SQLITE_DONE) {
            outMsg = sqlite3_errmsg(db_);
            return ActionError::InternalError;
        }
    }

    uint64_t squadId = 0;
    {
        Stmt ins;
        if (!ins.prepare(db_, "INSERT INTO squads (tag, name, leader_id, created_at) VALUES (?,?,?,?);", sqlErr)) {
            outMsg = sqlErr;
            return ActionError::InternalError;
        }
        bindText(ins.get(), 1, tag);
        bindText(ins.get(), 2, cleanName);
        sqlite3_bind_int64(ins.get(), 3, toSigned64(leaderId));
        sqlite3_bind_int64(ins.get(), 4, toSigned64(nowMs));
        if (sqlite3_step(ins.get()) != SQLITE_DONE) {
            outMsg = sqlite3_errmsg(db_);
            return ActionError::AlreadyExists;
        }
        squadId = uint64_t(sqlite3_last_insert_rowid(db_));
    }

    const std::string cleanPlayer = leaderName.empty() ? ("Pilot-" + std::to_string(leaderId))
                                                       : leaderName.substr(0, kMaxPlayerNameLen);
    {
        Stmt insMem;
        if (!insMem.prepare(db_, "INSERT INTO squad_members (player_id, squad_id, player_name) VALUES (?,?,?);", sqlErr)) {
            outMsg = sqlErr;
            return ActionError::InternalError;
        }
        sqlite3_bind_int64(insMem.get(), 1, toSigned64(leaderId));
        sqlite3_bind_int64(insMem.get(), 2, toSigned64(squadId));
        bindText(insMem.get(), 3, cleanPlayer);
        if (sqlite3_step(insMem.get()) != SQLITE_DONE) {
            outMsg = sqlite3_errmsg(db_);
            return ActionError::InternalError;
        }
    }

    outSquad.id = squadId;
    outSquad.tag = tag;
    outSquad.name = cleanName;
    outSquad.leaderId = leaderId;
    outSquad.createdAt = nowMs;
    outSquad.members = {cleanPlayer};
    outMsg = "Created squad [" + tag + "] " + cleanName;
    return ActionError::Ok;
}

ActionError WorldStore::joinSquad(PlayerId playerId, const std::string& playerName, const std::string& rawTag,
                                  SquadInfo& outSquad, std::string& outMsg) {
    outSquad = SquadInfo{};
    if (!db_) {
        outMsg = "database unavailable";
        return ActionError::InternalError;
    }
    if (playerId == 0) {
        outMsg = "invalid player";
        return ActionError::InvalidArgument;
    }
    const std::string tag = normalizeSquadTag(rawTag);
    if (tag.empty()) {
        outMsg = "squad tag must be 1-5 uppercase letters/digits";
        return ActionError::InvalidArgument;
    }

    SquadInfo existing;
    if (getPlayerSquad(playerId, existing)) {
        if (existing.tag == tag) {
            outMsg = "already a member of [" + tag + "]";
        } else {
            outMsg = "already in squad [" + existing.tag + "]; leave it first";
        }
        return ActionError::AlreadyExists;
    }

    std::string sqlErr;
    uint64_t squadId = 0;
    {
        Stmt q;
        if (!q.prepare(db_, "SELECT id FROM squads WHERE tag=?;", sqlErr)) {
            outMsg = sqlErr;
            return ActionError::InternalError;
        }
        bindText(q.get(), 1, tag);
        const int rc = sqlite3_step(q.get());
        if (rc == SQLITE_DONE) {
            outMsg = "squad [" + tag + "] not found";
            return ActionError::NotFound;
        }
        if (rc != SQLITE_ROW) {
            outMsg = sqlite3_errmsg(db_);
            return ActionError::InternalError;
        }
        squadId = toUnsigned64(sqlite3_column_int64(q.get(), 0));
    }

    const std::string cleanPlayer = playerName.empty() ? ("Pilot-" + std::to_string(playerId))
                                                       : playerName.substr(0, kMaxPlayerNameLen);
    {
        Stmt ins;
        if (!ins.prepare(db_, "INSERT INTO squad_members (player_id, squad_id, player_name) VALUES (?,?,?);", sqlErr)) {
            outMsg = sqlErr;
            return ActionError::InternalError;
        }
        sqlite3_bind_int64(ins.get(), 1, toSigned64(playerId));
        sqlite3_bind_int64(ins.get(), 2, toSigned64(squadId));
        bindText(ins.get(), 3, cleanPlayer);
        if (sqlite3_step(ins.get()) != SQLITE_DONE) {
            outMsg = sqlite3_errmsg(db_);
            return ActionError::InternalError;
        }
    }

    getPlayerSquad(playerId, outSquad);
    outMsg = "Joined squad [" + outSquad.tag + "] " + outSquad.name;
    return ActionError::Ok;
}

ActionError WorldStore::leaveSquad(PlayerId playerId, std::string& outMsg) {
    if (!db_) {
        outMsg = "database unavailable";
        return ActionError::InternalError;
    }
    if (playerId == 0) {
        outMsg = "invalid player";
        return ActionError::InvalidArgument;
    }

    std::string sqlErr;
    uint64_t squadId = 0;
    std::string tag;
    PlayerId leaderId = 0;
    {
        Stmt q;
        if (!q.prepare(db_,
                       "SELECT s.id, s.tag, s.leader_id "
                       "FROM squad_members m JOIN squads s ON m.squad_id = s.id WHERE m.player_id=?;",
                       sqlErr)) {
            outMsg = sqlErr;
            return ActionError::InternalError;
        }
        sqlite3_bind_int64(q.get(), 1, toSigned64(playerId));
        const int rc = sqlite3_step(q.get());
        if (rc == SQLITE_DONE) {
            outMsg = "you are not in a squad";
            return ActionError::NotFound;
        }
        if (rc != SQLITE_ROW) {
            outMsg = sqlite3_errmsg(db_);
            return ActionError::InternalError;
        }
        squadId = toUnsigned64(sqlite3_column_int64(q.get(), 0));
        tag = colText(q.get(), 1);
        leaderId = toUnsigned64(sqlite3_column_int64(q.get(), 2));
    }

    {
        Stmt del;
        if (!del.prepare(db_, "DELETE FROM squad_members WHERE player_id=?;", sqlErr)) {
            outMsg = sqlErr;
            return ActionError::InternalError;
        }
        sqlite3_bind_int64(del.get(), 1, toSigned64(playerId));
        if (sqlite3_step(del.get()) != SQLITE_DONE) {
            outMsg = sqlite3_errmsg(db_);
            return ActionError::InternalError;
        }
    }

    PlayerId nextLeader = 0;
    {
        Stmt next;
        if (next.prepare(db_, "SELECT player_id FROM squad_members WHERE squad_id=? ORDER BY rowid ASC LIMIT 1;", sqlErr)) {
            sqlite3_bind_int64(next.get(), 1, toSigned64(squadId));
            if (sqlite3_step(next.get()) == SQLITE_ROW) {
                nextLeader = toUnsigned64(sqlite3_column_int64(next.get(), 0));
            }
        }
    }

    if (nextLeader == 0) {
        Stmt delSquad;
        if (delSquad.prepare(db_, "DELETE FROM squads WHERE id=?;", sqlErr)) {
            sqlite3_bind_int64(delSquad.get(), 1, toSigned64(squadId));
            sqlite3_step(delSquad.get());
        }
    } else if (leaderId == playerId) {
        Stmt updLeader;
        if (updLeader.prepare(db_, "UPDATE squads SET leader_id=? WHERE id=?;", sqlErr)) {
            sqlite3_bind_int64(updLeader.get(), 1, toSigned64(nextLeader));
            sqlite3_bind_int64(updLeader.get(), 2, toSigned64(squadId));
            sqlite3_step(updLeader.get());
        }
    }

    outMsg = "Left squad [" + tag + "]";
    return ActionError::Ok;
}

bool WorldStore::getPlayerSquad(PlayerId playerId, SquadInfo& outSquad) const {
    outSquad = SquadInfo{};
    if (!db_ || playerId == 0) return false;

    std::string sqlErr;
    {
        Stmt q;
        if (!q.prepare(db_,
                       "SELECT s.id, s.tag, s.name, s.leader_id, s.created_at "
                       "FROM squad_members m JOIN squads s ON m.squad_id = s.id WHERE m.player_id=?;",
                       sqlErr)) {
            return false;
        }
        sqlite3_bind_int64(q.get(), 1, toSigned64(playerId));
        if (sqlite3_step(q.get()) != SQLITE_ROW) return false;
        outSquad.id = toUnsigned64(sqlite3_column_int64(q.get(), 0));
        outSquad.tag = colText(q.get(), 1);
        outSquad.name = colText(q.get(), 2);
        outSquad.leaderId = toUnsigned64(sqlite3_column_int64(q.get(), 3));
        outSquad.createdAt = toUnsigned64(sqlite3_column_int64(q.get(), 4));
    }

    {
        Stmt m;
        if (m.prepare(db_, "SELECT player_name FROM squad_members WHERE squad_id=? ORDER BY player_name ASC;", sqlErr)) {
            sqlite3_bind_int64(m.get(), 1, toSigned64(outSquad.id));
            while (sqlite3_step(m.get()) == SQLITE_ROW) {
                outSquad.members.push_back(colText(m.get(), 0));
            }
        }
    }
    return true;
}

bool WorldStore::areSameSquad(PlayerId playerA, PlayerId playerB) const {
    if (!db_ || playerA == 0 || playerB == 0) return false;
    std::string sqlErr;
    Stmt q;
    if (!q.prepare(db_,
                   "SELECT COUNT(*) FROM squad_members a JOIN squad_members b ON a.squad_id = b.squad_id "
                   "WHERE a.player_id=? AND b.player_id=?;",
                   sqlErr)) {
        return false;
    }
    sqlite3_bind_int64(q.get(), 1, toSigned64(playerA));
    sqlite3_bind_int64(q.get(), 2, toSigned64(playerB));
    if (sqlite3_step(q.get()) == SQLITE_ROW) {
        return sqlite3_column_int(q.get(), 0) > 0;
    }
    return false;
}

bool WorldStore::loadCommunityEvent(CommunityEventState& out, std::string& error) {
    out = makeCommunityEvent(1);
    if (!db_) {
        error = "database not open";
        return false;
    }
    Stmt q;
    if (!q.prepare(db_,
                   "SELECT cycle_id, kind, progress, target, reward_credits, reward_xp, title "
                   "FROM community_events WHERE id = 1;",
                   error)) {
        return false;
    }
    const int rc = sqlite3_step(q.get());
    if (rc == SQLITE_DONE) {
        return true;
    }
    if (rc != SQLITE_ROW) {
        error = sqlite3_errmsg(db_);
        return false;
    }
    const int64_t cycleId = sqlite3_column_int64(q.get(), 0);
    const int kindRaw = sqlite3_column_int(q.get(), 1);
    const int64_t progress = sqlite3_column_int64(q.get(), 2);
    const int64_t target = sqlite3_column_int64(q.get(), 3);
    const int64_t rewardCredits = sqlite3_column_int64(q.get(), 4);
    const int rewardXp = sqlite3_column_int(q.get(), 5);
    const std::string title = colText(q.get(), 6);

    if (cycleId < 1 || kindRaw < 0 || !isValidCommunityGoalKind(uint8_t(kindRaw)) || target < 1) {
        out = makeCommunityEvent(1);
        return true;
    }
    out.cycleId = uint32_t(cycleId);
    out.kind = CommunityGoalKind(uint8_t(kindRaw));
    out.progress = uint32_t(std::max<int64_t>(0, progress));
    out.target = uint32_t(target);
    out.rewardCredits = std::max<int64_t>(0, rewardCredits);
    out.rewardXp = std::max<int32_t>(0, rewardXp);
    out.title = title.empty() ? makeCommunityEvent(out.cycleId).title : title;
    return true;
}

bool WorldStore::saveCommunityEvent(const CommunityEventState& ev, std::string& error) {
    if (!db_) {
        error = "database not open";
        return false;
    }
    Stmt q;
    if (!q.prepare(db_,
                   "INSERT INTO community_events (id, cycle_id, kind, progress, target, reward_credits, reward_xp, title) "
                   "VALUES (1, ?, ?, ?, ?, ?, ?, ?) "
                   "ON CONFLICT(id) DO UPDATE SET "
                   "cycle_id = excluded.cycle_id, "
                   "kind = excluded.kind, "
                   "progress = excluded.progress, "
                   "target = excluded.target, "
                   "reward_credits = excluded.reward_credits, "
                   "reward_xp = excluded.reward_xp, "
                   "title = excluded.title;",
                   error)) {
        return false;
    }
    sqlite3_bind_int64(q.get(), 1, int64_t(std::max<uint32_t>(1u, ev.cycleId)));
    sqlite3_bind_int(q.get(), 2, int(ev.kind));
    sqlite3_bind_int64(q.get(), 3, int64_t(ev.progress));
    sqlite3_bind_int64(q.get(), 4, int64_t(std::max<uint32_t>(1u, ev.target)));
    sqlite3_bind_int64(q.get(), 5, std::max<int64_t>(0, ev.rewardCredits));
    sqlite3_bind_int(q.get(), 6, std::max<int32_t>(0, ev.rewardXp));
    bindText(q.get(), 7, ev.title);
    if (sqlite3_step(q.get()) != SQLITE_DONE) {
        error = sqlite3_errmsg(db_);
        return false;
    }
    return true;
}

namespace {

std::string serializeCargoBlob(const std::array<int32_t, 8>& cargo) {
    std::string out;
    out.reserve(32);
    for (size_t i = 0; i < cargo.size(); ++i) {
        if (i > 0) out.push_back(',');
        out += std::to_string(std::max<int32_t>(0, cargo[i]));
    }
    return out;
}

std::array<int32_t, 8> parseCargoBlob(const std::string& blob) {
    std::array<int32_t, 8> out{};
    size_t idx = 0;
    size_t pos = 0;
    while (idx < out.size() && pos <= blob.size()) {
        const size_t comma = blob.find(',', pos);
        const std::string token = (comma == std::string::npos) ? blob.substr(pos) : blob.substr(pos, comma - pos);
        if (!token.empty()) {
            char* endPtr = nullptr;
            const long long val = std::strtoll(token.c_str(), &endPtr, 10);
            if (endPtr != token.c_str() && val > 0) {
                out[idx] = val > std::numeric_limits<int32_t>::max()
                               ? std::numeric_limits<int32_t>::max()
                               : int32_t(val);
            }
        }
        ++idx;
        if (comma == std::string::npos) break;
        pos = comma + 1;
    }
    return out;
}

// Numbers separated by commas, each within 0..most; those missing are 0.
template <size_t N>
std::array<int32_t, N> parseCounts(const std::string& text, int32_t most) {
    std::array<int32_t, N> out{};
    const char* p = text.c_str();
    for (size_t i = 0; i < N && *p; ++i) {
        char* end = nullptr;
        const long v = std::strtol(p, &end, 10);
        if (end == p) break;
        out[i] = int32_t(std::clamp<long>(v, 0, most));
        p = *end == ',' ? end + 1 : end;
    }
    return out;
}

template <size_t N>
std::string writeCounts(const std::array<int32_t, N>& counts) {
    std::string out;
    for (int32_t v : counts) out += (out.empty() ? "" : ",") + std::to_string(v);
    return out;
}

class WalletSavepoint {
public:
    explicit WalletSavepoint(sqlite3* db) : db_(db) {
        if (db_) {
            active_ = (sqlite3_exec(db_, "SAVEPOINT wallet_op;", nullptr, nullptr, nullptr) == SQLITE_OK);
        }
    }
    ~WalletSavepoint() { rollback(); }
    WalletSavepoint(const WalletSavepoint&) = delete;
    WalletSavepoint& operator=(const WalletSavepoint&) = delete;

    bool active() const { return active_; }

    bool commit() {
        if (!active_) return false;
        active_ = false;
        return sqlite3_exec(db_, "RELEASE SAVEPOINT wallet_op;", nullptr, nullptr, nullptr) == SQLITE_OK;
    }

    void rollback() {
        if (!active_) return;
        active_ = false;
        sqlite3_exec(db_, "ROLLBACK TO SAVEPOINT wallet_op; RELEASE SAVEPOINT wallet_op;", nullptr, nullptr, nullptr);
    }

private:
    sqlite3* db_ = nullptr;
    bool active_ = false;
};

}  // namespace

WalletState WorldStore::getOrCreateWallet(PlayerId playerId) {
    WalletState out;
    out.playerId = playerId;
    if (!db_ || playerId == 0) return out;

    std::string sqlErr;
    {
        Stmt ins;
        if (ins.prepare(db_,
                        "INSERT OR IGNORE INTO player_wallets (player_id, credits, materials, cargo_blob) "
                        "VALUES (?, 1000, 100.0, '0,0,0,0,0,0,0,0');",
                        sqlErr)) {
            sqlite3_bind_int64(ins.get(), 1, toSigned64(playerId));
            sqlite3_step(ins.get());
        }
    }

    Stmt q;
    if (!q.prepare(db_, "SELECT credits, materials, cargo_blob, rare_blob, upgrades_blob, contract, cores FROM player_wallets WHERE player_id=?;",
                   sqlErr)) {
        return out;
    }
    sqlite3_bind_int64(q.get(), 1, toSigned64(playerId));
    if (sqlite3_step(q.get()) == SQLITE_ROW) {
        out.credits = std::max<int64_t>(0, sqlite3_column_int64(q.get(), 0));
        const double mat = sqlite3_column_double(q.get(), 1);
        out.materials = (std::isfinite(mat) && mat >= 0.0) ? mat : 0.0;
        out.cargo = parseCargoBlob(colText(q.get(), 2));
        out.rare.counts = parseCounts<4>(colText(q.get(), 3), kMaxRareResourceCount);
        const auto levels = parseCounts<size_t(kUpgradeCount)>(colText(q.get(), 4), ShipUpgrades::kMaxLevel);
        for (int i = 0; i < kUpgradeCount; ++i) *upgradeSlot(out.upgrades, i) = levels[size_t(i)];
        out.cores = std::clamp(sqlite3_column_int(q.get(), 6), 0, play::kCoresHeld);
        if (const void* blob = sqlite3_column_blob(q.get(), 5)) {
            Contract c;
            if (net::decodeContract(static_cast<const uint8_t*>(blob), size_t(sqlite3_column_bytes(q.get(), 5)), c)) out.contract = std::move(c);
        }
    }
    Stmt links;
    if (links.prepare(db_,
                      "SELECT galaxy_x, galaxy_y, galaxy_z, cell_level, cell_x, cell_y, cell_z, star_idx, planet_idx "
                      "FROM player_links WHERE player_id=?;",
                      sqlErr)) {
        sqlite3_bind_int64(links.get(), 1, toSigned64(playerId));
        while (sqlite3_step(links.get()) == SQLITE_ROW) out.tradeLinks.push_back(colPlanet(links.get(), 0));
    }
    return out;
}

bool WorldStore::saveWallet(const WalletState& w) {
    std::string sqlErr;
    Stmt upd;
    if (!upd.prepare(db_,
                     "UPDATE player_wallets SET credits=?, materials=?, cargo_blob=?, rare_blob=?, upgrades_blob=?, contract=?, cores=? WHERE player_id=?;",
                     sqlErr)) {
        return false;
    }
    sqlite3_bind_int64(upd.get(), 1, w.credits);
    sqlite3_bind_double(upd.get(), 2, w.materials);
    bindText(upd.get(), 3, serializeCargoBlob(w.cargo));
    bindText(upd.get(), 4, writeCounts(w.rare.counts));
    ShipUpgrades up = w.upgrades;
    std::array<int32_t, size_t(kUpgradeCount)> levels{};
    for (int i = 0; i < kUpgradeCount; ++i) levels[size_t(i)] = *upgradeSlot(up, i);
    bindText(upd.get(), 5, writeCounts(levels));
    if (w.contract) {
        const std::vector<uint8_t> blob = net::encodeContract(*w.contract);
        sqlite3_bind_blob(upd.get(), 6, blob.data(), int(blob.size()), SQLITE_TRANSIENT);
    } else {
        sqlite3_bind_null(upd.get(), 6);
    }
    sqlite3_bind_int(upd.get(), 7, w.cores);
    sqlite3_bind_int64(upd.get(), 8, toSigned64(w.playerId));
    return sqlite3_step(upd.get()) == SQLITE_DONE;
}

bool WorldStore::adjustWallet(PlayerId playerId, int64_t deltaCredits, double deltaMaterials, WalletState* outWallet) {
    if (!db_ || playerId == 0 || !std::isfinite(deltaMaterials)) return false;

    WalletSavepoint sp(db_);
    if (!sp.active()) return false;

    WalletState w = getOrCreateWallet(playerId);
    if (deltaCredits < 0) {
        if (deltaCredits == std::numeric_limits<int64_t>::min() || w.credits < -deltaCredits) {
            return false;
        }
    } else if (deltaCredits > 0) {
        if (w.credits > std::numeric_limits<int64_t>::max() - deltaCredits) {
            return false;
        }
    }
    const int64_t nextCredits = w.credits + deltaCredits;
    const double nextMaterials = w.materials + deltaMaterials;
    if (nextCredits < 0 || !std::isfinite(nextMaterials) || nextMaterials < -1e-9) {
        return false;
    }
    w.credits = nextCredits;
    // What does not fit in the hold is lost, as in a game played alone.
    w.materials = deltaMaterials > 0.0 ? std::max(w.materials, std::min(nextMaterials, maxMaterialsCapacity(w.upgrades))) : std::max(0.0, nextMaterials);
    if (!saveWallet(w) || !sp.commit()) return false;
    if (outWallet) *outWallet = w;
    return true;
}

bool WorldStore::executeAuthoritativeTrade(PlayerId playerId, const PlanetKey& planet, uint8_t commodity,
                                           int32_t quantity, bool isBuy, int64_t totalCredits, WalletState* outWallet,
                                           std::string* outReason) {
    (void)planet;
    auto fail = [&](const char* reason) -> bool {
        if (outReason) *outReason = reason;
        return false;
    };

    if (!db_) return fail("database unavailable");
    if (playerId == 0) return fail("invalid player");
    if (!isValidCommodityId(commodity)) return fail("Invalid commodity");
    if (quantity <= 0 || quantity > kMaxAuthoritativeTradeQty) return fail("Invalid trade quantity");
    if (totalCredits < 0) return fail("Invalid trade price");

    WalletSavepoint sp(db_);
    if (!sp.active()) return fail("database transaction error");

    WalletState w = getOrCreateWallet(playerId);
    const size_t idx = size_t(commodity);
    if (isBuy) {
        if (w.credits < totalCredits) return fail("Insufficient credits");
        if (w.cargo[idx] > std::numeric_limits<int32_t>::max() - quantity) return fail("Cargo overflow");
        double volume = commoditySpec(Commodity(commodity)).unitVolume * double(quantity);
        for (size_t i = 0; i < w.cargo.size(); ++i) volume += commoditySpec(Commodity(i)).unitVolume * double(w.cargo[i]);
        if (volume > maxTradeCargoVolume(w.upgrades) + 1e-6) return fail(tradeStatusMessage(TradeStatus::InsufficientCargoSpace));
        w.credits -= totalCredits;
        w.cargo[idx] += quantity;
    } else {
        if (w.cargo[idx] < quantity) return fail("Insufficient cargo");
        if (w.credits > std::numeric_limits<int64_t>::max() - totalCredits) return fail("Credits overflow");
        w.cargo[idx] -= quantity;
        w.credits += totalCredits;
    }

    if (!saveWallet(w)) return fail("database write failed");
    if (!sp.commit()) return fail("database commit failed");
    if (outWallet) *outWallet = w;
    if (outReason) outReason->clear();
    return true;
}

bool WorldStore::spendStructureMaterials(PlayerId playerId, double cost, WalletState* outWallet) {
    if (!std::isfinite(cost) || cost < 0.0) return false;
    if (cost == 0.0) {
        if (!db_ || playerId == 0) return false;
        const WalletState w = getOrCreateWallet(playerId);
        if (outWallet) *outWallet = w;
        return true;
    }
    return adjustWallet(playerId, 0, -cost, outWallet);
}

bool WorldStore::refundStructureMaterials(PlayerId playerId, double refund, WalletState* outWallet) {
    if (!std::isfinite(refund) || refund < 0.0) return false;
    if (refund == 0.0) {
        if (!db_ || playerId == 0) return false;
        const WalletState w = getOrCreateWallet(playerId);
        if (outWallet) *outWallet = w;
        return true;
    }
    return adjustWallet(playerId, 0, refund, outWallet);
}

// ---- Who is who, and what each may do with his account -------------------------------------------

PlayerId WorldStore::playerForToken(const std::string& token, const std::string& name, uint64_t nowSec) {
    if (!db_) return 0;
    std::string sqlErr;
    const bool known = net::isValidToken(token);
    if (known) {
        if (const PlayerId id = tokenHolder(token); id != 0) {
            Stmt upd;
            if (!upd.prepare(db_, "UPDATE players SET name=?, seen_at=? WHERE id=?;", sqlErr)) return 0;
            bindText(upd.get(), 1, name);
            sqlite3_bind_int64(upd.get(), 2, toSigned64(nowSec));
            sqlite3_bind_int64(upd.get(), 3, toSigned64(id));
            return sqlite3_step(upd.get()) == SQLITE_DONE ? id : 0;
        }
    }
    Stmt ins;
    if (!ins.prepare(db_, "INSERT INTO players (name, seen_at) VALUES (?,?);", sqlErr)) return 0;
    bindText(ins.get(), 1, name);
    sqlite3_bind_int64(ins.get(), 2, toSigned64(nowSec));
    if (sqlite3_step(ins.get()) != SQLITE_DONE) return 0;
    const PlayerId id = toUnsigned64(sqlite3_last_insert_rowid(db_));
    // A guest has no token: nobody can come back to him.
    return !known || bindToken(token, id, nowSec) ? id : 0;
}

// ---- Accounts and machines ------------------------------------------------------------------------

std::optional<WorldStore::Account> WorldStore::findAccount(const std::string& login) {
    std::string sqlErr;
    Stmt q;
    if (!db_ || login.empty() || !q.prepare(db_, "SELECT player_id, password FROM accounts WHERE login=?;", sqlErr)) return std::nullopt;
    bindText(q.get(), 1, login);
    if (sqlite3_step(q.get()) != SQLITE_ROW) return std::nullopt;
    return Account{toUnsigned64(sqlite3_column_int64(q.get(), 0)), colText(q.get(), 1)};
}

std::string WorldStore::loginOf(PlayerId playerId) {
    std::string sqlErr;
    Stmt q;
    if (!db_ || !q.prepare(db_, "SELECT login FROM accounts WHERE player_id=?;", sqlErr)) return {};
    sqlite3_bind_int64(q.get(), 1, toSigned64(playerId));
    return sqlite3_step(q.get()) == SQLITE_ROW ? colText(q.get(), 0) : std::string();
}

ActionError WorldStore::createAccount(PlayerId playerId, const std::string& login, const std::string& password, uint64_t nowSec, std::string& msg) {
    if (playerId == 0 || login.empty() || password.empty()) {
        msg = "not a login and a password";
        return ActionError::InvalidArgument;
    }
    if (!loginOf(playerId).empty()) {
        msg = "this pilot has an account already";
        return ActionError::AlreadyExists;
    }
    if (findAccount(login)) {
        msg = "this login is taken";
        return ActionError::AlreadyExists;
    }
    std::string sqlErr;
    Stmt ins;
    if (!ins.prepare(db_, "INSERT INTO accounts (player_id, login, password, created_at) VALUES (?,?,?,?);", sqlErr)) {
        msg = "the server cannot keep the account";
        return ActionError::InternalError;
    }
    sqlite3_bind_int64(ins.get(), 1, toSigned64(playerId));
    bindText(ins.get(), 2, login);
    bindText(ins.get(), 3, password);
    sqlite3_bind_int64(ins.get(), 4, toSigned64(nowSec));
    if (sqlite3_step(ins.get()) != SQLITE_DONE) {
        msg = "the server cannot keep the account";
        return ActionError::InternalError;
    }
    return ActionError::Ok;
}

bool WorldStore::setPassword(PlayerId playerId, const std::string& password) {
    std::string sqlErr;
    Stmt upd;
    if (!db_ || password.empty() || !upd.prepare(db_, "UPDATE accounts SET password=? WHERE player_id=?;", sqlErr)) return false;
    bindText(upd.get(), 1, password);
    sqlite3_bind_int64(upd.get(), 2, toSigned64(playerId));
    return sqlite3_step(upd.get()) == SQLITE_DONE && sqlite3_changes(db_) == 1;
}

bool WorldStore::bindToken(const std::string& token, PlayerId playerId, uint64_t nowSec) {
    std::string sqlErr;
    Stmt ins;
    if (!db_ || !net::isValidToken(token) ||
        !ins.prepare(db_, "INSERT OR REPLACE INTO player_tokens (token_digest, player_id, seen_at) VALUES (?,?,?);", sqlErr)) {
        return false;
    }
    bindText(ins.get(), 1, net::sha256Hex(token));
    sqlite3_bind_int64(ins.get(), 2, toSigned64(playerId));
    sqlite3_bind_int64(ins.get(), 3, toSigned64(nowSec));
    return sqlite3_step(ins.get()) == SQLITE_DONE;
}

PlayerId WorldStore::tokenHolder(const std::string& token) {
    std::string sqlErr;
    Stmt q;
    if (!db_ || !q.prepare(db_, "SELECT player_id FROM player_tokens WHERE token_digest=?;", sqlErr)) return 0;
    bindText(q.get(), 1, net::sha256Hex(token));
    return sqlite3_step(q.get()) == SQLITE_ROW ? toUnsigned64(sqlite3_column_int64(q.get(), 0)) : 0;
}

bool WorldStore::forgetToken(const std::string& token) {
    std::string sqlErr;
    Stmt del;
    if (!db_ || !del.prepare(db_, "DELETE FROM player_tokens WHERE token_digest=?;", sqlErr)) return false;
    bindText(del.get(), 1, net::sha256Hex(token));
    return sqlite3_step(del.get()) == SQLITE_DONE;
}

bool WorldStore::forgetOtherTokens(PlayerId playerId, const std::string& keep) {
    std::string sqlErr;
    Stmt del;
    if (!db_ || !del.prepare(db_, "DELETE FROM player_tokens WHERE player_id=? AND token_digest<>?;", sqlErr)) return false;
    sqlite3_bind_int64(del.get(), 1, toSigned64(playerId));
    bindText(del.get(), 2, keep.empty() ? std::string() : net::sha256Hex(keep));
    return sqlite3_step(del.get()) == SQLITE_DONE;
}

bool WorldStore::hasProgress(PlayerId playerId) {
    const WalletState now = getOrCreateWallet(playerId);
    const WalletState fresh;
    if (now.credits != fresh.credits || now.materials != fresh.materials || now.cores != 0 || now.contract || !now.rare.empty() ||
        now.cargo != fresh.cargo) {
        return true;
    }
    std::string sqlErr;
    Stmt q;
    if (!q.prepare(db_,
                   "SELECT EXISTS(SELECT 1 FROM parcels WHERE owner_id=?1) OR EXISTS(SELECT 1 FROM player_claims WHERE player_id=?1) "
                   "OR EXISTS(SELECT 1 FROM player_links WHERE player_id=?1) OR EXISTS(SELECT 1 FROM squad_members WHERE player_id=?1);",
                   sqlErr)) {
        return true;
    }
    sqlite3_bind_int64(q.get(), 1, toSigned64(playerId));
    return sqlite3_step(q.get()) != SQLITE_ROW || sqlite3_column_int(q.get(), 0) != 0;
}

bool WorldStore::hasTradeLink(PlayerId playerId, const PlanetKey& planet) {
    std::string sqlErr;
    Stmt q;
    if (!q.prepare(db_,
                   "SELECT 1 FROM player_links WHERE player_id=? AND galaxy_x=? AND galaxy_y=? AND galaxy_z=? AND cell_level=? "
                   "AND cell_x=? AND cell_y=? AND cell_z=? AND star_idx=? AND planet_idx=?;",
                   sqlErr)) {
        return false;
    }
    sqlite3_bind_int64(q.get(), 1, toSigned64(playerId));
    bindPlanet(q.get(), 2, planet);
    return sqlite3_step(q.get()) == SQLITE_ROW;
}

std::vector<build::OutpostCapabilities> WorldStore::outpostsOf(PlayerId playerId, const PlanetKey& planet) {
    std::vector<build::OutpostCapabilities> out;
    std::string sqlErr;
    Stmt q;
    if (!db_ || !q.prepare(db_,
                           "SELECT s.parcel_id, s.prefab_id FROM structures s JOIN parcels p ON s.parcel_id = p.id "
                           "WHERE p.owner_id=? AND p.galaxy_x=? AND p.galaxy_y=? AND p.galaxy_z=? AND p.cell_level=? "
                           "AND p.cell_x=? AND p.cell_y=? AND p.cell_z=? AND p.star_idx=? AND p.planet_idx=? ORDER BY s.parcel_id;",
                           sqlErr)) {
        return out;
    }
    sqlite3_bind_int64(q.get(), 1, toSigned64(playerId));
    bindPlanet(q.get(), 2, planet);
    std::vector<StructureRecord> of;      // the structures of one parcel
    auto close = [&] {
        if (!of.empty()) out.push_back(build::computeOutpostCapabilities(of));
        of.clear();
    };
    while (sqlite3_step(q.get()) == SQLITE_ROW) {
        StructureRecord s;
        s.parcelId = toUnsigned64(sqlite3_column_int64(q.get(), 0));
        s.prefabId = uint16_t(sqlite3_column_int(q.get(), 1));
        if (!of.empty() && of.back().parcelId != s.parcelId) close();
        of.push_back(s);
    }
    close();
    return out;
}

double WorldStore::beaconTradeBonus(PlayerId playerId, const PlanetKey& planet) {
    double best = 0.0;
    for (const build::OutpostCapabilities& caps : outpostsOf(playerId, planet)) best = std::max(best, caps.beaconTradeBonus);
    return best;
}

bool WorldStore::firstClaim(PlayerId playerId, const std::string& claim) {
    std::string sqlErr;
    Stmt ins;
    if (!ins.prepare(db_, "INSERT OR IGNORE INTO player_claims (player_id, claim) VALUES (?,?);", sqlErr)) return false;
    sqlite3_bind_int64(ins.get(), 1, toSigned64(playerId));
    bindText(ins.get(), 2, claim);
    return sqlite3_step(ins.get()) == SQLITE_DONE && sqlite3_changes(db_) == 1;
}

// What goes into the hold of a deposit he mines: no more than there is left of it for him. What each has
// dug out is kept, or he would find the deposit whole again by coming back.
bool WorldStore::mineDeposit(WalletState& w, const PlanetKey& planet, uint32_t resource, double units) {
    const double rig = std::max(1.0, extractorYieldMultiplier(w.upgrades));
    std::string sqlErr;
    const double dug = minedOf(w.playerId, planet, resource);      // units of the deposit; the rig makes more of each
    const double room = std::max(0.0, maxMaterialsCapacity(w.upgrades) - w.materials);
    const double yield = std::min({units, room, std::max(0.0, play::kDeposit - dug) * rig});
    w.materials += yield;
    Stmt ins;
    if (!ins.prepare(db_,
                     "INSERT OR REPLACE INTO mined (player_id, galaxy_x, galaxy_y, galaxy_z, cell_level, cell_x, cell_y, cell_z, "
                     "star_idx, planet_idx, resource_id, units) VALUES (?,?,?,?,?,?,?,?,?,?,?,?);",
                     sqlErr)) {
        return false;
    }
    sqlite3_bind_int64(ins.get(), 1, toSigned64(w.playerId));
    bindPlanet(ins.get(), 2, planet);
    sqlite3_bind_int64(ins.get(), 11, int64_t(resource));
    sqlite3_bind_double(ins.get(), 12, dug + yield / rig);
    return sqlite3_step(ins.get()) == SQLITE_DONE;
}

bool WorldStore::addCores(PlayerId playerId, int count) {
    WalletSavepoint sp(db_);
    if (!sp.active() || playerId == 0) return false;
    WalletState w = getOrCreateWallet(playerId);
    if (w.cores + count < 0 || w.cores + count > play::kCoresHeld) return false;
    w.cores += count;
    return saveWallet(w) && sp.commit();
}

double WorldStore::minedOf(PlayerId playerId, const PlanetKey& planet, uint32_t resource) {
    std::string sqlErr;
    Stmt q;
    if (!q.prepare(db_,
                   "SELECT units FROM mined WHERE player_id=? AND galaxy_x=? AND galaxy_y=? AND galaxy_z=? AND cell_level=? "
                   "AND cell_x=? AND cell_y=? AND cell_z=? AND star_idx=? AND planet_idx=? AND resource_id=?;",
                   sqlErr)) {
        return 0.0;
    }
    sqlite3_bind_int64(q.get(), 1, toSigned64(playerId));
    bindPlanet(q.get(), 2, planet);
    sqlite3_bind_int64(q.get(), 11, int64_t(resource));
    return sqlite3_step(q.get()) == SQLITE_ROW ? sqlite3_column_double(q.get(), 0) : 0.0;
}

double WorldStore::depositLeft(PlayerId playerId, const PlanetKey& planet, uint32_t resource) {
    return std::max(0.0, play::kDeposit - minedOf(playerId, planet, resource));
}

bool WorldStore::awardEmptiedDeposit(PlayerId playerId, const PlanetKey& planet, uint32_t resource) {
    StarSystem sys;
    if (playerId == 0 || resource < kFirstDepositId || !systemOf(planet, sys)) return false;
    WalletSavepoint sp(db_);
    if (!sp.active()) return false;
    const Planet& p = sys.planets[size_t(planet.planet)];
    const bool ruins = classifyPlanet(p, planet == hub_).state == SettlementState::Ruins;
    // Where the deposits lie does not depend on the gate, which only has a say in the cores.
    for (const ResourceNode& n : systemResources(sys, planet.galaxy, hub_, true)) {
        if (n.planet != planet.planet || n.id != resource) continue;
        if (minedOf(playerId, planet, resource) < play::kDeposit - 1.0) break;      // it was not he who dug it out
        WalletState w = getOrCreateWallet(playerId);
        const RareYield y = rareYieldOfDeposit(p.type, ruins || n.kind == ResourceKind::Debris, inCrystalCavern(p.seed, p.type, p.radiusKm * 1000.0, n.dir),
                                               extractorYieldMultiplier(w.upgrades));
        w.rare.add(y.resource, y.quantity);
        if (!saveWallet(w)) return false;
        break;
    }
    // Whole again for everyone when it comes back.
    std::string sqlErr;
    Stmt del;
    if (!del.prepare(db_,
                     "DELETE FROM mined WHERE galaxy_x=? AND galaxy_y=? AND galaxy_z=? AND cell_level=? AND cell_x=? AND cell_y=? "
                     "AND cell_z=? AND star_idx=? AND planet_idx=? AND resource_id=?;",
                     sqlErr)) {
        return false;
    }
    bindPlanet(del.get(), 1, planet);
    sqlite3_bind_int64(del.get(), 10, int64_t(resource));
    return sqlite3_step(del.get()) == SQLITE_DONE && sp.commit();
}

ActionError WorldStore::applyAccountAction(PlayerId playerId, const net::AccountActionMsg& action, const ZoneKey& at, int rank, uint64_t nowSec,
                                           WalletState& out, std::string& outMsg) {
    using Kind = net::AccountActionKind;
    outMsg.clear();
    auto refuse = [&](ActionError error, const char* why) {
        outMsg = why;
        return error;
    };
    if (!db_ || playerId == 0) return refuse(ActionError::InternalError, "database unavailable");
    WalletSavepoint sp(db_);      // refused half-way through, nothing of it stays
    if (!sp.active()) return refuse(ActionError::InternalError, "database unavailable");
    WalletState w = getOrCreateWallet(playerId);
    const PlanetKey& planet = action.planet;

    // All but crafting and the rewards for what he knows takes being there.
    const bool there = at.inSystem && planet.planet >= 0 && at.planetKey() == planet;
    StarSystem sys;
    auto settlement = [&] {
        if (!there || !systemOf(planet, sys)) return false;
        const SettlementState state = classifyPlanet(sys.planets[size_t(planet.planet)], planet == hub_).state;
        return state == SettlementState::Outpost || state == SettlementState::Metropolis;
    };
    auto pay = [&](int64_t price) {
        if (price < 0 || w.credits < price) return false;
        w.credits -= price;
        return true;
    };
    auto earn = [&](int64_t credits) { w.credits += std::min(credits, std::numeric_limits<int64_t>::max() - w.credits); };
    constexpr const char* kPoor = "Insufficient credits";
    constexpr const char* kNoSettlement = "no living settlement here";
    constexpr const char* kPaidAlready = "this reward was already paid here";

    switch (action.kind) {
        case Kind::BuyMaterials: {
            if (!settlement()) return refuse(ActionError::PermissionDenied, kNoSettlement);
            const double cap = maxMaterialsCapacity(w.upgrades);
            if (w.materials >= cap - 1e-6) return refuse(ActionError::QuotaExceeded, "the materials hold is full");
            if (!pay(kMaterialsPackCost)) return refuse(ActionError::InvalidArgument, kPoor);
            w.materials = std::min(cap, w.materials + kMaterialsPackAmount);
            break;
        }
        case Kind::BuyCore:
            if (!settlement()) return refuse(ActionError::PermissionDenied, kNoSettlement);
            if (w.cores >= play::kCoresHeld) return refuse(ActionError::QuotaExceeded, "the hold takes no more energy cores");
            if (!pay(kEnergyCoreCost)) return refuse(ActionError::InvalidArgument, kPoor);
            ++w.cores;
            break;
        case Kind::BuyUpgrade: {
            int* level = action.a < uint32_t(kUpgradeCount) ? upgradeSlot(w.upgrades, int(action.a)) : nullptr;
            if (!level) return refuse(ActionError::InvalidArgument, "no such upgrade");
            const bool onPad = action.b == 1;
            if (onPad) {
                const auto mine = there ? outpostsOf(playerId, planet) : std::vector<build::OutpostCapabilities>{};
                if (std::none_of(mine.begin(), mine.end(), [](const auto& caps) { return caps.hasLandingPad; }))
                    return refuse(ActionError::PermissionDenied, "you have no landing pad here");
            } else if (!settlement()) {
                return refuse(ActionError::PermissionDenied, kNoSettlement);
            }
            const int64_t cost = effectiveUpgradeCost(*level, upgradeBaseCost(int(action.a)), onPad);
            if (cost < 0) return refuse(ActionError::QuotaExceeded, "already at max level");
            if (!pay(cost)) return refuse(ActionError::InvalidArgument, kPoor);
            ++*level;
            break;
        }
        case Kind::AcceptContract: {
            if (w.contract) return refuse(ActionError::AlreadyExists, "deliver your active contract first");
            if (!settlement()) return refuse(ActionError::PermissionDenied, kNoSettlement);
            const auto gal = universe_->galaxyAt(planet.galaxy);
            if (!gal) return refuse(ActionError::NotFound, "no such contract");
            const std::vector<Contract> offered = generateSettlementContracts(Galaxy(gal->params), planet.galaxy, sys, planet.planet, hub_, 3);
            const auto it = std::find_if(offered.begin(), offered.end(), [&](const Contract& c) { return c.id == action.b; });
            if (it == offered.end()) return refuse(ActionError::NotFound, "no such contract");
            w.contract = *it;
            break;
        }
        case Kind::DeliverContract:
            if (!w.contract) return refuse(ActionError::NotFound, "no contract was accepted on this server");
            if (!there || w.contract->to != planet) return refuse(ActionError::PermissionDenied, "the delivery is due elsewhere");
            earn(int64_t(std::llround(double(w.contract->reward) * contractPayoutMultiplier(rank))));
            w.contract.reset();
            break;
        case Kind::FundTradeLink: {
            if (!there) return refuse(ActionError::PermissionDenied, "you are not there");
            if (hasTradeLink(playerId, planet)) return refuse(ActionError::AlreadyExists, "this world has its trade link");
            if (w.tradeLinks.size() >= net::kMaxTradeLinks) return refuse(ActionError::QuotaExceeded, "too many trade links");
            const auto mine = outpostsOf(playerId, planet);
            if (std::none_of(mine.begin(), mine.end(), canEstablishAutomatedLink))
                return refuse(ActionError::PermissionDenied, "it takes a LandingPad and a BeaconPylon");
            if (!pay(kAutomatedTradeLinkCost)) return refuse(ActionError::InvalidArgument, kPoor);
            Stmt ins;
            if (!ins.prepare(db_, "INSERT INTO player_links VALUES (?,?,?,?,?,?,?,?,?,?);", outMsg)) return ActionError::InternalError;
            sqlite3_bind_int64(ins.get(), 1, toSigned64(playerId));
            bindPlanet(ins.get(), 2, planet);
            if (sqlite3_step(ins.get()) != SQLITE_DONE) return refuse(ActionError::InternalError, "database write failed");
            w.tradeLinks.push_back(planet);
            break;
        }
        case Kind::MineDeposit:
            if (!there) return refuse(ActionError::PermissionDenied, "you are not there");
            if (action.a < kFirstDepositId || !resourceExists(planet, action.a)) return refuse(ActionError::NotFound, "nothing of the kind lies there");
            if (ledger_.taken(planet, action.a, nowSec)) return refuse(ActionError::AlreadyExists, "someone has emptied it already");
            if (!(action.units > 0.0)) return refuse(ActionError::InvalidArgument, "nothing was mined");
            if (!mineDeposit(w, planet, action.a, action.units)) return refuse(ActionError::InternalError, "database write failed");
            break;
        case Kind::Craft: {
            if (action.a >= uint32_t(kBlueprintCount)) return refuse(ActionError::InvalidArgument, "no such blueprint");
            const BlueprintId id = BlueprintId(action.a);
            if (blueprintSpec(id).rewardCores > 0 && w.cores >= play::kCoresHeld) return refuse(ActionError::QuotaExceeded, "the hold takes no more energy cores");
            if (!spendBlueprintInputs(id, w.materials, w.rare)) return refuse(ActionError::InvalidArgument, "insufficient resources");
            const BlueprintSpec& spec = blueprintSpec(id);
            w.materials = std::max(w.materials, std::min(maxMaterialsCapacity(w.upgrades), w.materials + spec.rewardMaterials));
            earn(spec.rewardCredits);
            w.cores = std::min(play::kCoresHeld, w.cores + spec.rewardCores);
            break;
        }
        case Kind::ClaimMilestone:
            if (action.a >= uint32_t(kMilestoneCount)) return refuse(ActionError::InvalidArgument, "no such reward");
            if (!firstClaim(playerId, "milestone " + std::to_string(action.a))) return refuse(ActionError::AlreadyExists, kPaidAlready);
            earn(milestoneSpec(MilestoneId(action.a)).rewardCredits);
            break;
        case Kind::ClaimCodex: {
            const CodexEntryKind kind = CodexEntryKind(std::min<uint32_t>(action.a, 255));
            if (action.a > uint32_t(CodexEntryKind::Phenomenon) || action.b >= uint64_t(CodexState{}.totalEntries(kind)))
                return refuse(ActionError::InvalidArgument, "no such reward");
            if (!firstClaim(playerId, "codex " + std::to_string(action.a) + " " + std::to_string(action.b)))
                return refuse(ActionError::AlreadyExists, kPaidAlready);
            earn(kCodexDiscoveryCredits);
            break;
        }
        case Kind::ClaimLore:
            if (action.a >= uint32_t(kLoreTabletCount)) return refuse(ActionError::InvalidArgument, "no such reward");
            if (!firstClaim(playerId, "lore " + std::to_string(action.a))) return refuse(ActionError::AlreadyExists, kPaidAlready);
            earn(kLoreDecodeCredits);
            break;
        case Kind::ClaimWormhole:
            if (!at.inSystem || at.galaxy != planet.galaxy || at.star != planet.star || !systemAt(planet.galaxy, planet.star, sys) || !sys.wormhole ||
                action.b == 0 || sys.wormhole->pairId != action.b)
                return refuse(ActionError::NotFound, "no such wormhole here");
            if (!firstClaim(playerId, "wormhole " + std::to_string(action.b))) return refuse(ActionError::AlreadyExists, kPaidAlready);
            earn(kWormholeFirstTraversalCredits);
            break;
        case Kind::ClaimEarth:
            // Whoever comes into the system of the Sun has found it.
            if (!at.inSystem || at.galaxy != kEarthPlanetKey.galaxy || at.star != kEarthPlanetKey.star)
                return refuse(ActionError::PermissionDenied, "this is not Earth");
            if (!firstClaim(playerId, "earth")) return refuse(ActionError::AlreadyExists, kPaidAlready);
            earn(kFindEarthCreditBonus);
            break;
        default: return refuse(ActionError::InvalidArgument, "unknown request");
    }
    if (!saveWallet(w) || !sp.commit()) return refuse(ActionError::InternalError, "database write failed");
    out = std::move(w);
    return ActionError::Ok;
}

}  // namespace wx::server
