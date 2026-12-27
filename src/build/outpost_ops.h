// Functional outpost module capabilities: passive HabitatPod yield, WatchTower scan boost,
// LandingPad free refuel/repair eligibility, and BeaconPylon trade margin & nav-beacon bonuses.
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

// Passive yield & storage tuning per HabitatPod.
inline constexpr double kHabitatCreditsPerMin = 18.0;
inline constexpr double kHabitatMaterialsPerMin = 0.5;
inline constexpr int64_t kBaseCreditStorageCap = 50;
inline constexpr int64_t kCreditStoragePerHabitat = 150;
inline constexpr double kBaseMaterialStorageCap = 2.0;
inline constexpr double kMaterialStoragePerHabitat = 6.0;

// WatchTower probe scan & local scanner radius bonuses.
inline constexpr double kWatchtowerScanBonusPer = 0.15;
inline constexpr double kWatchtowerScanBonusCap = 0.60;

// LandingPad free refuel/repair eligibility.
inline constexpr double kLandingPadRefuelThreshold = 0.99;
inline constexpr double kLandingPadRefuelCooldownSec = 5.0;

// Visitor-open outpost LandingPad tip & anti-abuse server cooldown.
inline constexpr int64_t kVisitorRefuelTipCredits = 25;
inline constexpr uint64_t kVisitorRefuelCooldownSec = 60;

// BeaconPylon trade margin bonus (+4% sell / -4% buy per pylon, capped at +16%).
inline constexpr double kBeaconTradeBonusPer = 0.04;
inline constexpr double kBeaconTradeBonusCap = 0.16;

struct OutpostCapabilities {
    int totalStructures = 0;
    int habitatCount = 0;
    int watchtowerCount = 0;
    int landingPadCount = 0;
    int beaconPylonCount = 0;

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

    bool hasAnyOps() const {
        return habitatCount > 0 || watchtowerCount > 0 || landingPadCount > 0 || beaconPylonCount > 0;
    }
};

// Computes derived rates, caps, and multipliers from raw module counts.
OutpostCapabilities capabilitiesFromCounts(int totalStructures, int habitatCount, int watchtowerCount,
                                           int landingPadCount, int beaconPylonCount);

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

// Applies BeaconPylon trade margin bonus (-bonus on buy, +bonus on sell), clamped to valid bounds.
int64_t applyBeaconBuyDiscount(int64_t baseBuyPrice, double beaconTradeBonus);
int64_t applyBeaconSellBonus(int64_t baseSellPrice, double beaconTradeBonus);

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
