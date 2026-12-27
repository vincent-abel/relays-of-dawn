// Functional outpost module capabilities implementation (build/outpost_ops.h).
#include "build/outpost_ops.h"

#include <algorithm>
#include <cmath>

namespace wx::build {

int prefabPowerDeltaMw(uint16_t prefabId) {
    switch (prefabId) {
        case kPrefabSolarArray: return kSolarArrayPowerMw;
        case kPrefabHabitatPod: return -kHabitatPodPowerDrawMw;
        case kPrefabWatchTower: return -kWatchTowerPowerDrawMw;
        case kPrefabLandingPad: return -kLandingPadPowerDrawMw;
        case kPrefabBeaconPylon: return -kBeaconPylonPowerDrawMw;
        case kPrefabSignBoard: return -kSignBoardPowerDrawMw;
        default: return 0;
    }
}

const char* prefabOpsHint(uint16_t prefabId) {
    switch (prefabId) {
        case kPrefabSolarArray: return "+25 MW";
        case kPrefabStorageCrate: return "+100 cr cap";
        case kPrefabHabitatPod: return "-8 MW";
        case kPrefabWatchTower: return "-12 MW";
        case kPrefabLandingPad: return "-10 MW";
        case kPrefabBeaconPylon: return "-10 MW";
        case kPrefabSignBoard: return "-2 MW";
        default: return "";
    }
}

OutpostCapabilities capabilitiesFromCounts(int totalStructures, int habitatCount, int watchtowerCount,
                                           int landingPadCount, int beaconPylonCount,
                                           int solarArrayCount, int storageCount,
                                           int signBoardCount) {
    OutpostCapabilities c;
    c.totalStructures = std::max(0, totalStructures);
    c.habitatCount = std::max(0, habitatCount);
    c.watchtowerCount = std::max(0, watchtowerCount);
    c.landingPadCount = std::max(0, landingPadCount);
    c.beaconPylonCount = std::max(0, beaconPylonCount);
    c.solarArrayCount = std::max(0, solarArrayCount);
    c.storageCount = std::max(0, storageCount);
    c.signBoardCount = std::max(0, signBoardCount);

    c.powerGeneratedMw = kBaseParcelPowerMw + c.solarArrayCount * kSolarArrayPowerMw;
    c.powerConsumedMw = c.habitatCount * kHabitatPodPowerDrawMw +
                        c.watchtowerCount * kWatchTowerPowerDrawMw +
                        c.landingPadCount * kLandingPadPowerDrawMw +
                        c.beaconPylonCount * kBeaconPylonPowerDrawMw +
                        c.signBoardCount * kSignBoardPowerDrawMw;
    if (c.powerConsumedMw <= 0 || c.powerConsumedMw <= c.powerGeneratedMw) {
        c.powerEfficiency = 1.0;
    } else {
        c.powerEfficiency = std::clamp(double(c.powerGeneratedMw) / double(c.powerConsumedMw),
                                       kMinPowerEfficiency, 1.0);
    }

    if (c.habitatCount > 0) {
        c.creditsPerMin = kHabitatCreditsPerMin * double(c.habitatCount) * c.powerEfficiency;
        c.materialsPerMin = kHabitatMaterialsPerMin * double(c.habitatCount) * c.powerEfficiency;
        c.creditStorageCap = kBaseCreditStorageCap +
                             kCreditStoragePerHabitat * int64_t(c.habitatCount) +
                             kCreditStoragePerStorage * int64_t(c.storageCount);
        c.materialStorageCap = kBaseMaterialStorageCap +
                               kMaterialStoragePerHabitat * double(c.habitatCount) +
                               kMaterialStoragePerStorage * double(c.storageCount);
    } else if (c.storageCount > 0) {
        c.creditStorageCap = kCreditStoragePerStorage * int64_t(c.storageCount);
        c.materialStorageCap = kMaterialStoragePerStorage * double(c.storageCount);
    }

    c.watchtowerScanBonus =
        std::min(kWatchtowerScanBonusCap, kWatchtowerScanBonusPer * double(c.watchtowerCount)) * c.powerEfficiency;
    c.watchtowerScanMultiplier = 1.0 + c.watchtowerScanBonus;
    c.localScannerRadiusMult = 1.0 + c.watchtowerScanBonus;

    c.hasLandingPad = c.landingPadCount >= 1;

    c.beaconTradeBonus =
        std::min(kBeaconTradeBonusCap, kBeaconTradeBonusPer * double(c.beaconPylonCount)) * c.powerEfficiency;
    c.isNavBeacon = c.beaconPylonCount >= 1;

    return c;
}

OutpostCapabilities computeOutpostCapabilities(const std::vector<StructureRecord>& structures,
                                               ParcelId filterParcelId) {
    int total = 0;
    int habitats = 0;
    int watchtowers = 0;
    int landingPads = 0;
    int beaconPylons = 0;
    int solarArrays = 0;
    int storages = 0;
    int signBoards = 0;

    for (const StructureRecord& s : structures) {
        if (filterParcelId != 0 && s.parcelId != filterParcelId) continue;
        ++total;
        switch (s.prefabId) {
            case kPrefabHabitatPod: ++habitats; break;
            case kPrefabWatchTower: ++watchtowers; break;
            case kPrefabLandingPad: ++landingPads; break;
            case kPrefabBeaconPylon: ++beaconPylons; break;
            case kPrefabSignBoard: ++signBoards; break;
            case kPrefabSolarArray: ++solarArrays; break;
            case kPrefabStorageCrate: ++storages; break;
            default: break;
        }
    }
    return capabilitiesFromCounts(total, habitats, watchtowers, landingPads, beaconPylons,
                                  solarArrays, storages, signBoards);
}

OutpostCapabilities combineOutpostCapabilities(const OutpostCapabilities& a, const OutpostCapabilities& b) {
    return capabilitiesFromCounts(a.totalStructures + b.totalStructures,
                                  a.habitatCount + b.habitatCount,
                                  a.watchtowerCount + b.watchtowerCount,
                                  a.landingPadCount + b.landingPadCount,
                                  a.beaconPylonCount + b.beaconPylonCount,
                                  a.solarArrayCount + b.solarArrayCount,
                                  a.storageCount + b.storageCount,
                                  a.signBoardCount + b.signBoardCount);
}

bool canLandingPadRefuel(const OutpostCapabilities& caps, double currentFuel, double maxFuel,
                         double nowSec, double lastRefuelSec, double cooldownSec) {
    if (!caps.hasLandingPad) return false;
    if (maxFuel <= 0.0) return false;
    if (currentFuel >= maxFuel * kLandingPadRefuelThreshold) return false;
    if (cooldownSec > 0.0 && (nowSec - lastRefuelSec) < cooldownSec) return false;
    return true;
}

bool isVisitorOutpost(const ParcelRecord& parcel, PlayerId localPlayerId, bool online) {
    if (!online) return false;
    if (parcel.ownerId == 0 || localPlayerId == 0) return false;
    return parcel.ownerId != localPlayerId;
}

bool canVisitorLandingPadRefuel(const ParcelRecord& parcel, const OutpostCapabilities& caps,
                                PlayerId localPlayerId, bool online,
                                double currentFuel, double maxFuel,
                                double nowSec, double lastRefuelSec, double cooldownSec) {
    if (!isVisitorOutpost(parcel, localPlayerId, online)) return false;
    if (parcel.accessPolicy == uint8_t(ParcelAccessPolicy::Private)) return false;
    return canLandingPadRefuel(caps, currentFuel, maxFuel, nowSec, lastRefuelSec, cooldownSec);
}

int64_t applyBeaconBuyDiscount(int64_t baseBuyPrice, double beaconTradeBonus) {
    if (baseBuyPrice <= 1) return std::max<int64_t>(1, baseBuyPrice);
    const double bonus = std::clamp(beaconTradeBonus, 0.0, kBeaconTradeBonusCap);
    return std::max<int64_t>(1, int64_t(std::llround(double(baseBuyPrice) * (1.0 - bonus))));
}

int64_t applyBeaconSellBonus(int64_t baseSellPrice, double beaconTradeBonus) {
    if (baseSellPrice <= 0) return 0;
    const double bonus = std::clamp(beaconTradeBonus, 0.0, kBeaconTradeBonusCap);
    return std::max<int64_t>(1, int64_t(std::llround(double(baseSellPrice) * (1.0 + bonus))));
}

OutpostYieldSnapshot computeOutpostYield(const OutpostCapabilities& caps, double elapsedSec) {
    OutpostYieldSnapshot snap;
    if (caps.habitatCount <= 0 || elapsedSec <= 0.0 || !std::isfinite(elapsedSec)) return snap;

    snap.elapsedSec = elapsedSec;
    const double minutes = elapsedSec / 60.0;
    const double rawCredits = caps.creditsPerMin * minutes;
    const double rawMaterials = caps.materialsPerMin * minutes;

    const int64_t uncappedCredits = int64_t(std::floor(rawCredits + 1e-9));
    snap.credits = std::min<int64_t>(caps.creditStorageCap, std::max<int64_t>(0, uncappedCredits));
    snap.materials = std::min(caps.materialStorageCap, std::max(0.0, rawMaterials));
    snap.capped = (caps.creditStorageCap > 0 && rawCredits >= double(caps.creditStorageCap) - 1e-9) ||
                  (caps.materialStorageCap > 0.0 && rawMaterials >= caps.materialStorageCap - 1e-9);
    return snap;
}

OutpostYieldSnapshot OutpostYieldAccumulator::preview(const OutpostCapabilities& caps, uint64_t nowEpoch) const {
    if (lastCollectEpoch == 0 || nowEpoch <= lastCollectEpoch) return {};
    return computeOutpostYield(caps, double(nowEpoch - lastCollectEpoch));
}

OutpostYieldSnapshot OutpostYieldAccumulator::collect(const OutpostCapabilities& caps, uint64_t nowEpoch) {
    if (lastCollectEpoch == 0) {
        lastCollectEpoch = nowEpoch;
        return {};
    }
    const OutpostYieldSnapshot snap = preview(caps, nowEpoch);
    if (snap.credits > 0 || snap.materials >= 0.01) {
        lastCollectEpoch = nowEpoch;
    }
    return snap;
}

void OutpostYieldAccumulator::reset(uint64_t nowEpoch) {
    lastCollectEpoch = nowEpoch;
}

}  // namespace wx::build
