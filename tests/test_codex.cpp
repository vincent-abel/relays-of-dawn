// Unit tests for Persistent Explorer's Codex & Personal Galactic Records (world/codex.h)
// and backwards-compatible progress.txt persistence (game/progress.h).
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <limits>
#include <string>
#include <vector>

#include "core/paths.h"
#include "game/progress.h"
#include "test_dirs.h"
#include "world/codex.h"
#include "world/reputation.h"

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

void testFirstDiscoveryAndIdempotency() {
    CodexState cx;
    CHECK(cx.discoveredCount() == 0);
    CHECK(cx.totalEntries() == kCodexTotalEntries);
    CHECK(cx.totalEntries() == 31);
    CHECK(cx.completionPct() == 0);

    // Biomes: all 8 PlanetType values.
    const PlanetType allBiomes[] = {
        PlanetType::Lava,     PlanetType::Barren, PlanetType::Desert,   PlanetType::Terran,
        PlanetType::Ocean,    PlanetType::Ice,    PlanetType::GasGiant, PlanetType::IceGiant,
    };
    int expectedCount = 0;
    for (PlanetType t : allBiomes) {
        const CodexAward first = cx.recordBiome(t);
        CHECK(first.isNew);
        CHECK(!first.title.empty());
        CHECK(first.credits == kCodexDiscoveryCredits);
        CHECK(first.xp == kCodexDiscoveryXp);
        ++expectedCount;
        CHECK(cx.discoveredCount() == expectedCount);

        const CodexAward dup = cx.recordBiome(t);
        CHECK(!dup.isNew);
        CHECK(dup.credits == 0);
        CHECK(dup.xp == 0);
        CHECK(cx.discoveredCount() == expectedCount);
    }
    CHECK(cx.discoveredCount(CodexEntryKind::Biome) == kCodexBiomeCount);

    // Eras: CivilizationEra::None must be ignored; the 4 real eras award once each.
    const CodexAward noneEra = cx.recordEra(CivilizationEra::None);
    CHECK(!noneEra.isNew);
    CHECK(noneEra.credits == 0);
    CHECK(noneEra.xp == 0);

    const CivilizationEra allEras[] = {
        CivilizationEra::Prehistoric,
        CivilizationEra::Medieval,
        CivilizationEra::Industrial,
        CivilizationEra::SciFi,
    };
    for (CivilizationEra e : allEras) {
        const CodexAward first = cx.recordEra(e);
        CHECK(first.isNew);
        CHECK(first.credits == 75);
        CHECK(first.xp == 40);
        ++expectedCount;
        CHECK(cx.discoveredCount() == expectedCount);

        const CodexAward dup = cx.recordEra(e);
        CHECK(!dup.isNew);
        CHECK(dup.credits == 0);
        CHECK(dup.xp == 0);
    }
    CHECK(cx.discoveredCount(CodexEntryKind::Era) == kCodexEraCount);

    // Star Classes: all 13 StarClass values.
    const StarClass allStars[] = {
        StarClass::M,          StarClass::K,              StarClass::G,          StarClass::F,
        StarClass::A,          StarClass::B,              StarClass::O,          StarClass::KGiant,
        StarClass::MGiant,     StarClass::RedSupergiant,  StarClass::BlueSupergiant,
        StarClass::WhiteDwarf, StarClass::BlackHole,
    };
    for (StarClass s : allStars) {
        const CodexAward first = cx.recordStarClass(s);
        CHECK(first.isNew);
        CHECK(first.credits == 75);
        CHECK(first.xp == 40);
        ++expectedCount;
        CHECK(cx.discoveredCount() == expectedCount);

        const CodexAward dup = cx.recordStarClass(s);
        CHECK(!dup.isNew);
        CHECK(dup.credits == 0);
        CHECK(dup.xp == 0);
    }
    CHECK(cx.discoveredCount(CodexEntryKind::StarClass) == kCodexStarClassCount);

    // Phenomena: all 6 CodexPhenomenon values.
    const CodexPhenomenon allPhenomena[] = {
        CodexPhenomenon::RingedGiant,
        CodexPhenomenon::PolarAurora,
        CodexPhenomenon::OrbitalWormhole,
        CodexPhenomenon::DawnRelay,
        CodexPhenomenon::AncientRuin,
        CodexPhenomenon::LivingMetropolis,
    };
    for (CodexPhenomenon p : allPhenomena) {
        const CodexAward first = cx.recordPhenomenon(p);
        CHECK(first.isNew);
        CHECK(first.credits == 75);
        CHECK(first.xp == 40);
        ++expectedCount;
        CHECK(cx.discoveredCount() == expectedCount);

        const CodexAward dup = cx.recordPhenomenon(p);
        CHECK(!dup.isNew);
        CHECK(dup.credits == 0);
        CHECK(dup.xp == 0);
    }
    CHECK(cx.discoveredCount(CodexEntryKind::Phenomenon) == kCodexPhenomenonCount);

    CHECK(cx.discoveredCount() == cx.totalEntries());
    CHECK(cx.completionPct() == 100);
}

void testCompletionMathAndListEntries() {
    CodexState cx;
    const std::vector<CodexEntryRow> emptyRows = cx.listEntries();
    CHECK(int(emptyRows.size()) == cx.totalEntries());
    for (const CodexEntryRow& row : emptyRows) {
        CHECK(!row.discovered);
        CHECK(!row.title.empty());
    }

    cx.recordBiome(PlanetType::Terran);
    cx.recordEra(CivilizationEra::SciFi);
    cx.recordStarClass(StarClass::BlackHole);
    cx.recordPhenomenon(CodexPhenomenon::PolarAurora);

    CHECK(cx.discoveredCount() == 4);
    CHECK(cx.completionPct() == (4 * 100) / cx.totalEntries());

    const std::vector<CodexEntryRow> rows = cx.listEntries();
    int discoveredInRows = 0;
    for (const CodexEntryRow& row : rows) {
        if (row.discovered) ++discoveredInRows;
    }
    CHECK(discoveredInRows == 4);
}

void testPersonalRecordsAndSanitization() {
    CodexState cx;
    cx.recordSystemVisit(0.0);
    CHECK(cx.systemsVisited == 1u);
    CHECK(std::fabs(cx.totalLightYears - 0.0) < 1e-9);
    CHECK(std::fabs(cx.farthestJumpLy - 0.0) < 1e-9);

    cx.recordSystemVisit(42.5);
    cx.recordSystemVisit(120.25);
    cx.recordSystemVisit(15.0);
    cx.recordSystemVisit(-10.0);  // negative jump distance ignored for totals/max
    cx.recordSystemVisit(std::numeric_limits<double>::quiet_NaN());
    CHECK(cx.systemsVisited == 6u);
    CHECK(std::fabs(cx.totalLightYears - (42.5 + 120.25 + 15.0)) < 1e-9);
    CHECK(std::fabs(cx.farthestJumpLy - 120.25) < 1e-9);

    cx.recordPlanetLanding();
    cx.recordPlanetLanding();
    CHECK(cx.planetsLanded == 2u);

    cx.recordTradeProfit(-500);
    CHECK(cx.largestTradeProfit == 0);
    cx.recordTradeProfit(1250);
    CHECK(cx.largestTradeProfit == 1250);
    cx.recordTradeProfit(900);
    CHECK(cx.largestTradeProfit == 1250);
    cx.recordTradeProfit(4800);
    CHECK(cx.largestTradeProfit == 4800);

    // Sanitization clamps unknown mask bits and invalid numeric fields.
    CodexState dirty;
    dirty.biomesMask = 0xFFFFFFFFu;
    dirty.erasMask = 0xFFFFFFFFu;
    dirty.starClassesMask = 0xFFFFFFFFu;
    dirty.phenomenaMask = 0xFFFFFFFFu;
    dirty.totalLightYears = -5.0;
    dirty.farthestJumpLy = 30.0;
    dirty.largestTradeProfit = -42;

    const CodexState clean = saneCodexState(dirty);
    CHECK(clean.biomesMask == kAllBiomesMask);
    CHECK(clean.erasMask == kAllErasMask);
    CHECK(clean.starClassesMask == kAllStarClassesMask);
    CHECK(clean.phenomenaMask == kAllPhenomenaMask);
    CHECK(std::fabs(clean.farthestJumpLy - 30.0) < 1e-9);
    CHECK(std::fabs(clean.totalLightYears - 30.0) < 1e-9);
    CHECK(clean.largestTradeProfit == 0);
}

void testReputationXpIntegration() {
    ExplorerStats stats;
    const ReputationAward a1 = awardCodexDiscovery(stats, kCodexDiscoveryXp);
    CHECK(a1.xpDelta == 40);
    CHECK(a1.creditBounty == 0);
    CHECK(stats.xp == 40);
    CHECK(!a1.rankedUp);

    // Enough Codex XP crosses the Scout threshold (250 XP).
    stats.xp = 230;
    const ReputationAward a2 = awardCodexDiscovery(stats, kCodexDiscoveryXp);
    CHECK(stats.xp == 270);
    CHECK(a2.rankedUp);
    CHECK(a2.oldRank == 0);
    CHECK(a2.newRank == 1);
}

void testProgressPersistenceAndBackwardsCompatibility() {
    const std::filesystem::path dir = testDirectory("codex_test");
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir, ec);

    // 1. Save/load round-trip with populated codex masks & records.
    const std::string path = utf8Path(dir / "progress.txt");
    const uint64_t seed = 0xC0DE7777ull;
    const PlanetKey hub{{0, 0, 0}, StarId{CellKey{0, 0, 0, 0}, 0}, 0};

    {
        Progress p;
        p.useFile(path);
        p.follow(seed, hub);
        CodexState& cx = p.here().codex;
        cx.recordBiome(PlanetType::Terran);
        cx.recordBiome(PlanetType::Lava);
        cx.recordEra(CivilizationEra::Medieval);
        cx.recordStarClass(StarClass::G);
        cx.recordStarClass(StarClass::BlackHole);
        cx.recordPhenomenon(CodexPhenomenon::RingedGiant);
        cx.recordPhenomenon(CodexPhenomenon::DawnRelay);
        cx.recordSystemVisit(88.5);
        cx.recordSystemVisit(210.25);
        cx.recordPlanetLanding();
        cx.recordPlanetLanding();
        cx.recordPlanetLanding();
        cx.recordTradeProfit(3450);
        p.touch();
        std::string err;
        CHECK(p.save(err, 1700000000ull));
        CHECK(err.empty());
    }

    {
        Progress loaded;
        loaded.useFile(path);
        loaded.follow(seed, hub);
        const CodexState& cx = loaded.here().codex;
        CHECK(cx.discoveredCount() == 7);
        CHECK(cx.discoveredCount(CodexEntryKind::Biome) == 2);
        CHECK(cx.discoveredCount(CodexEntryKind::Era) == 1);
        CHECK(cx.discoveredCount(CodexEntryKind::StarClass) == 2);
        CHECK(cx.discoveredCount(CodexEntryKind::Phenomenon) == 2);
        CHECK(cx.systemsVisited == 2u);
        CHECK(cx.planetsLanded == 3u);
        CHECK(std::fabs(cx.totalLightYears - 298.75) < 1e-6);
        CHECK(std::fabs(cx.farthestJumpLy - 210.25) < 1e-6);
        CHECK(cx.largestTradeProfit == 3450);

        // Repeat discovery after reload is still idempotent.
        CHECK(!loaded.here().codex.recordBiome(PlanetType::Terran).isNew);
        CHECK(!loaded.here().codex.recordStarClass(StarClass::BlackHole).isNew);
    }

    // 2. Backwards compatibility: old progress.txt with no codex keys loads cleanly with zeros.
    const std::string legacyPath = utf8Path(dir / "legacy_progress.txt");
    {
        std::ofstream out(fsPath(legacyPath), std::ios::trunc);
        out << "relays-of-dawn progress 1\n";
        out << "universe " << seed << "\n";
        out << "hold 75.5 2 40\n";
        out << "credits 1200\n";
        out << "milestones 3\n";
    }
    {
        Progress legacy;
        legacy.useFile(legacyPath);
        legacy.follow(seed, hub);
        CHECK(legacy.here().credits == 1200);
        CHECK(legacy.here().milestones.completedMask == 3u);
        const CodexState& cx = legacy.here().codex;
        CHECK(cx.biomesMask == 0u);
        CHECK(cx.erasMask == 0u);
        CHECK(cx.starClassesMask == 0u);
        CHECK(cx.phenomenaMask == 0u);
        CHECK(cx.systemsVisited == 0u);
        CHECK(cx.planetsLanded == 0u);
        CHECK(std::fabs(cx.totalLightYears) < 1e-9);
        CHECK(std::fabs(cx.farthestJumpLy) < 1e-9);
        CHECK(cx.largestTradeProfit == 0);
        CHECK(cx.discoveredCount() == 0);
        CHECK(cx.completionPct() == 0);
    }

    std::filesystem::remove_all(dir, ec);
}

}  // namespace

int main() {
    testFirstDiscoveryAndIdempotency();
    testCompletionMathAndListEntries();
    testPersonalRecordsAndSanitization();
    testReputationXpIntegration();
    testProgressPersistenceAndBackwardsCompatibility();
    if (failures == 0) {
        std::printf("ALL CODEX TESTS PASSED\n");
        return 0;
    }
    std::printf("%d CODEX TEST(S) FAILED\n", failures);
    return 1;
}
