// Functional outpost module capabilities: passive HabitatPod yield, WatchTower scan boost,
// LandingPad free refuel/repair eligibility, BeaconPylon trade margin & nav-beacon bonuses,
// SolarArray power grid generation, and StorageCrate yield storage expansion.
// Pure C++20 (lives in wx_core) with no graphics dependency.
#pragma once
#include <cstdint>
#include <vector>

#include "world/types.h"

namespace wx::build {

// Protocol prefab IDs from data/prefabs/build.wxprefab (stable, never renumbered).
inline constexpr uint16_t kPrefabHabitatPod = 6;
inline constexpr uint16_t kPrefabWatchTower = 7;
inline constexpr uint16_t kPrefabLandingPad = 8;
inline constexpr uint16_t kPrefabBeaconPylon = 9;
inline constexpr uint16_t kPrefabSignBoard = 10;
inline constexpr uint16_t kPrefabSolarArray = 12;
inline constexpr uint16_t kPrefabStorageCrate = 13;

// Outpost power grid tuning (megawatts).
inline constexpr int kBaseParcelPowerMw = 20;
inline constexpr int kSolarArrayPowerMw = 25;
inline constexpr int kHabitatPodPowerDrawMw = 8;
inline constexpr int kWatchTowerPowerDrawMw = 12;
inline constexpr int kLandingPadPowerDrawMw = 10;
inline constexpr int kBeaconPylonPowerDrawMw = 10;
inline constexpr int kSignBoardPowerDrawMw = 2;
inline constexpr double kMinPowerEfficiency = 0.35;

// Passive yield & storage tuning per HabitatPod and StorageCrate.
inline constexpr double kHabitatCreditsPerMin = 18.0;
inline constexpr double kHabitatMaterialsPerMin = 0.5;
inline constexpr int64_t kBaseCreditStorageCap = 50;
inline constexpr int64_t kCreditStoragePerHabitat = 150;
inline constexpr int64_t kCreditStoragePerStorage = 100;
inline constexpr double kBaseMaterialStorageCap = 2.0;
inline constexpr double kMaterialStoragePerHabitat = 6.0;
inline constexpr double kMaterialStoragePerStorage = 4.0;

// WatchTower probe scan & local scanner radius bonuses.
inline constexpr double kWatchtowerScanBonusPer = 0.15;
inline constexpr double kWatchtowerScanBonusCap = 0.60;

// LandingPad free refuel/repair eligibility.
inline constexpr double kLandingPadRefuelThreshold = 0.99;
inline constexpr double kLandingPadRefuelCooldownSec = 5.0;

// Visitor-open outpost LandingPad tip & anti-abuse server cooldown.
inline constexpr int64_t kVisitorRefuelTipCredits = 25;
inline constexpr uint64_t kVisitorRefuelCooldownSec = 60;

// BeaconPylon trade bonus: 0.04 per pylon, at most 0.16, where kBeaconSpreadCut of the merchant's margin is gone.
inline constexpr double kBeaconSpreadCut = 0.75;
inline constexpr double kBeaconTradeBonusPer = 0.04;
inline constexpr double kBeaconTradeBonusCap = 0.16;

struct OutpostCapabilities {
    int totalStructures = 0;
    int habitatCount = 0;
    int watchtowerCount = 0;
    int landingPadCount = 0;
    int beaconPylonCount = 0;
    int solarArrayCount = 0;
    int storageCount = 0;
    int signBoardCount = 0;

    int powerGeneratedMw = kBaseParcelPowerMw;
    int powerConsumedMw = 0;
    double powerEfficiency = 1.0;

    double creditsPerMin = 0.0;
    double materialsPerMin = 0.0;
    int64_t creditStorageCap = 0;
    double materialStorageCap = 0.0;

    double watchtowerScanBonus = 0.0;       // 0.0 .. kWatchtowerScanBonusCap
    double watchtowerScanMultiplier = 1.0;  // 1.0 .. 1.0 + kWatchtowerScanBonusCap
    double localScannerRadiusMult = 1.0;    // 1.0 .. 1.0 + kWatchtowerScanBonusCap

    bool hasLandingPad = false;

    double beaconTradeBonus = 0.0;          // 0.0 .. kBeaconTradeBonusCap
    bool isNavBeacon = false;

    bool underpowered() const { return powerConsumedMw > powerGeneratedMw; }

    bool hasAnyOps() const {
        return habitatCount > 0 || watchtowerCount > 0 || landingPadCount > 0 ||
               beaconPylonCount > 0 || solarArrayCount > 0 || storageCount > 0;
    }
};

// Net MW delta for a prefab (+power for generators, -draw for powered facilities, 0 otherwise).
int prefabPowerDeltaMw(uint16_t prefabId);

// Compact HUD hint for a buildable prefab (e.g. "+25 MW", "-12 MW", "+100 cr cap"), or "".
const char* prefabOpsHint(uint16_t prefabId);

// Computes derived rates, caps, power grid efficiency, and multipliers from raw module counts.
OutpostCapabilities capabilitiesFromCounts(int totalStructures, int habitatCount, int watchtowerCount,
                                           int landingPadCount, int beaconPylonCount,
                                           int solarArrayCount = 0, int storageCount = 0,
                                           int signBoardCount = 0);

// Aggregates capabilities from placed structures. When filterParcelId != 0, only structures
// belonging to that parcel are counted.
OutpostCapabilities computeOutpostCapabilities(const std::vector<StructureRecord>& structures,
                                               ParcelId filterParcelId = 0);

// Combines two capability summaries (e.g. across multiple parcels or planets in a system),
// re-applying caps so bonuses never exceed their maximums.
OutpostCapabilities combineOutpostCapabilities(const OutpostCapabilities& a, const OutpostCapabilities& b);

// True when a ship with `currentFuel` / `maxFuel` is eligible for free LandingPad refuel/repair.
bool canLandingPadRefuel(const OutpostCapabilities& caps, double currentFuel, double maxFuel,
                         double nowSec, double lastRefuelSec,
                         double cooldownSec = kLandingPadRefuelCooldownSec);

// True when `parcel` belongs to another player in multiplayer.
bool isVisitorOutpost(const ParcelRecord& parcel, PlayerId localPlayerId, bool online);

// True when a ship is eligible for free visitor refuel at another player's outpost LandingPad.
bool canVisitorLandingPadRefuel(const ParcelRecord& parcel, const OutpostCapabilities& caps,
                                PlayerId localPlayerId, bool online,
                                double currentFuel, double maxFuel,
                                double nowSec, double lastRefuelSec,
                                double cooldownSec = kLandingPadRefuelCooldownSec);

// The share of the merchant's margin still paid with that bonus: 1 without pylons, down to
// 1 - kBeaconSpreadCut with four. It never reaches 0, or a market would pay for what it has just sold.
double beaconSpreadShare(double beaconTradeBonus);

struct OutpostYieldSnapshot {
    int64_t credits = 0;
    double materials = 0.0;
    double elapsedSec = 0.0;
    bool capped = false;
};

// Pure-logic computation of accrued passive yield over `elapsedSec`, clamped to storage caps.
OutpostYieldSnapshot computeOutpostYield(const OutpostCapabilities& caps, double elapsedSec);

// Tracks passive yield accrual for a parcel since `lastCollectEpoch` (unix seconds).
struct OutpostYieldAccumulator {
    uint64_t lastCollectEpoch = 0;

    OutpostYieldSnapshot preview(const OutpostCapabilities& caps, uint64_t nowEpoch) const;
    OutpostYieldSnapshot collect(const OutpostCapabilities& caps, uint64_t nowEpoch);
    void reset(uint64_t nowEpoch);
};

}  // namespace wx::build
