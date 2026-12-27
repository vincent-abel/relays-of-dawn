#include "world/livery.h"

#include <cctype>
#include <string>

namespace wx {

namespace {

constexpr LiveryInfo kLiveries[kShipLiveryCount] = {
    {
        "default",
        "Standard Issue",
        {1.00f, 1.00f, 1.00f},
        {0.40f, 0.90f, 1.00f},
    },
    {
        "dawn_gold",
        "Dawn Gold",
        {1.08f, 0.84f, 0.44f},
        {1.00f, 0.78f, 0.30f},
    },
    {
        "obsidian",
        "Obsidian Stealth",
        {0.30f, 0.32f, 0.38f},
        {0.62f, 0.94f, 1.00f},
    },
    {
        "cobalt",
        "Cobalt Explorer",
        {0.42f, 0.62f, 1.06f},
        {0.46f, 0.78f, 1.00f},
    },
    {
        "crimson",
        "Crimson Vanguard",
        {1.05f, 0.34f, 0.32f},
        {1.00f, 0.46f, 0.42f},
    },
    {
        "emerald",
        "Emerald Frontier",
        {0.36f, 0.88f, 0.60f},
        {0.34f, 0.96f, 0.68f},
    },
};

std::string normalizeToken(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (char ch : s) {
        if (ch == '-' || ch == ' ') out.push_back('_');
        else out.push_back(char(std::tolower(static_cast<unsigned char>(ch))));
    }
    return out;
}

}  // namespace

ShipLivery saneLivery(int raw) {
    if (raw < 0 || raw >= kShipLiveryCount) return ShipLivery::Default;
    return static_cast<ShipLivery>(raw);
}

const LiveryInfo& liveryInfo(ShipLivery livery) {
    return kLiveries[int(saneLivery(int(livery)))];
}

bool parseShipLivery(std::string_view text, ShipLivery& out) {
    if (text.empty()) return false;
    const std::string token = normalizeToken(text);
    for (int i = 0; i < kShipLiveryCount; ++i) {
        if (token == kLiveries[i].id || token == normalizeToken(kLiveries[i].name)) {
            out = static_cast<ShipLivery>(i);
            return true;
        }
    }
    if (token == "dawngold" || token == "gold") {
        out = ShipLivery::DawnGold;
        return true;
    }
    return false;
}

}  // namespace wx
