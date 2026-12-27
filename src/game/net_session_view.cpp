#include "game/net_session_view.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

#include "core/format.h"
#include "ui/i18n.h"

namespace wx {

namespace {

struct TabRect {
    DirectoryTabFilter tab;
    const char* label;
    float x = 0;
    float y = 0;
    float w = 0;
    float h = 0;
};

struct DirectoryLayout {
    float x = 0;
    float y = 0;
    float w = 0;
    float pad = 0;
    float rankH = 0;
    float eventY = 0;
    float eventH = 0;
    float tabsY = 0;
    float tabsH = 0;
    float headH = 0;
    std::array<TabRect, kDirectoryTabCount> tabs{};
};

DirectoryLayout computeDirectoryLayout(ui::Canvas& ui, float width) {
    using ui::Type;
    DirectoryLayout L;
    const float lhSmall = ui.lineHeight(Type::Small);
    const float lhLabel = ui.lineHeight(Type::Label);
    L.pad = ui.px(18);
    L.w = std::round(ui.px(740));
    L.x = width - ui.px(12) - L.w;
    L.y = ui.px(90);

    // Explorer Rank & Progress header height:
    // top pad + rank title/xp row + progress bar + stats/perks row + divider gap.
    L.rankH = std::round(ui.px(12) + lhLabel + ui.px(6) + ui.px(4) + ui.px(6) + lhSmall + ui.px(12));
    // Compact GALACTIC EVENT progress strip right below the Explorer Rank header.
    L.eventY = L.y + L.rankH + ui.px(8);
    L.eventH = std::round(lhLabel + ui.px(5) + ui.px(4) + ui.px(8));
    L.tabsY = L.eventY + L.eventH + ui.px(8);
    L.tabsH = std::round(lhLabel + ui.px(14));
    L.headH = (L.tabsY - L.y) + L.tabsH + ui.px(4);

    static constexpr DirectoryTabFilter kOrder[kDirectoryTabCount] = {
        DirectoryTabFilter::All,
        DirectoryTabFilter::ActiveRelays,
        DirectoryTabFilter::Dormant,
        DirectoryTabFilter::Outposts,
        DirectoryTabFilter::Discoverers,
        DirectoryTabFilter::Online,
        DirectoryTabFilter::Codex,
    };
    float tx = L.x + L.pad;
    const float gap = ui.px(13);
    for (int i = 0; i < kDirectoryTabCount; ++i) {
        const DirectoryTabFilter tab = kOrder[i];
        const char* label = directoryTabName(tab);
        const float tw = ui.textWidth(label, Type::Label);
        L.tabs[size_t(i)] = {tab, label, tx, L.tabsY - ui.px(3), tw + ui.px(8), lhLabel + ui.px(10)};
        tx += tw + gap;
    }
    return L;
}

}  // namespace

const char* directoryTabName(DirectoryTabFilter tab) {
    switch (tab) {
        case DirectoryTabFilter::All: return tr("dir.tab.all");
        case DirectoryTabFilter::ActiveRelays: return tr("dir.tab.active_relays");
        case DirectoryTabFilter::Dormant: return tr("dir.tab.dormant");
        case DirectoryTabFilter::Outposts: return tr("dir.tab.outposts");
        case DirectoryTabFilter::Discoverers: return tr("dir.tab.discoverers");
        case DirectoryTabFilter::Online: return tr("dir.tab.online");
        case DirectoryTabFilter::Codex: return tr("dir.tab.codex");
    }
    return tr("dir.tab.all");
}

bool directoryTabHit(ui::Canvas& ui, float width, float height, double cursorX, double cursorY,
                     DirectoryTabFilter& outTab) {
    (void)height;
    const DirectoryLayout L = computeDirectoryLayout(ui, width);
    const float mx = float(cursorX);
    const float my = float(cursorY);
    for (const TabRect& tr : L.tabs) {
        if (mx >= tr.x - ui.px(4) && mx <= tr.x + tr.w && my >= tr.y && my <= tr.y + tr.h) {
            outTab = tr.tab;
            return true;
        }
    }
    return false;
}

bool directoryOnlineRowHit(ui::Canvas& ui, const DirectoryView& view, float width, float height,
                           double cursorX, double cursorY, size_t& outIndex) {
    if (!view.onlineTab || !view.online || view.onlinePlayers.empty()) return false;
    const DirectoryLayout L = computeDirectoryLayout(ui, width);
    const float lh = ui.lineHeight(), lhSmall = ui.lineHeight(ui::Type::Small);
    const float worldH = std::round(lh + lhSmall + ui.px(10));
    const float noteH = lhSmall + ui.px(14);
    const float room = std::max(worldH, height * 0.80f - L.y - L.headH - noteH);
    const size_t shown = std::min(view.onlinePlayers.size(), size_t(std::max(1.0f, room / worldH)));
    const float mx = float(cursorX);
    const float my = float(cursorY);
    if (mx < L.x + ui.px(8) || mx > L.x + L.w - ui.px(8)) return false;
    float ry = L.y + L.headH;
    for (size_t i = 0; i < shown; ++i, ry += worldH) {
        if (my >= ry - ui.px(2) && my < ry + worldH - ui.px(2)) {
            outIndex = i;
            return true;
        }
    }
    return false;
}

void drawChat(ui::Canvas& ui, const NetSession& net, double time, float height, float lift) {
    using ui::Tone;
    using ui::Type;
    const std::vector<ChatMessage>& log = net.chatLog();
    const bool typing = net.chatOpen();
    if (!typing && !net.online() && log.empty()) return;
    const float H = height, lh = ui.lineHeight();
    const size_t keep = 6;
    const size_t first = log.size() > keep ? log.size() - keep : 0;
    const size_t rows = (log.size() - first) + (typing ? 1u : 0u);
    if (rows == 0) return;
    TextRenderer& text = ui.renderer();
    const float pad = ui.px(14), bw = ui.px(500), bh = float(rows) * lh + ui.px(20), bx = ui.px(16), by = H - bh - ui.px(16) - lift;
    ui.panel({bx, by, bw, bh}, typing ? 0.78f : 0.55f, typing);
    float y = by + ui.px(10);
    for (size_t i = first; i < log.size(); ++i) {
        // Who speaks, then what is said; a message to everyone is marked [G] and in the accent colour.
        const ChatMessage& m = log[i];
        std::string sender = m.senderName;
        if (!sender.empty() && !m.squadTag.empty()) {
            sender = "[" + m.squadTag + "] " + sender;
        }
        if (!sender.empty() && m.senderRank > 0) {
            sender = std::string("[") + rankName(m.senderRank) + "] " + sender;
        }
        const std::string who = std::string(m.global ? "[G] " : "") + (sender.empty() ? "" : sender + ":");
        const TextStyle bold{FontFace::SemiBold, ui.style(Type::Body).size, 0, 0};
        float x = bx + pad;
        if (!who.empty()) {
            text.text(x, y, who, ui.tone(m.global ? Tone::Accent : Tone::Dim), bold);
            x += text.textWidth(who, bold) + ui.px(7);
        }
        ui.text(x, y, ui.fit(m.text, bx + bw - pad - x, Type::Body), Type::Body, ui.tone(Tone::Text, m.global ? 1.0f : 0.90f));
        y += lh;
    }
    if (typing) {
        // The line being typed, after a mark; the cursor blinks.
        ui.text(bx + pad, y, ">", Type::Body, ui.tone(Tone::Accent));
        const float x = bx + pad + ui.textWidth(">") + ui.px(8);
        const std::string draft = ui.fit(net.chatDraft(), bx + bw - pad - x - ui.px(10), Type::Body, true);
        ui.text(x, y, draft, Type::Body, ui.tone(Tone::Text));
        if (std::fmod(time, 1.0) < 0.5) text.rect(x + ui.textWidth(draft) + ui.px(2), y + ui.px(2), ui.px(2), lh - ui.px(4), ui.tone(Tone::Accent));
    }
}

void drawDirectory(ui::Canvas& ui, const DirectoryView& view, float width, float height) {
    using ui::Align;
    using ui::Tone;
    using ui::Type;
    TextRenderer& t = ui.renderer();
    const DirectoryLayout L = computeDirectoryLayout(ui, width);
    const float lh = ui.lineHeight(), lhSmall = ui.lineHeight(Type::Small), lhLabel = ui.lineHeight(Type::Label);
    const float pad = L.pad, w = L.w, x = L.x, y = L.y;
    const float worldH = std::round(lh + lhSmall + ui.px(10)), rowH = std::round(lh + ui.px(6));
    const float noteH = lhSmall + ui.px(14), room = std::max(worldH, height * 0.80f - y - L.headH - noteH);
    const size_t count = view.discoverers ? view.rows.size()
                         : view.onlineTab ? view.onlinePlayers.size()
                         : view.worlds.size();
    // As many as fit; the table of the discoverers has a line of headings.
    const float step = view.discoverers ? rowH : worldH, first = view.discoverers ? lhSmall + ui.px(8) : 0.0f;
    const size_t shown = std::min(count, size_t(std::max(1.0f, (room - first) / step)));
    const float codexLineH = std::round(lhSmall + ui.px(2));
    const float codexHeadH = std::round(lhLabel + ui.px(6) + ui.px(4) + ui.px(12));
    // Left column: Biomes (8) + Eras (4) + Phenomena (6) + 3 category headers + 2 gaps.
    // Right column: Star Classes (13) + Personal Records (5) + 2 headers + 1 gap.
    // Bottom section: Dawn Chronicles (12 lore tablets) + divider + header.
    const float loreSectionH = std::round(ui.px(12) + codexLineH + ui.px(4) + float(kLoreTabletCount) * codexLineH + ui.px(10));
    const float codexBodyH = std::round(codexHeadH + 21.0f * codexLineH + ui.px(24) + loreSectionH);
    const float h = view.codexTab
                        ? std::round(L.headH + codexBodyH + noteH)
                        : std::round(L.headH + first + float(std::max<size_t>(shown, 1)) * step + noteH);
    ui.panel({x, y, w, h}, 0.82f);

    // ---- Explorer Rank & Progress header -------------------------------------------------------
    const ExplorerRankInfo rank = rankForXp(view.reputation.xp);
    const float rx = x + pad;
    float hy = y + ui.px(12);
    const std::string rankTitle = fmt("EXPLORER RANK %d: %s", rank.index + 1, rank.name);
    const std::string xpText = rank.isMaxRank
        ? fmt("%d XP  (MAX RANK)", view.reputation.xp)
        : fmt("%d / %d XP  ->  %s", view.reputation.xp, rank.nextRankXp, rankName(rank.index + 1));
    ui.text(rx, hy, rankTitle, Type::Label, ui.tone(Tone::Accent));
    ui.text(x + w - pad, hy, xpText, Type::Label, ui.tone(Tone::Text), Align::Right);
    hy += lhLabel + ui.px(6);
    ui.progress({rx, hy, w - 2 * pad, ui.px(4)}, rank.progress, Tone::Accent);
    hy += ui.px(10);

    const int contractPct = int(std::lround((contractPayoutMultiplier(rank.index) - 1.0) * 100.0));
    const int fuelPct = int(std::lround(jumpFuelDiscount(rank.index) * 100.0));
    const int probePct = int(std::lround((probeSignalBonus(rank.index) - 1.0) * 100.0));
    const std::string statsLine = fmt("Relays reignited: %d   Worlds: %d   |   Perks: Contracts +%d%%  Fuel -%d%%  Probes +%d%%",
                                      view.reputation.relaysReignited, view.reputation.worldsDiscovered,
                                      contractPct, fuelPct, probePct);
    ui.text(rx, hy, ui.fit(statsLine, w - 2 * pad, Type::Small), Type::Small, ui.tone(Tone::Dim));

    // Divider under rank header.
    t.rect(x + pad, y + L.rankH, w - 2 * pad, 1, ui.tone(Tone::Accent, 0.22f));

    // ---- Galactic Community Event strip --------------------------------------------------------
    {
        const CommunityEventState& ev = view.communityEvent;
        float ey = L.eventY;
        const std::string evTag = tr("hud.galactic_event");
        const std::string evRight = fmt("%u / %u  (+%lld cr / +%d XP)",
                                        ev.progress, ev.target,
                                        static_cast<long long>(ev.rewardCredits), ev.rewardXp);
        const float tagW = ui.textWidth(evTag, Type::Label);
        const float rightW = ui.textWidth(evRight, Type::Small);
        const float titleX = rx + tagW + ui.px(10);
        const float maxTitleW = std::max(ui.px(80), (x + w - pad - rightW - ui.px(10)) - titleX);
        ui.text(rx, ey, evTag, Type::Label, ui.tone(Tone::Accent));
        ui.text(titleX, ey + ui.px(1), ui.fit(ev.title, maxTitleW, Type::Small), Type::Small, ui.tone(Tone::Text));
        ui.text(x + w - pad, ey + ui.px(1), evRight, Type::Small, ui.tone(Tone::Dim), Align::Right);
        ey += lhLabel + ui.px(5);
        ui.progress({rx, ey, w - 2 * pad, ui.px(4)}, communityProgressPct(ev) * 0.01f, Tone::Accent);
        t.rect(x + pad, L.eventY + L.eventH, w - 2 * pad, 1, ui.tone(Tone::Accent, 0.22f));
    }

    // ---- Filterable tabs -----------------------------------------------------------------------
    for (const TabRect& tr : L.tabs) {
        const bool lit = tr.tab == view.activeTab;
        ui.text(tr.x, L.tabsY, tr.label, Type::Label, ui.tone(lit ? Tone::Accent : Tone::Dim));
        if (lit) t.rect(tr.x, L.tabsY + lhLabel + ui.px(4), ui.textWidth(tr.label, Type::Label), ui.px(2), ui.tone(Tone::Accent));
    }
    ui.hints(x + w - pad, L.tabsY, "Tab/" + view.key + ": cycle   Esc: close", Align::Right);

    // ---- Content -------------------------------------------------------------------------------
    float ry = y + L.headH;
    if (view.codexTab) {
        const CodexState& cx = view.codex;
        const int done = cx.discoveredCount();
        const int total = cx.totalEntries();
        const int pct = cx.completionPct();
        const float frac = total > 0 ? float(done) / float(total) : 0.0f;
        ui.text(x + pad, ry, tr("dir.codex_header"), Type::Label, ui.tone(Tone::Accent));
        ui.text(x + w - pad, ry, fmt("%d / %d entries  -  %d%%", done, total, pct), Type::Label, ui.tone(Tone::Text), Align::Right);
        ry += lhLabel + ui.px(6);
        ui.progress({x + pad, ry, w - 2 * pad, ui.px(4)}, frac, Tone::Accent);
        ry += ui.px(14);

        const std::vector<CodexEntryRow> entries = cx.listEntries();
        const float colGap = ui.px(24);
        const float colW = (w - 2 * pad - colGap) * 0.5f;
        const float leftX = x + pad;
        const float rightX = leftX + colW + colGap;

        auto drawCategory = [&](float cxX, float& cy, CodexEntryKind kind) {
            const int catDone = cx.discoveredCount(kind);
            const int catTotal = cx.totalEntries(kind);
            ui.text(cxX, cy, fmt("%s (%d/%d)", codexEntryKindName(kind), catDone, catTotal),
                    Type::Label, ui.tone(Tone::Accent));
            cy += codexLineH + ui.px(2);
            for (const CodexEntryRow& row : entries) {
                if (row.kind != kind) continue;
                const char* mark = row.discovered ? "[x] " : "[ ] ";
                const Tone tone = row.discovered ? Tone::Text : Tone::Dim;
                ui.text(cxX + ui.px(4), cy, ui.fit(std::string(mark) + row.title, colW - ui.px(4), Type::Small),
                        Type::Small, ui.tone(tone));
                cy += codexLineH;
            }
            cy += ui.px(8);
        };

        float ly = ry;
        drawCategory(leftX, ly, CodexEntryKind::Biome);
        drawCategory(leftX, ly, CodexEntryKind::Era);
        drawCategory(leftX, ly, CodexEntryKind::Phenomenon);

        float rry = ry;
        drawCategory(rightX, rry, CodexEntryKind::StarClass);

        ui.text(rightX, rry, tr("dir.personal_records"), Type::Label, ui.tone(Tone::Accent));
        rry += codexLineH + ui.px(2);
        auto drawRecord = [&](const char* label, const std::string& val) {
            ui.text(rightX + ui.px(4), rry, label, Type::Small, ui.tone(Tone::Dim));
            ui.text(rightX + colW, rry, val, Type::Small, ui.tone(Tone::Text), Align::Right);
            rry += codexLineH;
        };
        drawRecord(tr("dir.systems_visited"), std::to_string(cx.systemsVisited));
        drawRecord(tr("dir.planets_landed"), std::to_string(cx.planetsLanded));
        drawRecord(tr("dir.total_distance"), fmt("%.1f ly", cx.totalLightYears));
        drawRecord("Farthest Jump", fmt("%.1f ly", cx.farthestJumpLy));
        drawRecord("Largest Trade Profit", fmt("%lld cr", static_cast<long long>(cx.largestTradeProfit)));

        // Dawn Chronicles (12 decodable Ancient Ruins lore tablets).
        float loreY = std::max(ly, rry) + ui.px(4);
        t.rect(x + pad, loreY, w - 2 * pad, 1, ui.tone(Tone::Accent, 0.20f));
        loreY += ui.px(8);
        const int loreDone = decodedCount(view.lore);
        ui.text(x + pad, loreY, fmt("DAWN CHRONICLES (%d / %d)", loreDone, kLoreTabletCount),
                Type::Label, ui.tone(Tone::Accent));
        ui.text(x + w - pad, loreY, loreDone == kLoreTabletCount ? "ARCHIVE COMPLETE" : "Decode in Ancient Ruins",
                Type::Small, ui.tone(loreDone == kLoreTabletCount ? Tone::Accent : Tone::Dim), Align::Right);
        loreY += codexLineH + ui.px(4);
        const float fullW = w - 2 * pad - ui.px(4);
        for (int i = 0; i < kLoreTabletCount; ++i) {
            const LoreTablet* tab = loreTablet(uint8_t(i));
            if (!tab) continue;
            const bool unlocked = isDecoded(view.lore, uint8_t(i));
            const std::string line = unlocked
                ? fmt("[%s] %s - %s", tab->code, tab->title, tab->excerpt)
                : fmt("[%s] [Locked - Explore Ancient Ruins]", tab->code);
            ui.text(x + pad + ui.px(4), loreY, ui.fit(line, fullW, Type::Small),
                    Type::Small, ui.tone(unlocked ? Tone::Text : Tone::Dim));
            loreY += codexLineH;
        }
    } else if (view.discoverers) {
        const float gatesX = x + w - pad, worldsX = gatesX - ui.px(120), nameX = x + pad + ui.px(44);
        ui.text(nameX, ry, "Pilot", Type::Small, ui.tone(Tone::Dim));
        ui.text(worldsX, ry, "Worlds named", Type::Small, ui.tone(Tone::Dim), Align::Right);
        ui.text(gatesX, ry, "Gates lit", Type::Small, ui.tone(Tone::Dim), Align::Right);
        ry += first;
        if (shown == 0) ui.text(x + pad, ry, "No one has named a world or lit a gate yet", Type::Body, ui.tone(Tone::Dim));
        for (size_t i = 0; i < shown; ++i, ry += step) {
            const DiscovererRecord& r = view.rows[i];
            const Tone tone = r.name == view.self ? Tone::Accent : Tone::Text;
            if (i % 2 == 0) t.rect(x + ui.px(8), ry - ui.px(3), w - 2 * ui.px(8), step, ui.tone(Tone::Accent, 0.035f));
            if (view.online) ui.text(x + pad, ry, std::to_string(i + 1), Type::Body, ui.tone(Tone::Dim));
            ui.text(nameX, ry, ui.fit(r.name, worldsX - ui.px(110) - nameX, Type::Body), Type::Body, ui.tone(tone));
            ui.text(worldsX, ry, std::to_string(r.worlds), Type::Body, ui.tone(tone), Align::Right);
            ui.text(gatesX, ry, std::to_string(r.gates), Type::Body, ui.tone(tone), Align::Right);
        }
    } else if (view.onlineTab) {
        if (!view.online) {
            ui.text(x + pad, ry, "Connect to a server to view online pilots", Type::Body, ui.tone(Tone::Dim));
        } else if (shown == 0) {
            ui.text(x + pad, ry, "No pilots currently reported online", Type::Body, ui.tone(Tone::Dim));
        } else {
            for (size_t i = 0; i < shown; ++i, ry += step) {
                const DirectoryView::OnlinePlayer& p = view.onlinePlayers[i];
                if (i % 2 == 0) t.rect(x + ui.px(8), ry - ui.px(3), w - 2 * ui.px(8), step, ui.tone(Tone::Accent, 0.035f));
                const std::string rankBadge = std::string("[") + rankName(p.explorerRank) + "]";
                const float badgeW = ui.textWidth(rankBadge, Type::Small);
                const Tone rankTone = p.explorerRank > 0 ? Tone::Accent : Tone::Dim;
                ui.text(x + pad, ry + std::round((lh - lhSmall) / 2), rankBadge, Type::Small, ui.tone(rankTone));

                const std::string rightText = p.isSelf ? "(you)"
                    : (p.zone.inSystem ? "Click to set course" : "Deep space");
                const float rightW = ui.textWidth(rightText, Type::Small);
                const std::string statusTag = p.onFoot ? "  (on foot)" : "  (in flight)";
                const float nameX = x + pad + badgeW + ui.px(8);
                const float nameRoom = std::max(ui.px(80), (x + w - pad - rightW - ui.px(12)) - nameX);
                const std::string displayName = p.squadTag.empty() ? p.name : ("[" + p.squadTag + "] " + p.name);
                ui.text(nameX, ry, ui.fit(displayName + statusTag, nameRoom, Type::Body), Type::Body,
                        ui.tone(p.isSelf ? Tone::Accent : Tone::Text));
                ui.text(x + w - pad, ry + std::round((lh - lhSmall) / 2), rightText, Type::Small,
                        ui.tone(p.isSelf ? Tone::Accent : Tone::Dim), Align::Right);
                ui.text(x + pad, ry + lh, ui.fit(p.location, w - 2 * pad, Type::Small), Type::Small,
                        ui.tone(Tone::Accent, 0.85f));
            }
        }
    } else {
        if (shown == 0) {
            const char* emptyMsg = "No matching entries in this filter";
            if (view.activeTab == DirectoryTabFilter::All)
                emptyMsg = view.online ? "No public beacons registered yet" : "You have not discovered a relay, world, or outpost yet";
            else if (view.activeTab == DirectoryTabFilter::ActiveRelays)
                emptyMsg = "No active relays registered yet";
            else if (view.activeTab == DirectoryTabFilter::Dormant)
                emptyMsg = "No known dormant relays - probe star systems to find them";
            else if (view.activeTab == DirectoryTabFilter::Outposts)
                emptyMsg = "No outposts registered yet";
            ui.text(x + pad, ry, emptyMsg, Type::Body, ui.tone(Tone::Dim));
        }
        for (size_t i = 0; i < shown; ++i, ry += step) {
            const DirectoryView::World& b = view.worlds[i];
            std::string badge;
            Tone badgeTone = Tone::Dim;
            if (b.isOutpost) {
                badge = "[OUTPOST]";
                badgeTone = Tone::Accent;
            } else if (b.hasRelay && b.relayLit) {
                badge = "[ACTIVE]";
                badgeTone = Tone::Accent;
            } else if (b.hasRelay && !b.relayLit) {
                badge = "[DORMANT]";
                badgeTone = Tone::Warn;
            }
            const std::string rightText = !b.traffic.empty()
                ? (badge.empty() ? b.traffic : badge + "  " + b.traffic)
                : badge;
            const float rightW = ui.textWidth(rightText, Type::Small);
            ui.text(x + pad, ry, ui.fit(b.name, w - 2 * pad - rightW - ui.px(14), Type::Body), Type::Body, ui.tone(Tone::Text));
            if (!rightText.empty()) {
                ui.text(x + w - pad, ry + std::round((lh - lhSmall) / 2), rightText, Type::Small, ui.tone(badgeTone), Align::Right);
            }
            std::string line = b.about;
            auto add = [&](const std::string& what, const std::string& who) {
                if (!who.empty()) line += (line.empty() ? "" : "   -   ") + what + who;
            };
            add("Discovered by ", b.discoveredBy);
            add("Relit by ", b.relitBy);
            ui.text(x + pad, ry + lh, ui.fit(line, w - 2 * pad, Type::Small), Type::Small, ui.tone(Tone::Accent, 0.85f));
        }
    }
    const std::string note = view.codexTab ? "Codex discoveries: +75 cr / +40 XP   |   Dawn Archive Tablets: +150 cr / +80 XP"
                             : !view.online ? "Alone: your own relay network & discoveries - click tabs or press Tab to filter"
                             : view.onlineTab ? "Click a pilot to set course to their system or world - Shift+B drops a Co-op Beacon"
                             : shown < count ? fmt("%zu of %zu shown", shown, count) : std::string("Shared by everyone on this server - click tabs or press Tab to filter");
    ui.text(x + pad, y + h - noteH + ui.px(4), note, Type::Small, ui.tone(Tone::Dim));
}

}  // namespace wx
