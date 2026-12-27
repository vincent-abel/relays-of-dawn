// Ancient Ruins Lore Tablets & Decodable Dawn Chronicles (world/lore.h).
#include "world/lore.h"

#include <bit>

#include "core/hash.h"

namespace wx {

namespace {

constexpr LoreTablet kTablets[kLoreTabletCount] = {
    {
        0,
        "DAWN-01",
        "First Ignition",
        "<O:I:V:A:I:O>",
        "Before the great silence, the Architects linked ten thousand stars with rings of woven light so no world would drift alone.",
    },
    {
        1,
        "DAWN-02",
        "The Architects' Compact",
        "<A:X:T:O:V:A>",
        "The Architects forged no empire; they built the Dawn Network as a commons, leaving each Relay open to every traveller.",
    },
    {
        2,
        "DAWN-03",
        "Singing Cores",
        "<I:V:S:I:V:S>",
        "Each Relay sleeps until three living cores awaken its ring, answering the seven-glyph address sung across the void.",
    },
    {
        3,
        "DAWN-04",
        "Cradle of Sol",
        "<S:O:L:0:3:E>",
        "Old charts name a pale blue world beside a quiet yellow star - Sol, the Lost Cradle where the first Wayfarers looked up.",
    },
    {
        4,
        "DAWN-05",
        "The Outer Drift",
        "<V:A:R:X:N:O>",
        "Generations rode the Dawn Relays into the spiral arms, raising spires and markets until the cradle became a legend.",
    },
    {
        5,
        "DAWN-06",
        "Signs of the Dimming",
        "<X:N:0:X:N:0>",
        "First the outer beacons flickered; then long-range harmonics tore apart as the Great Dimming swept inward from the rim.",
    },
    {
        6,
        "DAWN-07",
        "The Last Alignment",
        "<T:I:A:0:0:A>",
        "As the rings went cold, the Architects sealed these Archive Monoliths in stone cities so future pilots could map the dark.",
    },
    {
        7,
        "DAWN-08",
        "Ashes of the Spires",
        "<R:U:I:N:X:T>",
        "Cut off from trade and aid, proud worlds fell into quiet ruins, leaving only weathered towers and humming data vaults.",
    },
    {
        8,
        "DAWN-09",
        "Oath of the Wayfarers",
        "<W:A:Y:F:A:R>",
        "A handful of Wayfarers kept their drives fueled, swearing to carry cores across the dark and rekindle every silent ring.",
    },
    {
        9,
        "DAWN-10",
        "Echoes of the Cradle",
        "<E:C:H:O:S:L>",
        "Fragments of Sol's stellar bearing still linger in ancient Relay buffers; three triangulated clues can pierce the haze.",
    },
    {
        10,
        "DAWN-11",
        "Outposts of Tomorrow",
        "<H:A:B:S:O:L>",
        "Wherever a lone pilot claims a parcel and raises a beacon, the frontier breathes again and new routes take root.",
    },
    {
        11,
        "DAWN-12",
        "The Second Dawn",
        "<D:A:W:N:I:I>",
        "The Architects left no throne to inherit - only a broken sky waiting for Wayfarers bold enough to light the Dawn anew.",
    },
};

}  // namespace

const LoreTablet* loreTablet(uint8_t id) {
    if (id >= uint8_t(kLoreTabletCount)) return nullptr;
    return &kTablets[id];
}

uint8_t loreTabletForPlanet(uint64_t planetSeed) {
    return uint8_t(mix64(planetSeed ^ 0x4441574E4C4F5245ull) % uint64_t(kLoreTabletCount));
}

LoreDecodeResult decodeLoreTablet(LoreState& state, uint8_t id) {
    const LoreTablet* tablet = loreTablet(id);
    if (!tablet) return {};
    const uint32_t bit = 1u << id;
    if ((state.decodedMask & bit) != 0u) {
        return {false, tablet, 0, 0};
    }
    state.decodedMask |= bit;
    return {true, tablet, kLoreDecodeCredits, kLoreDecodeXp};
}

int decodedCount(const LoreState& state) {
    return std::popcount(saneLoreMask(state.decodedMask));
}

bool isDecoded(const LoreState& state, uint8_t id) {
    if (id >= uint8_t(kLoreTabletCount)) return false;
    return (state.decodedMask & (1u << id)) != 0u;
}

uint32_t saneLoreMask(uint32_t mask) {
    return mask & kAllLoreTabletsMask;
}

}  // namespace wx
