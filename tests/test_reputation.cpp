// Unit tests for Explorer Reputation & Ranks, "Reignite the Network" bounties,
// rank perks, and backwards-compatible Progress persistence (world/reputation.h).
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>

#include "core/paths.h"
#include "game/progress.h"
#include "scan/probes.h"
#include "test_dirs.h"
#include "world/reputation.h"

using namespace wx;

static int failures = 0;
#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);          \
            ++failures;                                                          \
        }                                                                        \
    } while (0)

namespace {

void testRankThresholdsAndProgress() {
    static constexpr const char* kExpectedNames[kExplorerRankCount] = {
        "Drifter",
        "Scout",
        "Pathfinder",
        "Cartographer",
        "Relay Warden",
        "Dawn Architect",
    };
    static constexpr int kExpectedXp[kExplorerRankCount] = {0, 250, 800, 2000, 4500, 9000};

    // Negative XP clamps safely to rank 0.
    const ExplorerRankInfo neg = rankForXp(-50);
    CHECK(neg.index == 0);
    CHECK(std::strcmp(neg.name, "Drifter") == 0);
    CHECK(neg.progress == 0.0f);
    CHECK(!neg.isMaxRank);

    for (int i = 0; i < kExplorerRankCount; ++i) {
        const ExplorerRankInfo at = rankForXp(kExpectedXp[i]);
        CHECK(at.index == i);
        CHECK(std::strcmp(at.name, kExpectedNames[i]) == 0);
        CHECK(at.minXp == kExpectedXp[i]);
        CHECK(rankThresholdXp(i) == kExpectedXp[i]);
        CHECK(std::strcmp(rankName(i), kExpectedNames[i]) == 0);

        if (i > 0) {
            const ExplorerRankInfo justBelow = rankForXp(kExpectedXp[i] - 1);
            CHECK(justBelow.index == i - 1);
            CHECK(justBelow.progress > 0.9f && justBelow.progress < 1.0f);
        }
        if (i + 1 < kExplorerRankCount) {
            CHECK(!at.isMaxRank);
            CHECK(at.nextRankXp == kExpectedXp[i + 1]);
            CHECK(std::fabs(at.progress - 0.0f) < 1e-6f);
            const int midXp = (kExpectedXp[i] + kExpectedXp[i + 1]) / 2;
            const ExplorerRankInfo mid = rankForXp(midXp);
            CHECK(mid.index == i);
            CHECK(std::fabs(mid.progress - 0.5f) < 0.02f);
        } else {
            CHECK(at.isMaxRank);
            CHECK(at.progress == 1.0f);
        }
    }

    // Well beyond max rank stays capped at max rank.
    const ExplorerRankInfo beyond = rankForXp(50000);
    CHECK(beyond.index == kExplorerRankCount - 1);
    CHECK(std::strcmp(beyond.name, "Dawn Architect") == 0);
    CHECK(beyond.isMaxRank);
    CHECK(beyond.progress == 1.0f);
}

void testPerksMonotonicity() {
    CHECK(std::fabs(contractPayoutMultiplier(0) - 1.00) < 1e-9);
    CHECK(std::fabs(jumpFuelDiscount(0) - 0.00) < 1e-9);
    CHECK(std::fabs(probeSignalBonus(0) - 1.00) < 1e-9);

    for (int r = 1; r < kExplorerRankCount; ++r) {
        CHECK(contractPayoutMultiplier(r) > contractPayoutMultiplier(r - 1));
        CHECK(jumpFuelDiscount(r) > jumpFuelDiscount(r - 1));
        CHECK(probeSignalBonus(r) > probeSignalBonus(r - 1));
    }

    const int maxR = kExplorerRankCount - 1;
    CHECK(std::fabs(contractPayoutMultiplier(maxR) - 1.35) < 1e-9);
    CHECK(std::fabs(jumpFuelDiscount(maxR) - 0.25) < 1e-9);
    CHECK(std::fabs(probeSignalBonus(maxR) - 1.25) < 1e-9);

    // Out-of-range ranks clamp safely.
    CHECK(std::fabs(contractPayoutMultiplier(-3) - contractPayoutMultiplier(0)) < 1e-9);
    CHECK(std::fabs(contractPayoutMultiplier(99) - contractPayoutMultiplier(maxR)) < 1e-9);
    CHECK(std::fabs(jumpFuelDiscount(-1) - 0.0) < 1e-9);
    CHECK(std::fabs(jumpFuelDiscount(99) - 0.25) < 1e-9);
    CHECK(std::fabs(probeSignalBonus(-1) - 1.0) < 1e-9);
    CHECK(std::fabs(probeSignalBonus(99) - 1.25) < 1e-9);
}

void testRelayBountiesAndRankUps() {
    ExplorerStats stats;

    // First relighter earns 300 XP and 750 cr -> crosses 250 XP -> ranks up from Drifter to Scout!
    const ReputationAward first = awardRelayReignite(stats, true);
    CHECK(first.xpDelta == kRelayReigniteBaseXp + kRelayReigniteFirstBonusXp);
    CHECK(first.creditBounty == kRelayReigniteBaseCredits + kRelayReigniteFirstBonusCredits);
    CHECK(first.rankedUp);
    CHECK(first.oldRank == 0);
    CHECK(first.newRank == 1);
    CHECK(std::strcmp(first.newRankName, "Scout") == 0);
    CHECK(stats.xp == 300);
    CHECK(stats.relaysReignited == 1);

    // Repeat/assist relighter earns 180 XP and 450 cr -> 480 XP total (still Scout, no rank-up).
    const ReputationAward repeat = awardRelayReignite(stats, false);
    CHECK(repeat.xpDelta == kRelayReigniteBaseXp);
    CHECK(repeat.creditBounty == kRelayReigniteBaseCredits);
    CHECK(!repeat.rankedUp);
    CHECK(repeat.oldRank == 1);
    CHECK(repeat.newRank == 1);
    CHECK(stats.xp == 480);
    CHECK(stats.relaysReignited == 2);

    // Another first-relighter (+300 -> 780 XP, still Scout).
    const ReputationAward r3 = awardRelayReignite(stats, true);
    CHECK(!r3.rankedUp);
    CHECK(stats.xp == 780);

    // Discovery (+75 -> 855 XP) crosses 800 XP -> ranks up to Pathfinder!
    const ReputationAward disc = awardDiscovery(stats, false);
    CHECK(disc.xpDelta == kDiscoveryBaseXp);
    CHECK(disc.creditBounty == 0);
    CHECK(disc.rankedUp);
    CHECK(disc.oldRank == 1);
    CHECK(disc.newRank == 2);
    CHECK(std::strcmp(disc.newRankName, "Pathfinder") == 0);
    CHECK(stats.worldsDiscovered == 1);

    // Pinpoint discovery awards bonus XP.
    const ReputationAward pin = awardDiscovery(stats, true);
    CHECK(pin.xpDelta == kDiscoveryBaseXp + kDiscoveryPinpointBonusXp);
    CHECK(stats.worldsDiscovered == 2);

    // Contract, outpost, and trade awards increment counters and XP.
    const ReputationAward con = awardContractComplete(stats);
    CHECK(con.xpDelta == kContractCompleteXp);
    CHECK(stats.contractsCompleted == 1);

    const ReputationAward out = awardOutpostFounded(stats);
    CHECK(out.xpDelta == kOutpostFoundedXp);
    CHECK(stats.outpostsFounded == 1);

    const ReputationAward tradeProfit = awardTradeSale(stats, 500);
    CHECK(tradeProfit.xpDelta >= kTradeSaleMinXp && tradeProfit.xpDelta <= kTradeSaleMaxXp);
    CHECK(stats.tradeRoutesCompleted == 1);

    const ReputationAward tradeLoss = awardTradeSale(stats, -100);
    CHECK(tradeLoss.xpDelta == kTradeSaleLossXp);
    CHECK(stats.tradeRoutesCompleted == 1);
}

void testProbeSignalBonusEffect() {
    Signature sig;
    sig.pos = {10.0, 0.0, 0.0};
    sig.strength = 0.5f;
    sig.signal.signatureRadius = 0.5f;

    ProbeFormation f;
    f.kind = Formation::Pinpoint8;
    f.centre = {10.0, 0.0, 0.0};
    f.step = 0;  // widest radius so effRadius < radius

    const int lockRank0 = scanLock(f, ScanScale::Galactic, sig, nullptr, probeSignalBonus(0));
    const int lockRank5 = scanLock(f, ScanScale::Galactic, sig, nullptr, probeSignalBonus(kExplorerRankCount - 1));
    CHECK(lockRank0 > 0);
    CHECK(lockRank5 > lockRank0);
}

void testProgressPersistenceAndBackwardsCompat() {
    const std::filesystem::path dirPath = testDirectory("wx_test_reputation");
    std::error_code ec;
    std::filesystem::remove_all(dirPath, ec);
    std::filesystem::create_directories(dirPath, ec);
    const std::string dir = dirPath.string();
    const std::string path = dir + "/progress.txt";
    const PlanetKey hub{{0, 0, 0}, {{1, 0, 0, 0}, 0}, 2};

    // 1. Round-trip save & load of ExplorerStats.
    {
        Progress p;
        p.useFile(path);
        p.follow(4242, hub);
        ExplorerStats& st = p.here().reputation;
        st.xp = 2345;
        st.relaysReignited = 7;
        st.worldsDiscovered = 19;
        st.outpostsFounded = 3;
        st.contractsCompleted = 11;
        st.tradeRoutesCompleted = 6;
        p.touch();
        std::string err;
        CHECK(p.save(err, 1000));
    }
    {
        Progress p;
        p.useFile(path);
        p.follow(4242, hub);
        const ExplorerStats& st = p.here().reputation;
        CHECK(st.xp == 2345);
        CHECK(st.relaysReignited == 7);
        CHECK(st.worldsDiscovered == 19);
        CHECK(st.outpostsFounded == 3);
        CHECK(st.contractsCompleted == 11);
        CHECK(st.tradeRoutesCompleted == 6);
        CHECK(rankForXp(st.xp).index == 3);  // Cartographer
    }

    // 2. Backwards compatibility: an older progress.txt with no reputation keys loads cleanly with 0s.
    const std::string legacyPath = dir + "/legacy_progress.txt";
    {
        std::ofstream out(fsPath(legacyPath), std::ios::trunc);
        out << "relays-of-dawn progress 1\n";
        out << "universe 777\n";
        out << "hold 85.5 2 40\n";
        out << "credits 1200\n";
    }
    {
        Progress p;
        p.useFile(legacyPath);
        p.follow(777, hub);
        CHECK(p.here().credits == 1200);
        CHECK(p.here().reputation.xp == 0);
        CHECK(p.here().reputation.relaysReignited == 0);
        CHECK(p.here().reputation.worldsDiscovered == 0);
        CHECK(p.here().reputation.outpostsFounded == 0);
        CHECK(p.here().reputation.contractsCompleted == 0);
        CHECK(p.here().reputation.tradeRoutesCompleted == 0);
        CHECK(rankForXp(p.here().reputation.xp).index == 0);
    }

    std::filesystem::remove_all(dirPath, ec);
}

}  // namespace

int main() {
    testRankThresholdsAndProgress();
    testPerksMonotonicity();
    testRelayBountiesAndRankUps();
    testProbeSignalBonusEffect();
    testProgressPersistenceAndBackwardsCompat();
    if (failures > 0) {
        std::printf("test_reputation: %d failure(s)\n", failures);
        return 1;
    }
    std::printf("test_reputation: OK\n");
    return 0;
}
