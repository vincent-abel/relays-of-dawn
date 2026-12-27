// Guided core-loop milestone tracker: five progressive objectives that introduce
// scanning, resource/market hauling, Dawn Relays, outpost building, and interstellar commerce.
#pragma once
#include <cstdint>

namespace wx {

enum class MilestoneId : uint8_t {
    FirstSignal = 0,       // Scan a system or lock a signature with 3D probes (+200 cr)
    FrontierHauler = 1,    // Gather resources or buy/sell cargo at a market (+250 cr)
    ReigniteTheDawn = 2,   // Activate or traverse a Dawn Relay (+400 cr)
    ClaimTheHorizon = 3,   // Claim a parcel and build an outpost module (+500 cr)
    GalacticMerchant = 4,  // Complete a courier contract or profitable trade route (+650 cr)
};

inline constexpr int kMilestoneCount = 5;
inline constexpr uint32_t kAllMilestonesMask = (1u << kMilestoneCount) - 1u;

struct MilestoneSpec {
    MilestoneId id = MilestoneId::FirstSignal;
    const char* title = "";
    const char* objective = "";
    int64_t rewardCredits = 0;
};

struct MilestoneState {
    uint32_t completedMask = 0;
};

const MilestoneSpec& milestoneSpec(MilestoneId id);
uint32_t milestoneBit(MilestoneId id);
uint32_t saneMilestonesMask(uint32_t mask);
bool isMilestoneCompleted(const MilestoneState& state, MilestoneId id);
int completedMilestoneCount(const MilestoneState& state);
bool allMilestonesCompleted(const MilestoneState& state);

// Returns the next uncompleted milestone in progression order, or nullptr once all 5 are done.
const MilestoneSpec* nextUncompletedMilestone(const MilestoneState& state);

// Marks `id` completed if not already set; returns the credit reward (>0) on first completion,
// or 0 if already completed (idempotent).
int64_t completeMilestone(MilestoneState& state, MilestoneId id);

}  // namespace wx
