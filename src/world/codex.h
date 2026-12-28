// Persistent Explorer's Codex & Personal Galactic Records.
// Pure core module with zero graphics or I/O dependencies.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "galaxy/galaxy.h"
#include "galaxy/system.h"
#include "planet/civilization.h"

namespace wx {

inline constexpr int64_t kCodexDiscoveryCredits = 75;
inline constexpr int kCodexDiscoveryXp = 40;

enum class CodexEntryKind : uint8_t {
    Biome = 0,
    Era,
    StarClass,
    Phenomenon,
};

enum class CodexPhenomenon : uint8_t {
    RingedGiant = 0,
    PolarAurora,
    OrbitalWormhole,
    DawnRelay,
    AncientRuin,
    LivingMetropolis,
};

inline constexpr int kCodexBiomeCount = 8;
inline constexpr int kCodexEraCount = 4;
inline constexpr int kCodexStarClassCount = 13;
inline constexpr int kCodexPhenomenonCount = 6;
inline constexpr int kCodexTotalEntries =
    kCodexBiomeCount + kCodexEraCount + kCodexStarClassCount + kCodexPhenomenonCount;

inline constexpr uint32_t kAllBiomesMask = (1u << kCodexBiomeCount) - 1u;
inline constexpr uint32_t kAllErasMask = (1u << kCodexEraCount) - 1u;
inline constexpr uint32_t kAllStarClassesMask = (1u << kCodexStarClassCount) - 1u;
inline constexpr uint32_t kAllPhenomenaMask = (1u << kCodexPhenomenonCount) - 1u;

struct CodexAward {
    bool isNew = false;
    CodexEntryKind kind = CodexEntryKind::Biome;   // which entry it is for: its kind, and its place among them
    int entry = 0;
    std::string title;
    int64_t credits = 0;
    int xp = 0;
};

struct CodexEntryRow {
    CodexEntryKind kind = CodexEntryKind::Biome;
    std::string title;
    bool discovered = false;
};

const char* codexEntryKindName(CodexEntryKind kind);
const char* codexBiomeTitle(PlanetType type);
const char* codexEraTitle(CivilizationEra era);
const char* codexStarClassTitle(StarClass cls);
const char* codexPhenomenonTitle(CodexPhenomenon phenomenon);

struct CodexState {
    // Discovered entry bitmasks.
    uint32_t biomesMask = 0;
    uint32_t erasMask = 0;
    uint32_t starClassesMask = 0;
    uint32_t phenomenaMask = 0;

    // Personal Galactic Records.
    uint32_t systemsVisited = 0;
    uint32_t planetsLanded = 0;
    double totalLightYears = 0.0;
    double farthestJumpLy = 0.0;
    int64_t largestTradeProfit = 0;

    // First-discovery recording helpers (idempotent: repeat calls return isNew = false).
    CodexAward recordBiome(PlanetType type);
    CodexAward recordEra(CivilizationEra era);
    CodexAward recordStarClass(StarClass cls);
    CodexAward recordPhenomenon(CodexPhenomenon phenomenon);

    // Personal record tracking.
    void recordSystemVisit(double jumpLy);
    void recordPlanetLanding();
    void recordTradeProfit(int64_t profit);

    // Completion queries and UI checklist rows.
    int discoveredCount() const;
    int totalEntries() const;
    int completionPct() const;
    int discoveredCount(CodexEntryKind kind) const;
    int totalEntries(CodexEntryKind kind) const;
    std::vector<CodexEntryRow> listEntries() const;
};

// Masks out unknown bits and clamps negative/non-finite records loaded from disk.
CodexState saneCodexState(const CodexState& state);

}  // namespace wx
