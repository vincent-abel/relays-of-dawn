// Multi-resource biome gathering and blueprint crafting (world/crafting.h).
#include "world/crafting.h"

#include <algorithm>
#include <cmath>

namespace wx {

namespace {

bool validResource(RareResource r) {
    const int idx = int(r);
    return idx >= 0 && idx < kRareResourceCount;
}

bool validBlueprint(BlueprintId id) {
    const int idx = int(id);
    return idx >= 0 && idx < kBlueprintCount;
}

constexpr double kEps = 1e-6;

}  // namespace

int ResourcePouch::get(RareResource r) const {
    if (!validResource(r)) return 0;
    return counts[size_t(r)];
}

void ResourcePouch::add(RareResource r, int amount) {
    if (!validResource(r) || amount <= 0) return;
    int& cur = counts[size_t(r)];
    const int64_t sum = int64_t(std::max(0, cur)) + int64_t(amount);
    cur = int(std::min<int64_t>(sum, kMaxRareResourceCount));
}

bool ResourcePouch::has(RareResource r, int amount) const {
    if (amount <= 0) return true;
    if (!validResource(r)) return false;
    return counts[size_t(r)] >= amount;
}

bool ResourcePouch::consume(RareResource r, int amount) {
    if (amount <= 0) return true;
    if (!validResource(r)) return false;
    int& cur = counts[size_t(r)];
    if (cur < amount) return false;
    cur -= amount;
    return true;
}

bool ResourcePouch::empty() const {
    for (int c : counts) {
        if (c > 0) return false;
    }
    return true;
}

const char* rareResourceName(RareResource r) {
    switch (r) {
        case RareResource::Silicates: return "Silicates";
        case RareResource::RareMetals: return "Rare Metals";
        case RareResource::CryoIce: return "Cryo-Ice";
        case RareResource::ExoticShards: return "Exotic Shards";
        case RareResource::Count: break;
    }
    return "Unknown";
}

ResourcePouch saneResourcePouch(const ResourcePouch& pouch) {
    ResourcePouch out;
    for (size_t i = 0; i < out.counts.size(); ++i) {
        out.counts[i] = std::clamp(pouch.counts[i], 0, kMaxRareResourceCount);
    }
    return out;
}

RareResource rareResourceForPlanet(PlanetType type, bool nearRuins) {
    if (nearRuins) return RareResource::ExoticShards;
    switch (type) {
        case PlanetType::Ice:
        case PlanetType::IceGiant:
            return RareResource::CryoIce;
        case PlanetType::Lava:
            return RareResource::RareMetals;
        case PlanetType::Desert:
        case PlanetType::Barren:
        case PlanetType::GasGiant:
            return RareResource::Silicates;
        case PlanetType::Terran:
        case PlanetType::Ocean:
            return RareResource::ExoticShards;
    }
    return RareResource::Silicates;
}

int rareYieldForDeposit(double extractorMult) {
    const double mult = (std::isfinite(extractorMult) && extractorMult > 1.0) ? extractorMult : 1.0;
    return std::max(1, int(std::lround(3.0 * mult)));
}

RareYield rareYieldOfDeposit(PlanetType type, bool nearRuins, bool inCavern, double extractorMult) {
    RareYield y{rareResourceForPlanet(type, nearRuins), rareYieldForDeposit(extractorMult)};
    if (inCavern) {
        if (y.resource != RareResource::Silicates) y.resource = RareResource::ExoticShards;
        y.quantity = std::max(y.quantity + 1, int(std::lround(double(y.quantity) * 1.5)));
    }
    return y;
}

const BlueprintSpec& blueprintSpec(BlueprintId id) {
    static const std::array<BlueprintSpec, kBlueprintCount> kSpecs = {{
        {
            BlueprintId::EnergyCore,
            "Energy Core",
            "+1 Energy Core",
            60.0,
            {0, 8, 0, 4},
            1,
            0.0,
            0.0,
            0,
            0.0,
            1.0,
        },
        {
            BlueprintId::HyperdriveFuelCell,
            "Hyperdrive Fuel Cell",
            "+40 Fuel immediately",
            25.0,
            {0, 0, 6, 0},
            0,
            40.0,
            0.0,
            0,
            0.0,
            1.0,
        },
        {
            BlueprintId::OutpostPrefabKit,
            "Outpost Prefab Kit",
            "+100 Materials, +150 cr",
            0.0,
            {40, 10, 0, 0},
            0,
            0.0,
            100.0,
            150,
            0.0,
            1.0,
        },
        {
            BlueprintId::SurveyProbePack,
            "Survey Probe Pack",
            "+35% Probe Signal (300s)",
            0.0,
            {20, 0, 0, 6},
            0,
            0.0,
            0.0,
            0,
            kSurveyProbeBoostSec,
            kSurveyProbeBoostMult,
        },
    }};
    const int idx = validBlueprint(id) ? int(id) : 0;
    return kSpecs[size_t(idx)];
}

bool canCraft(BlueprintId id, double materials, const ResourcePouch& pouch) {
    if (!validBlueprint(id)) return false;
    if (!std::isfinite(materials)) return false;
    const BlueprintSpec& spec = blueprintSpec(id);
    if (materials + kEps < spec.materialsCost) return false;
    for (int i = 0; i < kRareResourceCount; ++i) {
        if (!pouch.has(RareResource(i), spec.rareCosts[size_t(i)])) return false;
    }
    return true;
}

bool spendBlueprintInputs(BlueprintId id, double& materials, ResourcePouch& pouch) {
    if (!canCraft(id, materials, pouch)) return false;
    const BlueprintSpec& spec = blueprintSpec(id);
    materials = std::max(0.0, materials - spec.materialsCost);
    for (int i = 0; i < kRareResourceCount; ++i) {
        pouch.consume(RareResource(i), spec.rareCosts[size_t(i)]);
    }
    return true;
}

}  // namespace wx
