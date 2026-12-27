// Unit tests for 5-tier ship upgrades (incl. hyperdriveRange & probeStrength),
// guided core-loop milestones, and backwards-compatible progress persistence.
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "game/progress.h"
#include "scan/probes.h"
#include "test_dirs.h"
#include "world/contracts.h"
#include "world/milestones.h"

using namespace wx;

static int failures = 0;
#define CHECK(cond)                                                     \
    do {                                                                \
        if (!(cond)) {                                                  \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                 \
        }                                                               \
    } while (0)

namespace {

void testFiveTierUpgrades() {
    CHECK(ShipUpgrades::kMaxLevel == 5);

    ShipUpgrades base;
    CHECK(std::fabs(fuelEfficiencyMultiplier(base) - 1.0) < 1e-9);
    CHECK(std::fabs(maxMaterialsCapacity(base) - play::kMaterialsHeld) < 1e-9);
    CHECK(std::fabs(scanCooldownMultiplier(base) - 1.0) < 1e-9);
    CHECK(std::fabs(hyperdriveRangeMultiplier(base) - 1.0) < 1e-9);
    CHECK(std::fabs(hyperdriveChargeMultiplier(base) - 1.0) < 1e-9);
    CHECK(std::fabs(probeStrengthMultiplier(base) - 1.0) < 1e-9);

    // Monotonic cost progression across tiers 0..4, then -1 at max level (5).
    for (int64_t baseCost : {kFuelUpgradeBaseCost, kCargoUpgradeBaseCost, kScannerUpgradeBaseCost,
                             kHyperdriveUpgradeBaseCost, kProbeStrengthUpgradeBaseCost}) {
        int64_t prev = 0;
        for (int lv = 0; lv < ShipUpgrades::kMaxLevel; ++lv) {
            const int64_t cost = upgradeCost(lv, baseCost);
            CHECK(cost > prev);
            CHECK(cost == baseCost * int64_t(lv + 1) * int64_t(lv + 1));
            prev = cost;
        }
        CHECK(upgradeCost(ShipUpgrades::kMaxLevel, baseCost) == -1);
        CHECK(upgradeCost(ShipUpgrades::kMaxLevel + 1, baseCost) == -1);
        CHECK(upgradeCost(-1, baseCost) == -1);
    }

    // Per-tier scaling for hyperdriveRange & probeStrength up to tier 5.
    double prevRange = 0.0;
    double prevCharge = 2.0;
    double prevProbe = 0.0;
    for (int lv = 0; lv <= ShipUpgrades::kMaxLevel; ++lv) {
        ShipUpgrades u;
        u.fuelEfficiency = lv;
        u.cargoCapacity = lv;
        u.scannerSpeed = lv;
        u.hyperdriveRange = lv;
        u.probeStrength = lv;

        const double rangeM = hyperdriveRangeMultiplier(u);
        const double chargeM = hyperdriveChargeMultiplier(u);
        const double probeM = probeStrengthMultiplier(u);
        CHECK(rangeM > prevRange);
        CHECK(chargeM < prevCharge && chargeM > 0.0);
        CHECK(probeM > prevProbe);
        CHECK(fuelEfficiencyMultiplier(u) > 0.0);
        CHECK(scanCooldownMultiplier(u) > 0.0);

        prevRange = rangeM;
        prevCharge = chargeM;
        prevProbe = probeM;
    }

    // Exact tier 5 values.
    ShipUpgrades maxed{5, 5, 5, 5, 5};
    CHECK(std::fabs(fuelEfficiencyMultiplier(maxed) - 0.25) < 1e-9);
    CHECK(std::fabs(maxMaterialsCapacity(maxed) - (play::kMaterialsHeld + 250.0)) < 1e-9);
    CHECK(std::fabs(scanCooldownMultiplier(maxed) - 0.25) < 1e-9);
    CHECK(std::fabs(hyperdriveRangeMultiplier(maxed) - 2.0) < 1e-9);
    CHECK(std::fabs(hyperdriveChargeMultiplier(maxed) - 0.40) < 1e-9);
    CHECK(std::fabs(probeStrengthMultiplier(maxed) - 1.90) < 1e-9);

    // Clamping via saneUpgrades.
    const ShipUpgrades clamped = saneUpgrades({-2, 99, 6, -1, 10});
    CHECK(clamped.fuelEfficiency == 0);
    CHECK(clamped.cargoCapacity == 5);
    CHECK(clamped.scannerSpeed == 5);
    CHECK(clamped.hyperdriveRange == 0);
    CHECK(clamped.probeStrength == 5);

    // Probe strength upgrade measurably improves 3D triangulation lock percentage at wide radius.
    Signature sig;
    sig.key = PlanetKey{{0, 0, 0}, StarId{CellKey{1, 1, 0, 0}, 0}, 1};
    sig.category = SignatureCategory::World;
    sig.pos = dvec3(1.0, 0.0, 0.0);
    sig.signal.signatureRadius = 0.5f;
    sig.strength = 0.5f;
    ProbeFormation f{Formation::Pinpoint8, sig.pos, 1};  // wide radius where base lock < 100
    const int baseLock = scanLock(f, ScanScale::System, sig, nullptr, probeStrengthMultiplier(base));
    const int upgradedLock = scanLock(f, ScanScale::System, sig, nullptr, probeStrengthMultiplier(maxed));
    CHECK(baseLock > 0 && baseLock < 100);
    CHECK(upgradedLock > baseLock);
}

void testMilestonesCoreLoop() {
    MilestoneState st;
    CHECK(st.completedMask == 0u);
    CHECK(completedMilestoneCount(st) == 0);
    CHECK(!allMilestonesCompleted(st));

    // Verify metadata and rewards of all 5 milestones.
    const int64_t expectedRewards[kMilestoneCount] = {200, 250, 400, 500, 650};
    for (int i = 0; i < kMilestoneCount; ++i) {
        const MilestoneId id = MilestoneId(i);
        const MilestoneSpec& sp = milestoneSpec(id);
        CHECK(sp.id == id);
        CHECK(sp.title && sp.title[0] != '\0');
        CHECK(sp.objective && sp.objective[0] != '\0');
        CHECK(sp.rewardCredits == expectedRewards[i]);
        CHECK(!isMilestoneCompleted(st, id));
    }

    // Next uncompleted starts at FirstSignal.
    const MilestoneSpec* next = nextUncompletedMilestone(st);
    CHECK(next != nullptr && next->id == MilestoneId::FirstSignal);

    // Out-of-order completion: FrontierHauler completes before FirstSignal, nextUncompleted still points to FirstSignal.
    CHECK(completeMilestone(st, MilestoneId::FrontierHauler) == 250);
    CHECK(isMilestoneCompleted(st, MilestoneId::FrontierHauler));
    CHECK(completedMilestoneCount(st) == 1);
    // Idempotency: completing again awards 0 credits.
    CHECK(completeMilestone(st, MilestoneId::FrontierHauler) == 0);
    CHECK(completedMilestoneCount(st) == 1);
    next = nextUncompletedMilestone(st);
    CHECK(next != nullptr && next->id == MilestoneId::FirstSignal);

    // Complete FirstSignal -> next should skip FrontierHauler and advance to ReigniteTheDawn.
    CHECK(completeMilestone(st, MilestoneId::FirstSignal) == 200);
    CHECK(completeMilestone(st, MilestoneId::FirstSignal) == 0);
    next = nextUncompletedMilestone(st);
    CHECK(next != nullptr && next->id == MilestoneId::ReigniteTheDawn);

    // Complete remaining three milestones.
    CHECK(completeMilestone(st, MilestoneId::ReigniteTheDawn) == 400);
    next = nextUncompletedMilestone(st);
    CHECK(next != nullptr && next->id == MilestoneId::ClaimTheHorizon);

    CHECK(completeMilestone(st, MilestoneId::ClaimTheHorizon) == 500);
    next = nextUncompletedMilestone(st);
    CHECK(next != nullptr && next->id == MilestoneId::GalacticMerchant);

    CHECK(completeMilestone(st, MilestoneId::GalacticMerchant) == 650);
    CHECK(completeMilestone(st, MilestoneId::GalacticMerchant) == 0);
    CHECK(completedMilestoneCount(st) == kMilestoneCount);
    CHECK(allMilestonesCompleted(st));
    CHECK(st.completedMask == kAllMilestonesMask);
    CHECK(nextUncompletedMilestone(st) == nullptr);

    // Sanitizer strips stray high bits.
    CHECK(saneMilestonesMask(0xFFFFFFFFu) == kAllMilestonesMask);
}

void testBackwardsCompatiblePersistence() {
    const std::filesystem::path dir = testDirectory("milestones") / "save";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    const std::string path = utf8Path(dir / "progress.txt");
    const PlanetKey hub{{0, 0, 0}, StarId{CellKey{1, 0, 0, 0}, 0}, 2};

    // 1. Legacy save file (3 upgrade ints, no milestones line) loads cleanly with defaults.
    {
        std::ofstream out(dir / "progress.txt", std::ios::trunc);
        out << "relays-of-dawn progress 1\n";
        out << "universe 77\n";
        out << "hold 85 2 220\n";
        out << "credits 900\n";
        out << "upgrades 2 3 1\n";
    }
    {
        Progress p;
        p.useFile(path);
        p.follow(77, hub);
        CHECK(p.here().credits == 900);
        CHECK(p.here().upgrades.fuelEfficiency == 2);
        CHECK(p.here().upgrades.cargoCapacity == 3);
        CHECK(p.here().upgrades.scannerSpeed == 1);
        CHECK(p.here().upgrades.hyperdriveRange == 0);
        CHECK(p.here().upgrades.probeStrength == 0);
        CHECK(p.here().milestones.completedMask == 0u);
    }

    // 2. Full 5-tier upgrades + milestone bitmask + tier-5 materials capacity roundtrip.
    {
        Progress p;
        p.useFile(path);
        p.follow(77, hub);
        p.here().upgrades = {5, 5, 4, 5, 3};
        p.here().hold.materials = 430.0;  // valid with cargoCapacity == 5 (cap 450)
        completeMilestone(p.here().milestones, MilestoneId::FirstSignal);
        completeMilestone(p.here().milestones, MilestoneId::ReigniteTheDawn);
        completeMilestone(p.here().milestones, MilestoneId::GalacticMerchant);
        p.touch();
        std::string err;
        CHECK(p.save(err, 2000));
    }
    {
        Progress p;
        p.useFile(path);
        p.follow(77, hub);
        CHECK(p.here().upgrades.fuelEfficiency == 5);
        CHECK(p.here().upgrades.cargoCapacity == 5);
        CHECK(p.here().upgrades.scannerSpeed == 4);
        CHECK(p.here().upgrades.hyperdriveRange == 5);
        CHECK(p.here().upgrades.probeStrength == 3);
        CHECK(std::fabs(p.here().hold.materials - 430.0) < 1e-6);
        CHECK(isMilestoneCompleted(p.here().milestones, MilestoneId::FirstSignal));
        CHECK(!isMilestoneCompleted(p.here().milestones, MilestoneId::FrontierHauler));
        CHECK(isMilestoneCompleted(p.here().milestones, MilestoneId::ReigniteTheDawn));
        CHECK(!isMilestoneCompleted(p.here().milestones, MilestoneId::ClaimTheHorizon));
        CHECK(isMilestoneCompleted(p.here().milestones, MilestoneId::GalacticMerchant));
        CHECK(completedMilestoneCount(p.here().milestones) == 3);
    }

    std::filesystem::remove_all(dir);
}

}  // namespace

int main() {
    testFiveTierUpgrades();
    testMilestonesCoreLoop();
    testBackwardsCompatiblePersistence();
    if (failures == 0) std::printf("OK\n");
    return failures == 0 ? 0 : 1;
}
