// Guided core-loop milestone tracker (world/milestones.h).
#include "world/milestones.h"

#include <algorithm>

namespace wx {

namespace {

constexpr MilestoneSpec kMilestones[kMilestoneCount] = {
    {MilestoneId::FirstSignal, "First Signal", "Scan a system or lock a signature with 3D probes", 200},
    {MilestoneId::FrontierHauler, "Frontier Hauler", "Gather resources or buy/sell cargo at a market", 250},
    {MilestoneId::ReigniteTheDawn, "Reignite the Dawn", "Activate or traverse a Dawn Relay", 400},
    {MilestoneId::ClaimTheHorizon, "Claim the Horizon", "Claim a parcel and build an outpost module", 500},
    {MilestoneId::GalacticMerchant, "Galactic Merchant", "Complete a courier contract or profitable trade route", 650},
};

}  // namespace

const MilestoneSpec& milestoneSpec(MilestoneId id) {
    const int idx = std::clamp(int(id), 0, kMilestoneCount - 1);
    return kMilestones[idx];
}

uint32_t milestoneBit(MilestoneId id) {
    const int idx = int(id);
    if (idx < 0 || idx >= kMilestoneCount) return 0u;
    return 1u << uint32_t(idx);
}

uint32_t saneMilestonesMask(uint32_t mask) {
    return mask & kAllMilestonesMask;
}

bool isMilestoneCompleted(const MilestoneState& state, MilestoneId id) {
    const uint32_t bit = milestoneBit(id);
    return bit != 0u && (saneMilestonesMask(state.completedMask) & bit) != 0u;
}

int completedMilestoneCount(const MilestoneState& state) {
    uint32_t m = saneMilestonesMask(state.completedMask);
    int count = 0;
    while (m != 0u) {
        count += int(m & 1u);
        m >>= 1u;
    }
    return count;
}

bool allMilestonesCompleted(const MilestoneState& state) {
    return saneMilestonesMask(state.completedMask) == kAllMilestonesMask;
}

const MilestoneSpec* nextUncompletedMilestone(const MilestoneState& state) {
    const uint32_t mask = saneMilestonesMask(state.completedMask);
    for (int i = 0; i < kMilestoneCount; ++i) {
        if ((mask & (1u << uint32_t(i))) == 0u) {
            return &kMilestones[i];
        }
    }
    return nullptr;
}

int64_t completeMilestone(MilestoneState& state, MilestoneId id) {
    const uint32_t bit = milestoneBit(id);
    if (bit == 0u) return 0;
    state.completedMask = saneMilestonesMask(state.completedMask);
    if ((state.completedMask & bit) != 0u) return 0;
    state.completedMask |= bit;
    return milestoneSpec(id).rewardCredits;
}

}  // namespace wx
