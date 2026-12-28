// Multi-resource biome gathering and blueprint crafting (pure core, zero GL dependencies).
#pragma once

#include <array>
#include <cstdint>

#include "galaxy/system.h"

namespace wx {

enum class RareResource : uint8_t {
    Silicates = 0,
    RareMetals = 1,
    CryoIce = 2,
    ExoticShards = 3,
    Count = 4
};

inline constexpr int kRareResourceCount = int(RareResource::Count);
inline constexpr int kMaxRareResourceCount = 999999;

inline constexpr double kSurveyProbeBoostSec = 300.0;
inline constexpr double kSurveyProbeBoostMult = 1.35;

struct ResourcePouch {
    std::array<int, 4> counts{0, 0, 0, 0};

    int get(RareResource r) const;
    void add(RareResource r, int amount);
    bool has(RareResource r, int amount) const;
    bool consume(RareResource r, int amount);
    bool empty() const;
};

const char* rareResourceName(RareResource r);
ResourcePouch saneResourcePouch(const ResourcePouch& pouch);

// Deterministic biome -> rare resource mapping.
// Deposits near ancient ruins always yield Exotic Shards.
RareResource rareResourceForPlanet(PlanetType type, bool nearRuins);

// Number of rare resource units awarded on exhausting a planetary deposit, scaled by extractor rig multiplier.
int rareYieldForDeposit(double extractorMult);

// What a deposit gives of rare resources once it is emptied. In a crystal cavern: crystals, and half as
// much again. The game and the server work it out alike.
struct RareYield {
    RareResource resource = RareResource::Silicates;
    int quantity = 0;
};
RareYield rareYieldOfDeposit(PlanetType type, bool nearRuins, bool inCavern, double extractorMult);

enum class BlueprintId : uint8_t {
    EnergyCore = 0,
    HyperdriveFuelCell = 1,
    OutpostPrefabKit = 2,
    SurveyProbePack = 3,
    Count = 4
};

inline constexpr int kBlueprintCount = int(BlueprintId::Count);

struct BlueprintSpec {
    BlueprintId id = BlueprintId::EnergyCore;
    const char* name = "";
    const char* effectSummary = "";
    double materialsCost = 0.0;
    std::array<int, 4> rareCosts{0, 0, 0, 0};
    int rewardCores = 0;
    double rewardFuel = 0.0;
    double rewardMaterials = 0.0;
    int64_t rewardCredits = 0;
    double rewardProbeBoostSec = 0.0;
    double rewardProbeBoostMult = 1.0;
};

const BlueprintSpec& blueprintSpec(BlueprintId id);
bool canCraft(BlueprintId id, double materials, const ResourcePouch& pouch);
bool spendBlueprintInputs(BlueprintId id, double& materials, ResourcePouch& pouch);

}  // namespace wx
