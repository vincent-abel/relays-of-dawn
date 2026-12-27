// Ancient Ruins Lore Tablets & Decodable Dawn Chronicles.
// Pure core module with zero graphics or I/O dependencies.
#pragma once

#include <cstdint>

namespace wx {

inline constexpr int kLoreTabletCount = 12;
inline constexpr uint32_t kAllLoreTabletsMask = (1u << kLoreTabletCount) - 1u;
inline constexpr int64_t kLoreDecodeCredits = 150;
inline constexpr int kLoreDecodeXp = 80;

struct LoreTablet {
    uint8_t id = 0;
    const char* code = "";
    const char* title = "";
    const char* glyphs = "";
    const char* excerpt = "";
};

struct LoreState {
    uint32_t decodedMask = 0;
};

struct LoreDecodeResult {
    bool isNew = false;
    const LoreTablet* tablet = nullptr;
    int64_t credits = 0;
    int xp = 0;
};

// Returns the tablet metadata for `id` (0..kLoreTabletCount-1), or nullptr if out of bounds.
const LoreTablet* loreTablet(uint8_t id);

// Deterministically maps a planet's seed (for worlds with Ancient Ruins) to a tablet index in 0..11.
uint8_t loreTabletForPlanet(uint64_t planetSeed);

// Decodes tablet `id` into `state`. First decode sets the bit and awards +150 cr / +80 XP;
// repeat calls are idempotent (isNew = false, 0 cr, 0 XP). Out-of-range ids return tablet = nullptr.
LoreDecodeResult decodeLoreTablet(LoreState& state, uint8_t id);

// Number of unique tablets decoded in `state` (0..kLoreTabletCount).
int decodedCount(const LoreState& state);

// True if tablet `id` is valid and has been decoded in `state`.
bool isDecoded(const LoreState& state, uint8_t id);

// Masks out unknown high bits loaded from disk.
uint32_t saneLoreMask(uint32_t mask);

}  // namespace wx
