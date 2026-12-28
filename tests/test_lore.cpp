// Unit tests for Ancient Ruins Lore Tablets & Decodable Dawn Chronicles (world/lore.h)
// and backwards-compatible progress.txt persistence (game/progress.h).
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <set>
#include <string>

#include "core/paths.h"
#include "game/progress.h"
#include "test_dirs.h"
#include "world/lore.h"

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

bool isPrintableAscii(const char* s) {
    if (!s || s[0] == '\0') return false;
    for (const unsigned char* p = reinterpret_cast<const unsigned char*>(s); *p != '\0'; ++p) {
        if (*p < 32u || *p > 126u) return false;
    }
    return true;
}

void testAllTabletsValidAndUnique() {
    CHECK(kLoreTabletCount == 12);
    CHECK(kAllLoreTabletsMask == 0xFFFu);
    CHECK(kLoreDecodeCredits == 150);
    CHECK(kLoreDecodeXp == 80);

    std::set<std::string> codes;
    std::set<std::string> titles;
    for (int i = 0; i < kLoreTabletCount; ++i) {
        const LoreTablet* t = loreTablet(uint8_t(i));
        CHECK(t != nullptr);
        if (!t) continue;
        CHECK(t->id == uint8_t(i));
        CHECK(isPrintableAscii(t->code));
        CHECK(isPrintableAscii(t->title));
        CHECK(isPrintableAscii(t->glyphs));
        CHECK(isPrintableAscii(t->excerpt));
        CHECK(std::strlen(t->excerpt) >= 40);
        CHECK(codes.insert(t->code).second);
        CHECK(titles.insert(t->title).second);
    }

    CHECK(loreTablet(uint8_t(kLoreTabletCount)) == nullptr);
    CHECK(loreTablet(255) == nullptr);
}

void testDeterministicPlanetMapping() {
    bool seen[kLoreTabletCount] = {};
    for (uint64_t seed = 1; seed <= 250; ++seed) {
        const uint64_t planetSeed = seed * 0x9E3779B97F4A7C15ull + 17ull;
        const uint8_t a = loreTabletForPlanet(planetSeed);
        const uint8_t b = loreTabletForPlanet(planetSeed);
        CHECK(a == b);
        CHECK(a < uint8_t(kLoreTabletCount));
        seen[a] = true;
    }
    for (int i = 0; i < kLoreTabletCount; ++i) {
        CHECK(seen[i]);
    }
}

void testDecodeRewardsIdempotencyAndBounds() {
    LoreState state;
    CHECK(state.decodedMask == 0u);
    CHECK(decodedCount(state) == 0);

    for (int i = 0; i < kLoreTabletCount; ++i) {
        CHECK(!isDecoded(state, uint8_t(i)));

        const LoreDecodeResult first = decodeLoreTablet(state, uint8_t(i));
        CHECK(first.isNew);
        CHECK(first.tablet != nullptr);
        CHECK(first.tablet && first.tablet->id == uint8_t(i));
        CHECK(first.credits == kLoreDecodeCredits);
        CHECK(first.xp == kLoreDecodeXp);
        CHECK(isDecoded(state, uint8_t(i)));
        CHECK(decodedCount(state) == i + 1);

        const LoreDecodeResult repeat = decodeLoreTablet(state, uint8_t(i));
        CHECK(!repeat.isNew);
        CHECK(repeat.tablet == first.tablet);
        CHECK(repeat.credits == 0);
        CHECK(repeat.xp == 0);
        CHECK(decodedCount(state) == i + 1);
    }

    CHECK(state.decodedMask == kAllLoreTabletsMask);
    CHECK(decodedCount(state) == kLoreTabletCount);

    // Out-of-bounds decode must not mutate state or return a tablet.
    const uint32_t before = state.decodedMask;
    const LoreDecodeResult oob1 = decodeLoreTablet(state, uint8_t(kLoreTabletCount));
    CHECK(!oob1.isNew);
    CHECK(oob1.tablet == nullptr);
    CHECK(oob1.credits == 0);
    CHECK(oob1.xp == 0);
    CHECK(state.decodedMask == before);

    const LoreDecodeResult oob2 = decodeLoreTablet(state, 255);
    CHECK(!oob2.isNew);
    CHECK(oob2.tablet == nullptr);
    CHECK(state.decodedMask == before);

    // Bitmask bounds sanitization.
    CHECK(saneLoreMask(0xFFFFFFFFu) == kAllLoreTabletsMask);
    LoreState dirty{0xFFFFFFFFu};
    CHECK(decodedCount(dirty) == kLoreTabletCount);
    CHECK(!isDecoded(dirty, uint8_t(kLoreTabletCount)));
    CHECK(!isDecoded(dirty, 31));
}

void testProgressPersistenceRoundTripAndBackwardsCompat() {
    const std::filesystem::path dir = testDirectory("lore_test");
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir, ec);

    const std::string path = utf8Path(dir / "progress.txt");
    const uint64_t seed = 0xD0A7102Eull;
    const PlanetKey hub{{0, 0, 0}, StarId{CellKey{0, 0, 0, 0}, 0}, 0};

    // 1. Save/load round-trip with several decoded tablets.
    {
        Progress p;
        p.useFile(path);
        p.follow(seed, hub);
        CHECK(decodeLoreTablet(p.here().lore, 0).isNew);
        CHECK(decodeLoreTablet(p.here().lore, 3).isNew);
        CHECK(decodeLoreTablet(p.here().lore, 7).isNew);
        CHECK(decodeLoreTablet(p.here().lore, 11).isNew);
        p.touch();
        std::string err;
        CHECK(p.save(err, 1700000100ull));
        CHECK(err.empty());
    }

    {
        Progress loaded;
        loaded.useFile(path);
        loaded.follow(seed, hub);
        const LoreState& ls = loaded.here().lore;
        CHECK(decodedCount(ls) == 4);
        CHECK(isDecoded(ls, 0));
        CHECK(!isDecoded(ls, 1));
        CHECK(isDecoded(ls, 3));
        CHECK(isDecoded(ls, 7));
        CHECK(isDecoded(ls, 11));

        // Repeat decode after reload remains idempotent.
        CHECK(!decodeLoreTablet(loaded.here().lore, 3).isNew);
        CHECK(decodeLoreTablet(loaded.here().lore, 5).isNew);
        CHECK(decodedCount(loaded.here().lore) == 5);
    }

    // 2. Backwards compatibility: legacy progress.txt with no lore_mask defaults to 0.
    const std::string legacyPath = utf8Path(dir / "legacy_progress.txt");
    {
        std::ofstream out(fsPath(legacyPath), std::ios::trunc);
        out << "relays-of-dawn progress 1\n";
        out << "universe " << seed << "\n";
        out << "hold 80 1 25\n";
        out << "credits 900\n";
    }
    {
        Progress legacy;
        legacy.useFile(legacyPath);
        legacy.follow(seed, hub);
        CHECK(legacy.here().credits == 900);
        CHECK(legacy.here().lore.decodedMask == 0u);
        CHECK(decodedCount(legacy.here().lore) == 0);
    }

    // 3. Unknown high bits in lore_mask are sanitized on read.
    const std::string dirtyPath = utf8Path(dir / "dirty_progress.txt");
    {
        std::ofstream out(fsPath(dirtyPath), std::ios::trunc);
        out << "relays-of-dawn progress 1\n";
        out << "universe " << seed << "\n";
        out << "lore_mask 4294967295\n";
    }
    {
        Progress dirty;
        dirty.useFile(dirtyPath);
        dirty.follow(seed, hub);
        CHECK(dirty.here().lore.decodedMask == kAllLoreTabletsMask);
        CHECK(decodedCount(dirty.here().lore) == kLoreTabletCount);
    }

    std::filesystem::remove_all(dir, ec);
}

}  // namespace

int main() {
    testAllTabletsValidAndUnique();
    testDeterministicPlanetMapping();
    testDecodeRewardsIdempotencyAndBounds();
    testProgressPersistenceRoundTripAndBackwardsCompat();
    if (failures == 0) {
        std::printf("ALL LORE TESTS PASSED\n");
        return 0;
    }
    std::printf("%d LORE TEST(S) FAILED\n", failures);
    return 1;
}
