// Ship hull liveries, cockpit HUD accent themes, settings persistence, and Protocol v10 peer sync.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <set>
#include <string>

#include "core/paths.h"
#include "game/settings.h"
#include "net/protocol.h"
#include "test_dirs.h"
#include "world/livery.h"

using namespace wx;

static int failures = 0;
#define CHECK(cond)                                                     \
    do {                                                                \
        if (!(cond)) {                                                  \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                 \
        }                                                               \
    } while (0)

int main() {
    // 1. All 6 curated livery presets have unique non-empty ids & names and valid RGB values.
    CHECK(kShipLiveryCount == 6);
    std::set<std::string> ids, names;
    for (int i = 0; i < kShipLiveryCount; ++i) {
        const ShipLivery liv = static_cast<ShipLivery>(i);
        const LiveryInfo& info = liveryInfo(liv);
        CHECK(info.id && info.id[0] != '\0');
        CHECK(info.name && info.name[0] != '\0');
        ids.insert(info.id);
        names.insert(info.name);
        for (int c = 0; c < 3; ++c) {
            CHECK(std::isfinite(info.hullTintRgb[c]) && info.hullTintRgb[c] > 0.0f && info.hullTintRgb[c] <= 2.0f);
            CHECK(std::isfinite(info.hudAccentRgb[c]) && info.hudAccentRgb[c] >= 0.0f && info.hudAccentRgb[c] <= 1.0f);
        }
        ShipLivery parsed = ShipLivery::Default;
        CHECK(parseShipLivery(info.id, parsed) && parsed == liv);
        CHECK(parseShipLivery(info.name, parsed) && parsed == liv);
    }
    CHECK(int(ids.size()) == kShipLiveryCount);
    CHECK(int(names.size()) == kShipLiveryCount);

    // Default livery is Standard Issue with neutral (1, 1, 1) hull tint.
    const LiveryInfo& def = liveryInfo(ShipLivery::Default);
    CHECK(std::string(def.name) == "Standard Issue");
    CHECK(def.hullTintRgb[0] == 1.0f && def.hullTintRgb[1] == 1.0f && def.hullTintRgb[2] == 1.0f);

    // 2. saneLivery bounds clamping.
    CHECK(saneLivery(-100) == ShipLivery::Default);
    CHECK(saneLivery(-1) == ShipLivery::Default);
    for (int i = 0; i < kShipLiveryCount; ++i) {
        CHECK(saneLivery(i) == static_cast<ShipLivery>(i));
    }
    CHECK(saneLivery(kShipLiveryCount) == ShipLivery::Default);
    CHECK(saneLivery(42) == ShipLivery::Default);
    CHECK(saneLivery(255) == ShipLivery::Default);

    // Case-insensitive and alias parsing; unknown strings leave output unchanged.
    {
        ShipLivery out = ShipLivery::Cobalt;
        CHECK(parseShipLivery("DAWN_GOLD", out) && out == ShipLivery::DawnGold);
        CHECK(parseShipLivery("dawn-gold", out) && out == ShipLivery::DawnGold);
        CHECK(parseShipLivery("Obsidian Stealth", out) && out == ShipLivery::Obsidian);
        CHECK(parseShipLivery("emerald", out) && out == ShipLivery::Emerald);
        CHECK(!parseShipLivery("ultraviolet", out) && out == ShipLivery::Emerald);
        CHECK(!parseShipLivery("", out) && out == ShipLivery::Emerald);
    }

    // 3. Settings save/load round-trip and backwards compatibility.
    const std::filesystem::path dir = testDirectory("relays-of-dawn-test-livery");
    std::filesystem::remove_all(dir);
    const std::string path = utf8Path(dir / "settings.txt");
    {
        std::string err;
        for (int i = 0; i < kShipLiveryCount; ++i) {
            Settings w;
            w.shipLivery = static_cast<ShipLivery>(i);
            CHECK(writeSettings(path, w, err));
            Settings r;
            CHECK(readSettings(path, r, err));
            CHECK(r.shipLivery == static_cast<ShipLivery>(i));
        }

        // Legacy settings file without ship_livery keeps default; unknown ship_livery is ignored.
        std::ofstream(fsPath(path), std::ios::trunc) << "relays-of-dawn settings 2\nship_design classic\n";
        Settings legacy;
        CHECK(readSettings(path, legacy, err));
        CHECK(legacy.ship == ShipDesign::Classic && legacy.shipLivery == ShipLivery::Default);

        std::ofstream(fsPath(path), std::ios::trunc) << "relays-of-dawn settings 2\nship_livery nonexistent\n";
        Settings unknown;
        unknown.shipLivery = ShipLivery::Crimson;
        CHECK(readSettings(path, unknown, err));
        CHECK(unknown.shipLivery == ShipLivery::Crimson);
    }
    std::filesystem::remove_all(dir);

    // 4. Protocol v10 PlayerState encode/decode round-trip with shipLivery.
    CHECK(net::kProtoVersion >= 10);
    {
        RemotePlayerState in;
        in.id = 77;
        std::strncpy(in.name, "Vanguard", sizeof(in.name) - 1);
        in.zone.galaxy = {1, -2, 3};
        in.zone.inSystem = true;
        in.zone.star = {{1, 10, 20, 30}, 2};
        in.zone.planet = 1;
        in.onFoot = false;
        in.posKm = {12.5, -4.25, 88.0};
        in.rot = {1.0, 0.0, 0.0, 0.0};
        in.velKmS = {0.1, 0.2, -0.3};
        in.thrust = 0.75f;
        in.gear = 0.0f;
        in.shipDesign = uint8_t(ShipDesign::Runic);
        in.explorerRank = 4;
        in.serverTimeMs = 987654321ULL;

        for (uint8_t liv = 0; liv < uint8_t(kShipLiveryCount); ++liv) {
            in.shipLivery = liv;
            const std::vector<uint8_t> bytes = net::encodePlayerState(in);
            RemotePlayerState out;
            CHECK(net::decodePlayerState(bytes.data(), bytes.size(), out));
            CHECK(out.id == in.id);
            CHECK(std::string(out.name) == "Vanguard");
            CHECK(out.shipDesign == in.shipDesign);
            CHECK(out.shipLivery == liv);
            CHECK(out.explorerRank == in.explorerRank);
            CHECK(out.serverTimeMs == in.serverTimeMs);
            // Truncated payload must be rejected.
            CHECK(!net::decodePlayerState(bytes.data(), bytes.size() - 1, out));
        }
    }

    if (failures > 0) {
        std::printf("test_livery: %d failures\n", failures);
        return 1;
    }
    std::printf("test_livery: all checks passed\n");
    return 0;
}
