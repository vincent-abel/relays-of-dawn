// Courier contracts between living settlements (Outpost / Metropolis) and the credits economy:
// deterministic contract generation, ship utility upgrades, and settlement market prices.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "galaxy/galaxy.h"
#include "galaxy/system.h"
#include "world/types.h"

namespace wx {

struct Contract {
    uint64_t id = 0;
    PlanetKey from;
    PlanetKey to;
    std::string fromName;
    std::string toName;
    std::string cargo;
    double distanceLy = 0.0;
    int64_t reward = 0;

    bool valid() const { return id != 0; }
};

struct ShipUpgrades {
    static constexpr int kMaxLevel = 5;
    int fuelEfficiency = 0;      // reduces jump fuel cost (-15%/tier)
    int cargoCapacity = 0;       // increases max materials held & trade cargo volume
    int scannerSpeed = 0;        // reduces probe scan cooldown (-15%/tier)
    int hyperdriveRange = 0;     // increases single-jump range (+20%/tier) & faster jump charge (-12%/tier)
    int probeStrength = 0;       // increases 3D triangulation probe signal strength & lock speed (+18%/tier)
    int thrusterOverdrive = 0;   // increases sublight thrust, boost accel & top speed (+12%/tier)
    int fuelScoop = 0;           // enables & scales solar fuel scooping near stars
    int extractorRig = 0;        // increases on-foot resource gathering speed & deposit yield (+18%/tier)
};

inline constexpr int64_t kMaterialsPackCost = 120;
inline constexpr double kMaterialsPackAmount = 50.0;
inline constexpr int64_t kEnergyCoreCost = 500;
inline constexpr int64_t kFuelUpgradeBaseCost = 400;
inline constexpr int64_t kCargoUpgradeBaseCost = 350;
inline constexpr int64_t kScannerUpgradeBaseCost = 300;
inline constexpr int64_t kHyperdriveUpgradeBaseCost = 450;
inline constexpr int64_t kProbeStrengthUpgradeBaseCost = 380;
inline constexpr int64_t kThrusterOverdriveBaseCost = 420;
inline constexpr int64_t kFuelScoopBaseCost = 360;
inline constexpr int64_t kExtractorRigBaseCost = 340;
inline constexpr double kOutpostUpgradeDiscount = 0.15;
inline constexpr double kSolarScoopInnerRadii = 1.5;
inline constexpr double kSolarScoopOuterRadii = 10.0;

ShipUpgrades saneUpgrades(ShipUpgrades u);
double fuelEfficiencyMultiplier(const ShipUpgrades& u);
double maxMaterialsCapacity(const ShipUpgrades& u);
double scanCooldownMultiplier(const ShipUpgrades& u);
double hyperdriveRangeMultiplier(const ShipUpgrades& u);
double hyperdriveChargeMultiplier(const ShipUpgrades& u);
double probeStrengthMultiplier(const ShipUpgrades& u);
double thrusterOverdriveMultiplier(const ShipUpgrades& u);
double fuelScoopRate(const ShipUpgrades& u);
double computeSolarScoopProximity(double starDistM, double starRadiusM);
double computeSolarScoopRate(const ShipUpgrades& u, double starDistM, double starRadiusM);
double extractorYieldMultiplier(const ShipUpgrades& u);
// The upgrades by number, 0 to kUpgradeCount - 1, in the order of ShipUpgrades: how the market lists
// them and how a server is asked for one. upgradeSlot() is null outside that range.
inline constexpr int kUpgradeCount = 8;
int* upgradeSlot(ShipUpgrades& u, int which);
int64_t upgradeBaseCost(int which);      // 0 outside the range
const char* upgradeName(int which);
int64_t upgradeCost(int currentLevel, int64_t baseCost);   // -1 when already at max level
int64_t effectiveUpgradeCost(int currentLevel, int64_t baseCost, bool atOwnedOutpostPad);

// True when `planet` has a living Outpost or Metropolis settlement.
bool isLivingSettlement(const Planet& planet, const PlanetKey& key, const PlanetKey& hub);

// Deterministically generates up to `count` courier delivery contracts from `originSys`/`originPlanet`
// to other living settlements in the same galaxy. Returns empty if origin is not a living settlement.
std::vector<Contract> generateSettlementContracts(const Galaxy& galaxy, const GalaxyCell& galaxyCell,
                                                  const StarSystem& originSys, int originPlanet,
                                                  const PlanetKey& hub, int count = 3);

}  // namespace wx
