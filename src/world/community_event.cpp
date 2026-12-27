#include "world/community_event.h"

#include <algorithm>

namespace wx {

CommunityEventState makeCommunityEvent(uint32_t cycleId) {
    const uint32_t id = std::max<uint32_t>(1u, cycleId);
    const uint32_t slot = (id - 1u) % uint32_t(CommunityGoalKind::Count);

    CommunityEventState ev;
    ev.cycleId = id;
    ev.kind = CommunityGoalKind(slot);
    ev.progress = 0;

    switch (ev.kind) {
        case CommunityGoalKind::ReigniteRelays:
            ev.target = 5;
            ev.rewardCredits = 500;
            ev.rewardXp = 250;
            ev.title = "Reignite 5 Dormant Dawn Relays";
            break;
        case CommunityGoalKind::DiscoverWorlds:
            ev.target = 15;
            ev.rewardCredits = 450;
            ev.rewardXp = 225;
            ev.title = "Chart 15 Unexplored Worlds";
            break;
        case CommunityGoalKind::TradeVolume:
            ev.target = 250;
            ev.rewardCredits = 550;
            ev.rewardXp = 275;
            ev.title = "Deliver 250 Trade Cargo Units";
            break;
        case CommunityGoalKind::BuildOutpostModules:
            ev.target = 12;
            ev.rewardCredits = 500;
            ev.rewardXp = 250;
            ev.title = "Construct 12 Frontier Outpost Modules";
            break;
        case CommunityGoalKind::Count:
            ev.kind = CommunityGoalKind::ReigniteRelays;
            ev.target = 5;
            ev.rewardCredits = 500;
            ev.rewardXp = 250;
            ev.title = "Reignite 5 Dormant Dawn Relays";
            break;
    }
    return ev;
}

bool contributeCommunityEvent(CommunityEventState& ev, CommunityGoalKind actionKind, uint32_t amount) {
    if (amount == 0 || ev.kind != actionKind) return false;
    if (ev.target == 0) {
        ev = makeCommunityEvent(ev.cycleId);
        if (ev.kind != actionKind) return false;
    }
    const uint64_t next = uint64_t(ev.progress) + uint64_t(amount);
    if (next >= uint64_t(ev.target)) {
        ev = makeCommunityEvent(ev.cycleId + 1u);
        return true;
    }
    ev.progress = uint32_t(next);
    return false;
}

float communityProgressPct(const CommunityEventState& ev) {
    if (ev.target == 0) return 0.0f;
    const float pct = (100.0f * float(ev.progress)) / float(ev.target);
    return std::clamp(pct, 0.0f, 100.0f);
}

}  // namespace wx
