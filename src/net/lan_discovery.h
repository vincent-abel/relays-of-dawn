// Cross-platform LAN UDP server auto-discovery: pure packet codec plus non-blocking
// UDP responder (server-side) and browser (client-side).
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace wx::net {

constexpr uint16_t kLanDiscoveryPort = 7778;
constexpr double kLanEntryExpirySec = 8.0;
constexpr std::string_view kLanDiscoverRequest = "ROD_DISCOVER_V1";
constexpr std::string_view kLanResponsePrefix = "ROD_SERVER_V1";

struct LanServerEntry {
    std::string host;
    uint16_t tcpPort = 0;
    std::string serverName;
    uint16_t onlinePlayers = 0;
    uint16_t maxPlayers = 64;
    uint16_t protoVersion = 0;
    uint64_t seed = 0;
    double lastSeenSec = 0.0;
};

// Pure packet codec:
// Response format: "ROD_SERVER_V1|<tcpPort>|<online>|<max>|<proto>|<seed>|<serverName>"
std::string encodeLanResponse(const LanServerEntry& info);
bool decodeLanResponse(std::string_view packet, LanServerEntry& out);

// Server-side non-blocking UDP responder bound to 0.0.0.0:<discoveryPort>.
// Graceful no-op if port bind fails (never crashes the server).
class LanResponder {
public:
    LanResponder() = default;
    ~LanResponder();
    LanResponder(const LanResponder&) = delete;
    LanResponder& operator=(const LanResponder&) = delete;
    LanResponder(LanResponder&& o) noexcept;
    LanResponder& operator=(LanResponder&& o) noexcept;

    bool start(uint16_t discoveryPort = kLanDiscoveryPort);
    void stop();
    void poll(const LanServerEntry& info);

    bool active() const { return fd_ >= 0; }
    int fd() const { return fd_; }
    uint16_t localPort() const;

private:
    int fd_ = -1;
};

// Client-side non-blocking UDP browser with SO_BROADCAST enabled.
class LanBrowser {
public:
    LanBrowser() = default;
    ~LanBrowser();
    LanBrowser(const LanBrowser&) = delete;
    LanBrowser& operator=(const LanBrowser&) = delete;
    LanBrowser(LanBrowser&& o) noexcept;
    LanBrowser& operator=(LanBrowser&& o) noexcept;

    bool start();
    void stop();
    void clear();

    bool sendProbe(uint16_t discoveryPort = kLanDiscoveryPort);
    const std::vector<LanServerEntry>& poll(double nowSec);

    bool active() const { return fd_ >= 0; }
    const std::vector<LanServerEntry>& entries() const { return entries_; }

private:
    int fd_ = -1;
    std::vector<LanServerEntry> entries_;
};

}  // namespace wx::net
