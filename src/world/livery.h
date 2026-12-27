// Curated ship hull liveries and matching cockpit HUD accent themes.
// Pure data and helpers with no graphics dependency (lives in wx_core).
#pragma once
#include <cstdint>
#include <string_view>

namespace wx {

enum class ShipLivery : uint8_t {
    Default = 0,
    DawnGold = 1,
    Obsidian = 2,
    Cobalt = 3,
    Crimson = 4,
    Emerald = 5,
    Count = 6,
};
constexpr int kShipLiveryCount = int(ShipLivery::Count);

struct LiveryInfo {
    const char* id;          // lowercase identifier used in settings.txt and CLI (--livery)
    const char* name;        // display name shown in the menu
    float hullTintRgb[3];    // multiplicative linear RGB tint applied to ship hull plating
    float hudAccentRgb[3];   // cockpit MFD and HUD accent RGB
};

// Clamps any out-of-range integer cleanly to ShipLivery::Default.
ShipLivery saneLivery(int raw);

// Returns the curated metadata for a livery (invalid values fall back to Default).
const LiveryInfo& liveryInfo(ShipLivery livery);

// Parses a livery id or name (case-insensitive, '-'/' ' equivalent to '_').
// Leaves `out` unchanged and returns false when unrecognized.
bool parseShipLivery(std::string_view text, ShipLivery& out);

}  // namespace wx
