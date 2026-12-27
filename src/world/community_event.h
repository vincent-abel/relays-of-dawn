// Galactic Community Events: shared server-wide (or offline solo) cycling goals with deterministic
// targets, rewards, and rollover logic. Pure C++20 logic in wx_core with zero GL or I/O dependencies.
#pragma once

#include <cstdint>
#include <string>

namespace wx {

enum class CommunityGoalKind : uint8_t {
    ReigniteRelays = 0,
    DiscoverWorlds = 1,
    TradeVolume = 2,
    BuildOutpostModules = 3,
    Count = 4,
};

constexpr bool isValidCommunityGoalKind(uint8_t raw) {
    return raw < uint8_t(CommunityGoalKind::Count);
}

struct CommunityEventState {
    uint32_t cycleId = 1;
    CommunityGoalKind kind = CommunityGoalKind::ReigniteRelays;
    uint32_t progress = 0;
    uint32_t target = 5;
    int64_t rewardCredits = 500;
    int32_t rewardXp = 250;
    std::string title = "Reignite 5 Dormant Dawn Relays";
};

// Deterministically creates the Galactic Community Event for `cycleId` (1-based; 0 clamps to 1),
// rotating cleanly through the 4 goal kinds.
CommunityEventState makeCommunityEvent(uint32_t cycleId);

// Applies `amount` units of progress for `actionKind`. Returns true if the event reached its target
// and rolled over to `cycleId + 1` via makeCommunityEvent.
bool contributeCommunityEvent(CommunityEventState& ev, CommunityGoalKind actionKind, uint32_t amount);

// Progress percentage in [0.0f, 100.0f].
float communityProgressPct(const CommunityEventState& ev);

}  // namespace wx
