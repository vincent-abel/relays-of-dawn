// Persistent Explorer's Codex & Personal Galactic Records (world/codex.h).
#include "world/codex.h"

#include <algorithm>
#include <cmath>

namespace wx {

namespace {

int popcount32(uint32_t x) {
    int n = 0;
    while (x != 0u) {
        x &= (x - 1u);
        ++n;
    }
    return n;
}

int biomeBitIndex(PlanetType type) {
    switch (type) {
        case PlanetType::Lava: return 0;
        case PlanetType::Barren: return 1;
        case PlanetType::Desert: return 2;
        case PlanetType::Terran: return 3;
        case PlanetType::Ocean: return 4;
        case PlanetType::Ice: return 5;
        case PlanetType::GasGiant: return 6;
        case PlanetType::IceGiant: return 7;
    }
    return -1;
}

int eraBitIndex(CivilizationEra era) {
    switch (era) {
        case CivilizationEra::None: return -1;
        case CivilizationEra::Prehistoric: return 0;
        case CivilizationEra::Medieval: return 1;
        case CivilizationEra::Industrial: return 2;
        case CivilizationEra::SciFi: return 3;
    }
    return -1;
}

int starClassBitIndex(StarClass cls) {
    switch (cls) {
        case StarClass::M: return 0;
        case StarClass::K: return 1;
        case StarClass::G: return 2;
        case StarClass::F: return 3;
        case StarClass::A: return 4;
        case StarClass::B: return 5;
        case StarClass::O: return 6;
        case StarClass::KGiant: return 7;
        case StarClass::MGiant: return 8;
        case StarClass::RedSupergiant: return 9;
        case StarClass::BlueSupergiant: return 10;
        case StarClass::WhiteDwarf: return 11;
        case StarClass::BlackHole: return 12;
    }
    return -1;
}

int phenomenonBitIndex(CodexPhenomenon p) {
    switch (p) {
        case CodexPhenomenon::RingedGiant: return 0;
        case CodexPhenomenon::PolarAurora: return 1;
        case CodexPhenomenon::OrbitalWormhole: return 2;
        case CodexPhenomenon::DawnRelay: return 3;
        case CodexPhenomenon::AncientRuin: return 4;
        case CodexPhenomenon::LivingMetropolis: return 5;
    }
    return -1;
}

CodexAward recordBit(uint32_t& mask, CodexEntryKind kind, int bitIndex, const char* title) {
    CodexAward award;
    if (bitIndex < 0 || bitIndex >= 32) return award;
    const uint32_t bit = 1u << unsigned(bitIndex);
    if ((mask & bit) != 0u) return award;
    mask |= bit;
    award.isNew = true;
    award.kind = kind;
    award.entry = bitIndex;
    award.title = title ? title : "";
    award.credits = kCodexDiscoveryCredits;
    award.xp = kCodexDiscoveryXp;
    return award;
}

}  // namespace

const char* codexEntryKindName(CodexEntryKind kind) {
    switch (kind) {
        case CodexEntryKind::Biome: return "Biomes";
        case CodexEntryKind::Era: return "Civilization Eras";
        case CodexEntryKind::StarClass: return "Star Classes";
        case CodexEntryKind::Phenomenon: return "Phenomena";
    }
    return "Codex";
}

const char* codexBiomeTitle(PlanetType type) {
    switch (type) {
        case PlanetType::Lava: return "Lava World";
        case PlanetType::Barren: return "Barren Rock";
        case PlanetType::Desert: return "Desert World";
        case PlanetType::Terran: return "Terran World";
        case PlanetType::Ocean: return "Ocean World";
        case PlanetType::Ice: return "Ice World";
        case PlanetType::GasGiant: return "Gas Giant";
        case PlanetType::IceGiant: return "Ice Giant";
    }
    return "Unknown World";
}

const char* codexEraTitle(CivilizationEra era) {
    switch (era) {
        case CivilizationEra::None: return "Uninhabited";
        case CivilizationEra::Prehistoric: return "Prehistoric Era";
        case CivilizationEra::Medieval: return "Medieval Era";
        case CivilizationEra::Industrial: return "Industrial Era";
        case CivilizationEra::SciFi: return "Sci-Fi Era";
    }
    return "Unknown Era";
}

const char* codexStarClassTitle(StarClass cls) {
    switch (cls) {
        case StarClass::M: return "Class M Red Dwarf";
        case StarClass::K: return "Class K Orange Dwarf";
        case StarClass::G: return "Class G Yellow Dwarf";
        case StarClass::F: return "Class F White-Yellow";
        case StarClass::A: return "Class A White Star";
        case StarClass::B: return "Class B Blue-White";
        case StarClass::O: return "Class O Blue Giant";
        case StarClass::KGiant: return "Orange Giant (K)";
        case StarClass::MGiant: return "Red Giant (M)";
        case StarClass::RedSupergiant: return "Red Supergiant";
        case StarClass::BlueSupergiant: return "Blue Supergiant";
        case StarClass::WhiteDwarf: return "White Dwarf";
        case StarClass::BlackHole: return "Black Hole";
    }
    return "Unknown Star";
}

const char* codexPhenomenonTitle(CodexPhenomenon phenomenon) {
    switch (phenomenon) {
        case CodexPhenomenon::RingedGiant: return "Ringed Giant";
        case CodexPhenomenon::PolarAurora: return "Polar Aurora";
        case CodexPhenomenon::OrbitalWormhole: return "Orbital Wormhole";
        case CodexPhenomenon::DawnRelay: return "Dawn Relay";
        case CodexPhenomenon::AncientRuin: return "Ancient Ruin";
        case CodexPhenomenon::LivingMetropolis: return "Living Metropolis";
    }
    return "Unknown Phenomenon";
}

CodexAward CodexState::recordBiome(PlanetType type) {
    return recordBit(biomesMask, CodexEntryKind::Biome, biomeBitIndex(type), codexBiomeTitle(type));
}

CodexAward CodexState::recordEra(CivilizationEra era) {
    return recordBit(erasMask, CodexEntryKind::Era, eraBitIndex(era), codexEraTitle(era));
}

CodexAward CodexState::recordStarClass(StarClass cls) {
    return recordBit(starClassesMask, CodexEntryKind::StarClass, starClassBitIndex(cls), codexStarClassTitle(cls));
}

CodexAward CodexState::recordPhenomenon(CodexPhenomenon phenomenon) {
    return recordBit(phenomenaMask, CodexEntryKind::Phenomenon, phenomenonBitIndex(phenomenon), codexPhenomenonTitle(phenomenon));
}

void CodexState::recordSystemVisit(double jumpLy) {
    ++systemsVisited;
    if (std::isfinite(jumpLy) && jumpLy > 0.0) {
        totalLightYears += jumpLy;
        if (jumpLy > farthestJumpLy) farthestJumpLy = jumpLy;
    }
}

void CodexState::recordPlanetLanding() {
    ++planetsLanded;
}

void CodexState::recordTradeProfit(int64_t profit) {
    if (profit > largestTradeProfit) {
        largestTradeProfit = profit;
    }
}

int CodexState::discoveredCount(CodexEntryKind kind) const {
    switch (kind) {
        case CodexEntryKind::Biome: return popcount32(biomesMask & kAllBiomesMask);
        case CodexEntryKind::Era: return popcount32(erasMask & kAllErasMask);
        case CodexEntryKind::StarClass: return popcount32(starClassesMask & kAllStarClassesMask);
        case CodexEntryKind::Phenomenon: return popcount32(phenomenaMask & kAllPhenomenaMask);
    }
    return 0;
}

int CodexState::totalEntries(CodexEntryKind kind) const {
    switch (kind) {
        case CodexEntryKind::Biome: return kCodexBiomeCount;
        case CodexEntryKind::Era: return kCodexEraCount;
        case CodexEntryKind::StarClass: return kCodexStarClassCount;
        case CodexEntryKind::Phenomenon: return kCodexPhenomenonCount;
    }
    return 0;
}

int CodexState::discoveredCount() const {
    return discoveredCount(CodexEntryKind::Biome) +
           discoveredCount(CodexEntryKind::Era) +
           discoveredCount(CodexEntryKind::StarClass) +
           discoveredCount(CodexEntryKind::Phenomenon);
}

int CodexState::totalEntries() const {
    return kCodexTotalEntries;
}

int CodexState::completionPct() const {
    const int total = totalEntries();
    if (total <= 0) return 0;
    const int done = std::clamp(discoveredCount(), 0, total);
    return (done * 100) / total;
}

std::vector<CodexEntryRow> CodexState::listEntries() const {
    std::vector<CodexEntryRow> rows;
    rows.reserve(size_t(kCodexTotalEntries));

    static constexpr PlanetType kBiomes[kCodexBiomeCount] = {
        PlanetType::Lava,
        PlanetType::Barren,
        PlanetType::Desert,
        PlanetType::Terran,
        PlanetType::Ocean,
        PlanetType::Ice,
        PlanetType::GasGiant,
        PlanetType::IceGiant,
    };
    for (PlanetType t : kBiomes) {
        const int idx = biomeBitIndex(t);
        rows.push_back({CodexEntryKind::Biome, codexBiomeTitle(t),
                        idx >= 0 && ((biomesMask & (1u << unsigned(idx))) != 0u)});
    }

    static constexpr CivilizationEra kEras[kCodexEraCount] = {
        CivilizationEra::Prehistoric,
        CivilizationEra::Medieval,
        CivilizationEra::Industrial,
        CivilizationEra::SciFi,
    };
    for (CivilizationEra e : kEras) {
        const int idx = eraBitIndex(e);
        rows.push_back({CodexEntryKind::Era, codexEraTitle(e),
                        idx >= 0 && ((erasMask & (1u << unsigned(idx))) != 0u)});
    }

    static constexpr StarClass kStars[kCodexStarClassCount] = {
        StarClass::M,
        StarClass::K,
        StarClass::G,
        StarClass::F,
        StarClass::A,
        StarClass::B,
        StarClass::O,
        StarClass::KGiant,
        StarClass::MGiant,
        StarClass::RedSupergiant,
        StarClass::BlueSupergiant,
        StarClass::WhiteDwarf,
        StarClass::BlackHole,
    };
    for (StarClass s : kStars) {
        const int idx = starClassBitIndex(s);
        rows.push_back({CodexEntryKind::StarClass, codexStarClassTitle(s),
                        idx >= 0 && ((starClassesMask & (1u << unsigned(idx))) != 0u)});
    }

    static constexpr CodexPhenomenon kPhenomena[kCodexPhenomenonCount] = {
        CodexPhenomenon::RingedGiant,
        CodexPhenomenon::PolarAurora,
        CodexPhenomenon::OrbitalWormhole,
        CodexPhenomenon::DawnRelay,
        CodexPhenomenon::AncientRuin,
        CodexPhenomenon::LivingMetropolis,
    };
    for (CodexPhenomenon p : kPhenomena) {
        const int idx = phenomenonBitIndex(p);
        rows.push_back({CodexEntryKind::Phenomenon, codexPhenomenonTitle(p),
                        idx >= 0 && ((phenomenaMask & (1u << unsigned(idx))) != 0u)});
    }

    return rows;
}

CodexState saneCodexState(const CodexState& state) {
    CodexState s = state;
    s.biomesMask &= kAllBiomesMask;
    s.erasMask &= kAllErasMask;
    s.starClassesMask &= kAllStarClassesMask;
    s.phenomenaMask &= kAllPhenomenaMask;
    if (!std::isfinite(s.totalLightYears) || s.totalLightYears < 0.0) s.totalLightYears = 0.0;
    if (!std::isfinite(s.farthestJumpLy) || s.farthestJumpLy < 0.0) s.farthestJumpLy = 0.0;
    if (s.totalLightYears < s.farthestJumpLy) s.totalLightYears = s.farthestJumpLy;
    if (s.largestTradeProfit < 0) s.largestTradeProfit = 0;
    return s;
}

}  // namespace wx
