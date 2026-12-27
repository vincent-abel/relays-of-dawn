// Unit tests for functional outpost module operations (build/outpost_ops.h),
// plus integration checks with probe scan lock, trade margin bonuses, and progress persistence.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

#include "build/outpost_ops.h"
#include "build/prefabs.h"
#include "game/progress.h"
#include "scan/probes.h"
#include "test_dirs.h"
#include "world/trade.h"

using namespace wx;
using namespace wx::build;

static int failures = 0;
#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);          \
            ++failures;                                                          \
        }                                                                        \
    } while (0)

namespace {

StructureRecord makeStruct(StructureId id, ParcelId parcelId, uint16_t prefabId) {
    StructureRecord s;
    s.id = id;
    s.parcelId = parcelId;
    s.prefabId = prefabId;
    return s;
}

void testPrefabIdAlignment() {
    const PrefabDesc* hab = getPrefab(kPrefabHabitatPod);
    const PrefabDesc* tower = getPrefab(kPrefabWatchTower);
    const PrefabDesc* pad = getPrefab(kPrefabLandingPad);
    const PrefabDesc* beacon = getPrefab(kPrefabBeaconPylon);
    const PrefabDesc* sign = getPrefab(kPrefabSignBoard);
    const PrefabDesc* solar = getPrefab(kPrefabSolarArray);
    const PrefabDesc* storage = getPrefab(kPrefabStorageCrate);
    CHECK(hab && std::string(hab->name) == "HabitatPod");
    CHECK(tower && std::string(tower->name) == "WatchTower");
    CHECK(pad && std::string(pad->name) == "LandingPad");
    CHECK(beacon && std::string(beacon->name) == "BeaconPylon");
    CHECK(sign && std::string(sign->name) == "SignBoard");
    CHECK(solar && std::string(solar->name) == "SolarArray");
    CHECK(storage && std::string(storage->name) == "StorageCrate");
    CHECK(prefabPowerDeltaMw(kPrefabSolarArray) == kSolarArrayPowerMw);
    CHECK(prefabPowerDeltaMw(kPrefabWatchTower) == -kWatchTowerPowerDrawMw);
    CHECK(prefabPowerDeltaMw(kPrefabStorageCrate) == 0);
    CHECK(std::string(prefabOpsHint(kPrefabSolarArray)) == "+25 MW");
    CHECK(std::string(prefabOpsHint(kPrefabStorageCrate)) == "+100 cr cap");
    CHECK(std::string(prefabOpsHint(kPrefabWatchTower)) == "-12 MW");
    CHECK(std::string(prefabOpsHint(0)).empty());
}

void testCapabilityAggregationAndFiltering() {
    const std::vector<StructureRecord> structures = {
        makeStruct(1, 10, 0),                   // FoundationSlab (non-ops)
        makeStruct(2, 10, kPrefabHabitatPod),   // Hab #1 on parcel 10
        makeStruct(3, 10, kPrefabHabitatPod),   // Hab #2 on parcel 10
        makeStruct(4, 10, kPrefabWatchTower),   // Tower #1 on parcel 10
        makeStruct(5, 10, kPrefabLandingPad),   // Pad #1 on parcel 10
        makeStruct(6, 10, kPrefabBeaconPylon),  // Beacon #1 on parcel 10
        makeStruct(7, 10, 11),                  // ParkPlanter (non-ops)
        makeStruct(8, 10, kPrefabSolarArray),   // Solar #1 on parcel 10 (+25 MW)
        makeStruct(9, 10, kPrefabSolarArray),   // Solar #2 on parcel 10 (+25 MW -> 70 MW total)
        makeStruct(10, 20, kPrefabWatchTower),  // Tower #2 on parcel 20
        makeStruct(11, 20, kPrefabBeaconPylon), // Beacon #2 on parcel 20
        makeStruct(12, 20, kPrefabSolarArray),  // Solar #3 on parcel 20 (+25 MW)
    };

    const OutpostCapabilities p10 = computeOutpostCapabilities(structures, 10);
    CHECK(p10.totalStructures == 9);
    CHECK(p10.habitatCount == 2);
    CHECK(p10.watchtowerCount == 1);
    CHECK(p10.landingPadCount == 1);
    CHECK(p10.beaconPylonCount == 1);
    CHECK(p10.solarArrayCount == 2);
    CHECK(p10.powerGeneratedMw == 70);
    CHECK(p10.powerConsumedMw == 48);
    CHECK(!p10.underpowered());
    CHECK(std::fabs(p10.powerEfficiency - 1.0) < 1e-9);
    CHECK(p10.hasAnyOps());
    CHECK(std::fabs(p10.creditsPerMin - 36.0) < 1e-9);
    CHECK(std::fabs(p10.materialsPerMin - 1.0) < 1e-9);
    CHECK(p10.creditStorageCap == 50 + 150 * 2);
    CHECK(std::fabs(p10.materialStorageCap - (2.0 + 6.0 * 2.0)) < 1e-9);
    CHECK(std::fabs(p10.watchtowerScanBonus - 0.15) < 1e-9);
    CHECK(std::fabs(p10.watchtowerScanMultiplier - 1.15) < 1e-9);
    CHECK(std::fabs(p10.localScannerRadiusMult - 1.15) < 1e-9);
    CHECK(p10.hasLandingPad);
    CHECK(std::fabs(p10.beaconTradeBonus - 0.04) < 1e-9);
    CHECK(p10.isNavBeacon);

    const OutpostCapabilities p20 = computeOutpostCapabilities(structures, 20);
    CHECK(p20.totalStructures == 3);
    CHECK(p20.habitatCount == 0);
    CHECK(p20.creditStorageCap == 0);
    CHECK(std::fabs(p20.materialStorageCap) < 1e-9);
    CHECK(p20.watchtowerCount == 1);
    CHECK(!p20.hasLandingPad);
    CHECK(p20.beaconPylonCount == 1);
    CHECK(p20.solarArrayCount == 1);
    CHECK(!p20.underpowered());

    const OutpostCapabilities all = computeOutpostCapabilities(structures, 0);
    const OutpostCapabilities combined = combineOutpostCapabilities(p10, p20);
    CHECK(all.totalStructures == 12 && combined.totalStructures == 12);
    CHECK(all.watchtowerCount == 2 && combined.watchtowerCount == 2);
    CHECK(all.solarArrayCount == 3 && combined.solarArrayCount == 3);
    CHECK(all.powerGeneratedMw == 95 && combined.powerGeneratedMw == 95);
    CHECK(all.powerConsumedMw == 70 && combined.powerConsumedMw == 70);
    CHECK(std::fabs(all.watchtowerScanBonus - 0.30) < 1e-9);
    CHECK(std::fabs(combined.watchtowerScanMultiplier - 1.30) < 1e-9);
    CHECK(std::fabs(all.beaconTradeBonus - 0.08) < 1e-9);
    CHECK(std::fabs(combined.beaconTradeBonus - 0.08) < 1e-9);
}

void testBonusCaps() {
    // 3 habs (24), 6 towers (72), 2 pads (20), 7 beacons (70) = 186 MW -> 8 solar arrays (220 MW) for 100% power.
    const OutpostCapabilities capped = capabilitiesFromCounts(28, 3, 6, 2, 7, 8);
    CHECK(!capped.underpowered());
    CHECK(std::fabs(capped.watchtowerScanBonus - kWatchtowerScanBonusCap) < 1e-9);
    CHECK(std::fabs(capped.watchtowerScanMultiplier - 1.60) < 1e-9);
    CHECK(std::fabs(capped.beaconTradeBonus - kBeaconTradeBonusCap) < 1e-9);
    CHECK(capped.hasLandingPad);
    CHECK(capped.isNavBeacon);

    // Combining two maxed-out outposts still respects caps.
    const OutpostCapabilities merged = combineOutpostCapabilities(capped, capped);
    CHECK(std::fabs(merged.watchtowerScanBonus - kWatchtowerScanBonusCap) < 1e-9);
    CHECK(std::fabs(merged.beaconTradeBonus - kBeaconTradeBonusCap) < 1e-9);

    // Empty / non-ops outpost
    const OutpostCapabilities empty = capabilitiesFromCounts(5, 0, 0, 0, 0);
    CHECK(!empty.hasAnyOps());
    CHECK(!empty.hasLandingPad);
    CHECK(!empty.isNavBeacon);
    CHECK(!empty.underpowered());
    CHECK(empty.powerGeneratedMw == kBaseParcelPowerMw);
    CHECK(empty.powerConsumedMw == 0);
    CHECK(std::fabs(empty.powerEfficiency - 1.0) < 1e-9);
    CHECK(empty.creditStorageCap == 0);
    CHECK(std::fabs(empty.watchtowerScanMultiplier - 1.0) < 1e-9);
    CHECK(std::fabs(empty.beaconTradeBonus) < 1e-9);
}

void testPassiveYieldAndStorageCap() {
    const OutpostCapabilities caps = capabilitiesFromCounts(1, 1, 0, 0, 0);
    CHECK(caps.creditStorageCap == 200);          // 50 + 150 * 1
    CHECK(std::fabs(caps.materialStorageCap - 8.0) < 1e-9);  // 2 + 6 * 1

    // Zero or negative elapsed seconds -> zero yield
    CHECK(computeOutpostYield(caps, 0.0).credits == 0);
    CHECK(computeOutpostYield(caps, -10.0).credits == 0);

    // 1 minute -> 18 cr, 0.5 mat, not capped
    const OutpostYieldSnapshot oneMin = computeOutpostYield(caps, 60.0);
    CHECK(oneMin.credits == 18);
    CHECK(std::fabs(oneMin.materials - 0.5) < 1e-9);
    CHECK(!oneMin.capped);

    // 5 minutes -> 90 cr, 2.5 mat, not capped
    const OutpostYieldSnapshot fiveMin = computeOutpostYield(caps, 300.0);
    CHECK(fiveMin.credits == 90);
    CHECK(std::fabs(fiveMin.materials - 2.5) < 1e-9);
    CHECK(!fiveMin.capped);

    // 60 minutes -> clamped to 200 cr and 8.0 mat, capped == true
    const OutpostYieldSnapshot oneHour = computeOutpostYield(caps, 3600.0);
    CHECK(oneHour.credits == 200);
    CHECK(std::fabs(oneHour.materials - 8.0) < 1e-9);
    CHECK(oneHour.capped);

    // Accumulator lifecycle
    OutpostYieldAccumulator acc;
    CHECK(acc.preview(caps, 1000).credits == 0);  // uninitialized epoch
    CHECK(acc.collect(caps, 1000).credits == 0);  // initializes epoch to 1000
    CHECK(acc.lastCollectEpoch == 1000);

    const OutpostYieldSnapshot preview = acc.preview(caps, 1180);  // +3 min
    CHECK(preview.credits == 54);
    CHECK(std::fabs(preview.materials - 1.5) < 1e-9);
    CHECK(acc.lastCollectEpoch == 1000);  // preview does not mutate

    const OutpostYieldSnapshot collected = acc.collect(caps, 1180);
    CHECK(collected.credits == 54);
    CHECK(std::fabs(collected.materials - 1.5) < 1e-9);
    CHECK(acc.lastCollectEpoch == 1180);

    // Immediately collecting again yields 0
    CHECK(acc.collect(caps, 1180).credits == 0);

    // Reset moves epoch forward
    acc.reset(2000);
    CHECK(acc.lastCollectEpoch == 2000);
    CHECK(acc.preview(caps, 2060).credits == 18);
}

void testLandingPadRefuelEligibility() {
    const OutpostCapabilities withPad = capabilitiesFromCounts(1, 0, 0, 1, 0);
    const OutpostCapabilities noPad = capabilitiesFromCounts(1, 1, 0, 0, 0);

    // Eligible when pad exists, fuel < 99%, and cooldown elapsed
    CHECK(canLandingPadRefuel(withPad, 50.0, 100.0, 20.0, 0.0));
    CHECK(canLandingPadRefuel(withPad, 98.5, 100.0, 20.0, 0.0));

    // Not eligible without pad
    CHECK(!canLandingPadRefuel(noPad, 50.0, 100.0, 20.0, 0.0));

    // Not eligible when fuel >= 99%
    CHECK(!canLandingPadRefuel(withPad, 99.0, 100.0, 20.0, 0.0));
    CHECK(!canLandingPadRefuel(withPad, 100.0, 100.0, 20.0, 0.0));

    // Not eligible during cooldown
    CHECK(!canLandingPadRefuel(withPad, 50.0, 100.0, 12.0, 10.0, 5.0));
    CHECK(canLandingPadRefuel(withPad, 50.0, 100.0, 15.0, 10.0, 5.0));
}

void testWatchtowerScanIntegration() {
    Signature sig;
    sig.key = PlanetKey{{0, 0, 0}, {{1, 0, 0, 0}, 0}, 2};
    sig.category = SignatureCategory::Mineral;
    sig.pos = {2.0, 0.0, 0.0};
    sig.signal.gravitic = 0.40f;
    sig.signal.signatureRadius = 1.0f;
    sig.strength = 0.40f;

    ProbeFormation f;
    f.kind = Formation::Tetra4;
    f.centre = sig.pos;
    f.step = 2;  // wide enough that base lock < 100%

    const int baseLock = scanLock(f, ScanScale::System, sig, nullptr, 1.0);
    const OutpostCapabilities twoTowers = capabilitiesFromCounts(2, 0, 2, 0, 0);
    const int boostedLock = scanLock(f, ScanScale::System, sig, nullptr, twoTowers.watchtowerScanMultiplier);
    CHECK(baseLock > 0 && baseLock < 100);
    CHECK(boostedLock > baseLock);
}

void testBeaconTradeAndNavIntegration() {
    CHECK(applyBeaconBuyDiscount(100, 0.04) == 96);
    CHECK(applyBeaconBuyDiscount(100, 0.16) == 84);
    CHECK(applyBeaconBuyDiscount(100, 0.50) == 84);  // clamped to 16%
    CHECK(applyBeaconSellBonus(100, 0.04) == 104);
    CHECK(applyBeaconSellBonus(100, 0.16) == 116);
    CHECK(applyBeaconSellBonus(100, 0.50) == 116);   // clamped to 16%

    const PlanetKey key{{0, 0, 0}, {{1, 1, 0, 0}, 0}, 1};
    const uint64_t seed = 987654321ull;
    MarketState m = generateMarket(seed, key, "Frontier Alpha", MarketProfile::PlayerOutpost, 6, 1000);
    const OutpostCapabilities threeBeacons = capabilitiesFromCounts(3, 0, 0, 0, 3);  // +12%

    const int64_t baseBuy = marketBuyPrice(m, seed, Commodity::Electronics, 0.0);
    const int64_t bonusBuy = marketBuyPrice(m, seed, Commodity::Electronics, threeBeacons.beaconTradeBonus);
    const int64_t baseSell = marketSellPrice(m, seed, Commodity::Electronics, 0.0);
    const int64_t bonusSell = marketSellPrice(m, seed, Commodity::Electronics, threeBeacons.beaconTradeBonus);
    CHECK(bonusBuy < baseBuy);
    CHECK(bonusSell > baseSell);

    // High-visibility navigation beacon signature
    Planet p;
    p.name = "Kepler-4";
    p.posKm = {kAuKm, 0.0, 0.0};
    const Signature normalSig = outpostSignature(p, key, false);
    const Signature beaconSig = outpostSignature(p, key, true);
    CHECK(beaconSig.signal.signatureRadius > normalSig.signal.signatureRadius);
    CHECK(beaconSig.signal.em >= normalSig.signal.em);
    CHECK(beaconSig.place.find("[Beacon]") != std::string::npos);
}

void testProgressYieldEpochPersistence() {
    const std::filesystem::path dir = testDirectory("outpost_ops");
    std::filesystem::create_directories(dir);
    const std::string path = (dir / "progress.txt").string();
    std::error_code ec;
    std::filesystem::remove(path, ec);

    const uint64_t seed = 424242ull;
    {
        Progress prog;
        prog.useFile(path);
        prog.follow(seed, PlanetKey{});
        prog.here().outpostCollectEpoch[100001] = 1700000123ull;
        prog.here().outpostCollectEpoch[100002] = 1700000999ull;
        prog.touch();
        std::string err;
        CHECK(prog.save(err, 1700001000ull));
    }
    {
        Progress prog;
        prog.useFile(path);
        prog.follow(seed, PlanetKey{});
        const auto& epochs = prog.here().outpostCollectEpoch;
        CHECK(epochs.size() == 2);
        CHECK(epochs.at(100001) == 1700000123ull);
        CHECK(epochs.at(100002) == 1700000999ull);
    }
    std::filesystem::remove_all(dir, ec);
}

void testPowerGridAndSolarRecovery() {
    // Base parcel core (20 MW) handles starter facilities (1 Hab = 8 MW, 1 Pad = 10 MW -> 18 MW) at 100%.
    const OutpostCapabilities starter = computeOutpostCapabilities({
        makeStruct(1, 1, kPrefabHabitatPod),
        makeStruct(2, 1, kPrefabLandingPad),
    });
    CHECK(starter.powerGeneratedMw == 20);
    CHECK(starter.powerConsumedMw == 18);
    CHECK(!starter.underpowered());
    CHECK(std::fabs(starter.powerEfficiency - 1.0) < 1e-9);
    CHECK(std::fabs(starter.creditsPerMin - 18.0) < 1e-9);

    // Adding WatchTower (12 MW), BeaconPylon (10 MW), and SignBoard (2 MW) pushes draw to 42 MW > 20 MW.
    const OutpostCapabilities overloaded = computeOutpostCapabilities({
        makeStruct(1, 1, kPrefabHabitatPod),
        makeStruct(2, 1, kPrefabLandingPad),
        makeStruct(3, 1, kPrefabWatchTower),
        makeStruct(4, 1, kPrefabBeaconPylon),
        makeStruct(5, 1, kPrefabSignBoard),
    });
    CHECK(overloaded.powerGeneratedMw == 20);
    CHECK(overloaded.powerConsumedMw == 42);
    CHECK(overloaded.underpowered());
    const double expectedEff = 20.0 / 42.0;
    CHECK(std::fabs(overloaded.powerEfficiency - expectedEff) < 1e-9);
    CHECK(std::fabs(overloaded.creditsPerMin - 18.0 * expectedEff) < 1e-9);
    CHECK(std::fabs(overloaded.materialsPerMin - 0.5 * expectedEff) < 1e-9);
    CHECK(std::fabs(overloaded.watchtowerScanBonus - 0.15 * expectedEff) < 1e-9);
    CHECK(std::fabs(overloaded.watchtowerScanMultiplier - (1.0 + 0.15 * expectedEff)) < 1e-9);
    CHECK(std::fabs(overloaded.beaconTradeBonus - 0.04 * expectedEff) < 1e-9);

    // Severe overload clamps efficiency at kMinPowerEfficiency (0.35).
    const OutpostCapabilities severe = capabilitiesFromCounts(10, 2, 8, 0, 0);  // 16 + 96 = 112 MW vs 20 MW
    CHECK(severe.underpowered());
    CHECK(std::fabs(severe.powerEfficiency - kMinPowerEfficiency) < 1e-9);
    CHECK(std::fabs(severe.creditsPerMin - (36.0 * kMinPowerEfficiency)) < 1e-9);
    CHECK(std::fabs(severe.watchtowerScanBonus - (kWatchtowerScanBonusCap * kMinPowerEfficiency)) < 1e-9);

    // Adding 1 SolarArray (+25 MW -> 45 MW >= 42 MW) restores 100% efficiency.
    const OutpostCapabilities recovered = computeOutpostCapabilities({
        makeStruct(1, 1, kPrefabHabitatPod),
        makeStruct(2, 1, kPrefabLandingPad),
        makeStruct(3, 1, kPrefabWatchTower),
        makeStruct(4, 1, kPrefabBeaconPylon),
        makeStruct(5, 1, kPrefabSignBoard),
        makeStruct(6, 1, kPrefabSolarArray),
    });
    CHECK(recovered.solarArrayCount == 1);
    CHECK(recovered.powerGeneratedMw == 45);
    CHECK(recovered.powerConsumedMw == 42);
    CHECK(!recovered.underpowered());
    CHECK(std::fabs(recovered.powerEfficiency - 1.0) < 1e-9);
    CHECK(std::fabs(recovered.creditsPerMin - 18.0) < 1e-9);
    CHECK(std::fabs(recovered.watchtowerScanBonus - 0.15) < 1e-9);
    CHECK(std::fabs(recovered.beaconTradeBonus - 0.04) < 1e-9);

    // combineOutpostCapabilities recomputes combined grid efficiency.
    const OutpostCapabilities solarOnly = capabilitiesFromCounts(1, 0, 0, 0, 0, 1);
    const OutpostCapabilities combined = combineOutpostCapabilities(overloaded, solarOnly);
    CHECK(combined.powerGeneratedMw == 45);
    CHECK(combined.powerConsumedMw == 42);
    CHECK(!combined.underpowered());
    CHECK(std::fabs(combined.powerEfficiency - 1.0) < 1e-9);
}

void testStorageCrateExpansion() {
    // Storage crates alone still register storage capacity & ops presence.
    const OutpostCapabilities cratesOnly = computeOutpostCapabilities({
        makeStruct(1, 1, kPrefabStorageCrate),
        makeStruct(2, 1, kPrefabStorageCrate),
    });
    CHECK(cratesOnly.hasAnyOps());
    CHECK(cratesOnly.storageCount == 2);
    CHECK(cratesOnly.creditStorageCap == 200);
    CHECK(std::fabs(cratesOnly.materialStorageCap - 8.0) < 1e-9);
    CHECK(cratesOnly.powerConsumedMw == 0);

    // 1 HabitatPod (200 cr, 8 mat) + 2 StorageCrates (+200 cr, +8 mat) -> 400 cr, 16 mat cap.
    const OutpostCapabilities expanded = computeOutpostCapabilities({
        makeStruct(1, 1, kPrefabHabitatPod),
        makeStruct(2, 1, kPrefabStorageCrate),
        makeStruct(3, 1, kPrefabStorageCrate),
    });
    CHECK(expanded.creditStorageCap == 400);
    CHECK(std::fabs(expanded.materialStorageCap - 16.0) < 1e-9);

    // After 60 minutes (1080 cr raw, 30 mat raw), clamped to the expanded 400 cr / 16 mat caps.
    const OutpostYieldSnapshot oneHour = computeOutpostYield(expanded, 3600.0);
    CHECK(oneHour.credits == 400);
    CHECK(std::fabs(oneHour.materials - 16.0) < 1e-9);
    CHECK(oneHour.capped);
}

}  // namespace

int main() {
    testPrefabIdAlignment();
    testCapabilityAggregationAndFiltering();
    testBonusCaps();
    testPassiveYieldAndStorageCap();
    testLandingPadRefuelEligibility();
    testWatchtowerScanIntegration();
    testBeaconTradeAndNavIntegration();
    testProgressYieldEpochPersistence();
    testPowerGridAndSolarRecovery();
    testStorageCrateExpansion();

    if (failures > 0) {
        std::printf("test_outpost_ops: %d failure(s)\n", failures);
        return 1;
    }
    std::printf("test_outpost_ops: all checks passed\n");
    return 0;
}
