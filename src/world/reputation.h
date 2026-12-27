// Explorer reputation, ranks, perks, and "Reignite the Network" bounties.
// Pure gameplay logic with no graphics or I/O dependencies.
#pragma once

#include <cstddef>
#include <cstdint>

namespace wx {

constexpr int kExplorerRankCount = 6;

// Rank thresholds (XP required to reach each rank).
constexpr int kRankXpThresholds[kExplorerRankCount] = {
    0,     // 0: Drifter
    250,   // 1: Scout
    800,   // 2: Pathfinder
    2000,  // 3: Cartographer
    4500,  // 4: Relay Warden
    9000,  // 5: Dawn Architect
};

// "Reignite the Network" bounty & XP constants.
constexpr int kRelayReigniteBaseXp = 180;
constexpr int kRelayReigniteFirstBonusXp = 120;
constexpr int64_t kRelayReigniteBaseCredits = 450;
constexpr int64_t kRelayReigniteFirstBonusCredits = 300;

// Multiplayer co-op relay reignition bonus (per participant when 2+ players are in the system).
constexpr uint8_t kRelayCoopMinParticipants = 2;
constexpr int64_t kRelayCoopBonusCredits = 250;
constexpr int32_t kRelayCoopBonusXp = 100;

constexpr int kDiscoveryBaseXp = 75;
constexpr int kDiscoveryPinpointBonusXp = 35;
constexpr int kContractCompleteXp = 110;
constexpr int kOutpostFoundedXp = 150;
constexpr int kTradeSaleMinXp = 20;
constexpr int kTradeSaleMaxXp = 120;
constexpr int kTradeSaleLossXp = 10;

struct ExplorerRankInfo {
    int index = 0;               // 0..kExplorerRankCount-1
    const char* name = "Drifter";
    int minXp = 0;
    int nextRankXp = 250;        // equal to minXp at max rank
    float progress = 0.0f;       // [0.0f, 1.0f] progress toward next rank
    bool isMaxRank = false;
};

struct ExplorerStats {
    int xp = 0;
    int relaysReignited = 0;
    int worldsDiscovered = 0;
    int outpostsFounded = 0;
    int contractsCompleted = 0;
    int tradeRoutesCompleted = 0;
};

using ReputationState = ExplorerStats;

struct ReputationAward {
    int xpDelta = 0;
    int64_t creditBounty = 0;
    bool rankedUp = false;
    int oldRank = 0;
    int newRank = 0;
    const char* newRankName = "Drifter";
};

// Rank lookup and metadata.
int clampRank(int rank);
const char* rankName(int rank);
int rankThresholdXp(int rank);
ExplorerRankInfo rankForXp(int xp);

// Perks derived from explorer rank (monotonically improving with rank).
double contractPayoutMultiplier(int rank);   // 1.00 .. 1.35 (+7% per rank)
double jumpFuelDiscount(int rank);           // 0.00 .. 0.25 (-5% jump fuel per rank)
double probeSignalBonus(int rank);           // 1.00 .. 1.25 (+5% probe signal per rank)

// Clamp any negative values loaded from disk.
ExplorerStats saneExplorerStats(const ExplorerStats& stats);

// Award helpers: mutate stats, detect rank-up, and return the award summary.
ReputationAward awardRelayReignite(ExplorerStats& stats, bool firstRelighter);
ReputationAward awardDiscovery(ExplorerStats& stats, bool pinpointBonus = false);
ReputationAward awardContractComplete(ExplorerStats& stats);
ReputationAward awardOutpostFounded(ExplorerStats& stats);
ReputationAward awardTradeSale(ExplorerStats& stats, int64_t profitCredits);
ReputationAward awardRelayCoopBonus(ExplorerStats& stats, int32_t bonusXp, int64_t bonusCredits);
ReputationAward awardCodexDiscovery(ExplorerStats& stats, int xp);

struct RelayCoopReward {
    bool eligible = false;
    uint8_t participants = 0;
    int64_t bonusCredits = 0;
    int32_t bonusXp = 0;
};

// Computes the per-participant co-op relay reignition bonus when `participantCount` players
// are present in the star system.
RelayCoopReward computeRelayCoopBonus(size_t participantCount);

}  // namespace wx
