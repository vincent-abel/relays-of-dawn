// Explorer reputation, ranks, perks, and "Reignite the Network" bounties (world/reputation.h).
#include "world/reputation.h"

#include <algorithm>

namespace wx {

namespace {

constexpr const char* kRankNames[kExplorerRankCount] = {
    "Drifter",
    "Scout",
    "Pathfinder",
    "Cartographer",
    "Relay Warden",
    "Dawn Architect",
};

ReputationAward applyXp(ExplorerStats& stats, int xpDelta, int64_t creditBounty) {
    stats.xp = std::max(0, stats.xp);
    const int safeDelta = std::max(0, xpDelta);
    const ExplorerRankInfo before = rankForXp(stats.xp);
    stats.xp += safeDelta;
    const ExplorerRankInfo after = rankForXp(stats.xp);

    ReputationAward award;
    award.xpDelta = safeDelta;
    award.creditBounty = std::max<int64_t>(0, creditBounty);
    award.oldRank = before.index;
    award.newRank = after.index;
    award.rankedUp = after.index > before.index;
    award.newRankName = after.name;
    return award;
}

}  // namespace

int clampRank(int rank) {
    return std::clamp(rank, 0, kExplorerRankCount - 1);
}

const char* rankName(int rank) {
    return kRankNames[clampRank(rank)];
}

int rankThresholdXp(int rank) {
    return kRankXpThresholds[clampRank(rank)];
}

ExplorerRankInfo rankForXp(int xp) {
    const int safeXp = std::max(0, xp);
    int idx = 0;
    for (int i = kExplorerRankCount - 1; i >= 0; --i) {
        if (safeXp >= kRankXpThresholds[i]) {
            idx = i;
            break;
        }
    }

    ExplorerRankInfo info;
    info.index = idx;
    info.name = kRankNames[idx];
    info.minXp = kRankXpThresholds[idx];
    if (idx + 1 >= kExplorerRankCount) {
        info.nextRankXp = kRankXpThresholds[idx];
        info.progress = 1.0f;
        info.isMaxRank = true;
    } else {
        info.nextRankXp = kRankXpThresholds[idx + 1];
        const int span = std::max(1, info.nextRankXp - info.minXp);
        info.progress = std::clamp(float(safeXp - info.minXp) / float(span), 0.0f, 1.0f);
        info.isMaxRank = false;
    }
    return info;
}

double contractPayoutMultiplier(int rank) {
    return 1.0 + 0.07 * double(clampRank(rank));
}

double jumpFuelDiscount(int rank) {
    return 0.05 * double(clampRank(rank));
}

double probeSignalBonus(int rank) {
    return 1.0 + 0.05 * double(clampRank(rank));
}

ExplorerStats saneExplorerStats(const ExplorerStats& stats) {
    ExplorerStats s = stats;
    s.xp = std::max(0, s.xp);
    s.relaysReignited = std::max(0, s.relaysReignited);
    s.worldsDiscovered = std::max(0, s.worldsDiscovered);
    s.outpostsFounded = std::max(0, s.outpostsFounded);
    s.contractsCompleted = std::max(0, s.contractsCompleted);
    s.tradeRoutesCompleted = std::max(0, s.tradeRoutesCompleted);
    return s;
}

ReputationAward awardRelayReignite(ExplorerStats& stats, bool firstRelighter) {
    ++stats.relaysReignited;
    const int xp = kRelayReigniteBaseXp + (firstRelighter ? kRelayReigniteFirstBonusXp : 0);
    const int64_t bounty = kRelayReigniteBaseCredits + (firstRelighter ? kRelayReigniteFirstBonusCredits : 0);
    return applyXp(stats, xp, bounty);
}

ReputationAward awardDiscovery(ExplorerStats& stats, bool pinpointBonus) {
    ++stats.worldsDiscovered;
    const int xp = kDiscoveryBaseXp + (pinpointBonus ? kDiscoveryPinpointBonusXp : 0);
    return applyXp(stats, xp, 0);
}

ReputationAward awardContractComplete(ExplorerStats& stats) {
    ++stats.contractsCompleted;
    return applyXp(stats, kContractCompleteXp, 0);
}

ReputationAward awardOutpostFounded(ExplorerStats& stats) {
    ++stats.outpostsFounded;
    return applyXp(stats, kOutpostFoundedXp, 0);
}

ReputationAward awardTradeSale(ExplorerStats& stats, int64_t profitCredits) {
    if (profitCredits > 0) {
        ++stats.tradeRoutesCompleted;
        const int64_t scaled = int64_t(kTradeSaleMinXp) + profitCredits / 25;
        const int xp = int(std::clamp<int64_t>(scaled, kTradeSaleMinXp, kTradeSaleMaxXp));
        return applyXp(stats, xp, 0);
    }
    return applyXp(stats, kTradeSaleLossXp, 0);
}

ReputationAward awardRelayCoopBonus(ExplorerStats& stats, int32_t bonusXp, int64_t bonusCredits) {
    return applyXp(stats, int(std::max<int32_t>(0, bonusXp)), std::max<int64_t>(0, bonusCredits));
}

ReputationAward awardCodexDiscovery(ExplorerStats& stats, int xp) {
    return applyXp(stats, std::max(0, xp), 0);
}

RelayCoopReward computeRelayCoopBonus(size_t participantCount) {
    RelayCoopReward r;
    r.participants = uint8_t(std::min<size_t>(participantCount, 255));
    if (r.participants >= kRelayCoopMinParticipants) {
        r.eligible = true;
        r.bonusCredits = kRelayCoopBonusCredits;
        r.bonusXp = kRelayCoopBonusXp;
    }
    return r;
}

}  // namespace wx
