// Unit tests for LAN UDP server auto-discovery codec, responder/browser round-trip,
// deduplication, stale expiry, and Multiplayer menu LAN server selection.
#include <chrono>
#include <cstdio>
#include <string>
#include <thread>

#include "game/menu.h"
#include "net/lan_discovery.h"
#include "net/protocol.h"

using namespace wx;
using namespace wx::net;

static int failures = 0;
#define CHECK(cond)                                                     \
    do {                                                                \
        if (!(cond)) {                                                  \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                 \
        }                                                               \
    } while (0)

namespace {

void testCodecRoundTrip() {
    LanServerEntry in;
    in.tcpPort = 7777;
    in.serverName = "Frontier Relay Alpha";
    in.onlinePlayers = 3;
    in.maxPlayers = 64;
    in.protoVersion = kProtoVersion;
    in.seed = 9876543210123456789ull;

    const std::string encoded = encodeLanResponse(in);
    CHECK(encoded == "ROD_SERVER_V1|7777|3|64|" + std::to_string(kProtoVersion) + "|9876543210123456789|Frontier Relay Alpha");

    LanServerEntry out;
    CHECK(decodeLanResponse(encoded, out));
    CHECK(out.tcpPort == 7777);
    CHECK(out.onlinePlayers == 3);
    CHECK(out.maxPlayers == 64);
    CHECK(out.protoVersion == kProtoVersion);
    CHECK(out.seed == 9876543210123456789ull);
    CHECK(out.serverName == "Frontier Relay Alpha");

    // Sanitization: '|' and control chars are cleaned, empty name falls back to default.
    LanServerEntry dirty = in;
    dirty.serverName = "Bad|Name\n\tHere";
    LanServerEntry cleanOut;
    CHECK(decodeLanResponse(encodeLanResponse(dirty), cleanOut));
    CHECK(cleanOut.serverName == "Bad Name Here");

    LanServerEntry emptyName = in;
    emptyName.serverName = "   ";
    LanServerEntry defaultOut;
    CHECK(decodeLanResponse(encodeLanResponse(emptyName), defaultOut));
    CHECK(defaultOut.serverName == "Relays of Dawn LAN");
}

void testCodecRejectsMalformed() {
    LanServerEntry out;
    CHECK(!decodeLanResponse("", out));
    CHECK(!decodeLanResponse("ROD_DISCOVER_V1", out));
    CHECK(!decodeLanResponse("WRONG_V1|7777|1|64|11|42|Server", out));
    CHECK(!decodeLanResponse("ROD_SERVER_V1|7777|1|64|11|42", out));              // missing name
    CHECK(!decodeLanResponse("ROD_SERVER_V1|7777|1|64|11|42|", out));             // empty name
    CHECK(!decodeLanResponse("ROD_SERVER_V1|7777|1|64|11|42|Bad|Extra", out));    // extra '|'
    CHECK(!decodeLanResponse("ROD_SERVER_V1|0|1|64|11|42|Server", out));          // port 0
    CHECK(!decodeLanResponse("ROD_SERVER_V1|70000|1|64|11|42|Server", out));      // port overflow
    CHECK(!decodeLanResponse("ROD_SERVER_V1|abc|1|64|11|42|Server", out));        // non-numeric port
    CHECK(!decodeLanResponse("ROD_SERVER_V1|7777|1|0|11|42|Server", out));        // maxPlayers 0
    CHECK(!decodeLanResponse("ROD_SERVER_V1|7777|1|64|0|42|Server", out));        // protoVersion 0
    CHECK(!decodeLanResponse("ROD_SERVER_V1|7777|1|64|11|-5|Server", out));       // negative seed
    CHECK(!decodeLanResponse("ROD_SERVER_V1|7777|1|64|11|99999999999999999999999|Server", out));  // seed overflow
    CHECK(!decodeLanResponse("ROD_SERVER_V1|7777|1|64|11|42|Bad\nName", out));    // control char
    CHECK(!decodeLanResponse("ROD_SERVER_V1|7777|1|64|11|42|" + std::string(100, 'A'), out));     // name too long
}

void testUdpLocalhostRoundTrip() {
    // Inactive responder poll is a graceful no-op.
    LanResponder inactive;
    CHECK(!inactive.active());
    CHECK(inactive.localPort() == 0);
    LanServerEntry dummy;
    dummy.tcpPort = 7777;
    dummy.serverName = "NoOp";
    dummy.maxPlayers = 64;
    dummy.protoVersion = kProtoVersion;
    inactive.poll(dummy);

    LanResponder responder;
    CHECK(responder.start(0));
    CHECK(responder.active());
    const uint16_t discPort = responder.localPort();
    CHECK(discPort > 0);

    LanServerEntry info;
    info.tcpPort = 7788;
    info.serverName = "Loopback Outpost";
    info.onlinePlayers = 2;
    info.maxPlayers = 32;
    info.protoVersion = kProtoVersion;
    info.seed = 424242ull;

    LanBrowser browser;
    CHECK(browser.sendProbe(discPort));
    CHECK(browser.active());

    auto findLoopback = [&]() -> const LanServerEntry* {
        for (const LanServerEntry& e : browser.entries()) {
            if (e.host == "127.0.0.1" && e.tcpPort == 7788) return &e;
        }
        return nullptr;
    };

    for (int i = 0; i < 40 && !findLoopback(); ++i) {
        responder.poll(info);
        browser.poll(10.0);
        if (!findLoopback()) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }

    const LanServerEntry* found = findLoopback();
    CHECK(found != nullptr);
    if (found) {
        CHECK(found->host == "127.0.0.1");
        CHECK(found->tcpPort == 7788);
        CHECK(found->serverName == "Loopback Outpost");
        CHECK(found->onlinePlayers == 2);
        CHECK(found->maxPlayers == 32);
        CHECK(found->protoVersion == kProtoVersion);
        CHECK(found->seed == 424242ull);
        CHECK(found->lastSeenSec == 10.0);
    }

    // Drain any broadcast reply that arrived alongside loopback before measuring deduplication.
    responder.poll(info);
    browser.poll(10.0);
    const size_t initialCount = browser.entries().size();
    CHECK(initialCount >= 1);

    // Deduplication and live update on same (host, tcpPort).
    info.onlinePlayers = 5;
    CHECK(browser.sendProbe(discPort));
    for (int i = 0; i < 40; ++i) {
        responder.poll(info);
        browser.poll(12.0);
        const LanServerEntry* updated = findLoopback();
        if (updated && updated->onlinePlayers == 5) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    // Drain any second reply from broadcast so all entries have lastSeenSec == 12.0.
    responder.poll(info);
    browser.poll(12.0);
    CHECK(browser.entries().size() == initialCount);
    const LanServerEntry* updated = findLoopback();
    CHECK(updated != nullptr);
    if (updated) {
        CHECK(updated->onlinePlayers == 5);
        CHECK(updated->lastSeenSec == 12.0);
    }

    // Stale expiry after > 8.0s without response.
    CHECK(browser.poll(19.5).size() == initialCount);
    CHECK(browser.poll(20.5).empty());

    browser.stop();
    responder.stop();
    CHECK(!browser.active());
    CHECK(!responder.active());
}

void testMultiplayerMenuLanSelection() {
    Settings settings;
    settings.server = "127.0.0.1:7777";
    settings.playerName = "Nova";
    Menu menu(settings);

    MenuSituation at;
    at.inWorld = false;
    LanServerEntry lan;
    lan.host = "192.168.1.42";
    lan.tcpPort = 7777;
    lan.serverName = "Relays of Dawn LAN";
    lan.onlinePlayers = 2;
    lan.maxPlayers = 64;
    lan.protoVersion = kProtoVersion;
    lan.seed = 12345;
    at.lanServers.push_back(lan);

    menu.open(MenuPage::Multiplayer, at);
    const std::vector<MenuRow> rows = menu.rows(at);
    CHECK(rows.size() == 6);
    CHECK(rows[4].label == "[LAN] Relays of Dawn LAN");
    CHECK(rows[4].value == "192.168.1.42:7777 (2/64 online)");
    CHECK(rows[5].label == "Back");

    const MenuResult r = menu.click(4, 0.0, at);
    CHECK(r.command == MenuCommand::Connect);
    CHECK(r.click);
    CHECK(settings.server == "192.168.1.42:7777");
    CHECK(settings.playerName == "Nova");
}

}  // namespace

int main() {
    testCodecRoundTrip();
    testCodecRejectsMalformed();
    testUdpLocalhostRoundTrip();
    testMultiplayerMenuLanSelection();
    if (failures == 0) {
        std::printf("test_lan_discovery: all checks passed\n");
        return 0;
    }
    std::printf("test_lan_discovery: %d failure(s)\n", failures);
    return 1;
}
