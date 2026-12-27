// How the session is shown on the HUD: the chat and the galactic directory. These only read the
// session (game/net_session.h).
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "game/net_session.h"
#include "ui/hud_style.h"
#include "world/reputation.h"

namespace wx {

// The last lines of the chat at the bottom left, and the line being typed; `lift` raises it (on
// foot, above the bar of prompts). Nothing when there is nothing to show.
void drawChat(ui::Canvas& ui, const NetSession& net, double time, float height, float lift);

// Filter tabs for the Galactic Relay Directory (L).
enum class DirectoryTabFilter : uint8_t {
    All = 0,
    ActiveRelays,
    Dormant,
    Outposts,
    Discoverers,
};
constexpr int kDirectoryTabCount = 5;
const char* directoryTabName(DirectoryTabFilter tab);

// What the directory shows, ready to draw (see Game::directoryView).
struct DirectoryView {
    struct World {
        std::string name;            // its display address
        std::string about;           // what it is; may be empty, as the next three
        std::string discoveredBy, relitBy;
        std::string traffic;         // who is there and who came
        bool hasRelay = false;       // world has a relay gate
        bool relayLit = false;       // relay gate is currently active
        bool isOutpost = false;      // player outpost / trade hub parcel
    };
    bool online = false;
    bool discoverers = false;        // true when activeTab == DirectoryTabFilter::Discoverers
    DirectoryTabFilter activeTab = DirectoryTabFilter::All;
    std::string key;                 // opens/cycles the directory
    std::string self;                // the player's name, lit in the table
    ExplorerStats reputation;        // player's Explorer Rank & network progress
    std::vector<World> worlds;       // filtered worlds for the active tab
    std::vector<DiscovererRecord> rows;
};

// The directory's panel on the right, under the bookmarks tab, with rank header and filter tabs.
void drawDirectory(ui::Canvas& ui, const DirectoryView& view, float width, float height);

// Hit-test for clicking one of the filter tabs in the open Galactic Directory panel.
bool directoryTabHit(ui::Canvas& ui, float width, float height, double cursorX, double cursorY,
                     DirectoryTabFilter& outTab);

}  // namespace wx
