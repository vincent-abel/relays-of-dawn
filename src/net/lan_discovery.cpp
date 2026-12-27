#include "net/lan_discovery.h"

#include <algorithm>
#include <charconv>
#include <cstring>
#include <utility>

#include "net/socket_os.h"

namespace wx::net {

namespace {

constexpr size_t kMaxServerNameLen = 64;
constexpr size_t kMaxPacketBytes = 512;
constexpr int kMaxPacketsPerPoll = 64;

std::string sanitizeServerName(std::string_view name) {
    std::string out;
    out.reserve(std::min(name.size(), kMaxServerNameLen));
    for (char c : name) {
        if (out.size() >= kMaxServerNameLen) break;
        const unsigned char uc = static_cast<unsigned char>(c);
        if (uc < 32 || uc > 126 || c == '|') {
            if (c == '|' || c == '\t') out.push_back(' ');
            continue;
        }
        out.push_back(c);
    }
    while (!out.empty() && out.front() == ' ') out.erase(out.begin());
    while (!out.empty() && out.back() == ' ') out.pop_back();
    if (out.empty()) return "Relays of Dawn LAN";
    return out;
}

template <typename UInt>
bool parseUnsigned(std::string_view sv, UInt& out) {
    if (sv.empty()) return false;
    for (char c : sv) {
        if (c < '0' || c > '9') return false;
    }
    UInt value = 0;
    const char* begin = sv.data();
    const char* end = sv.data() + sv.size();
    const auto [ptr, ec] = std::from_chars(begin, end, value);
    if (ec != std::errc{} || ptr != end) return false;
    out = value;
    return true;
}

sockaddr_in makeIpv4Addr(uint32_t hostOrderIp, uint16_t port) {
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(hostOrderIp);
    addr.sin_port = htons(port);
    return addr;
}

}  // namespace

std::string encodeLanResponse(const LanServerEntry& info) {
    const std::string name = sanitizeServerName(info.serverName);
    std::string out;
    out.reserve(96 + name.size());
    out.append(kLanResponsePrefix);
    out.push_back('|');
    out.append(std::to_string(info.tcpPort));
    out.push_back('|');
    out.append(std::to_string(info.onlinePlayers));
    out.push_back('|');
    out.append(std::to_string(info.maxPlayers));
    out.push_back('|');
    out.append(std::to_string(info.protoVersion));
    out.push_back('|');
    out.append(std::to_string(info.seed));
    out.push_back('|');
    out.append(name);
    return out;
}

bool decodeLanResponse(std::string_view packet, LanServerEntry& out) {
    if (packet.empty() || packet.size() > kMaxPacketBytes) return false;

    // Split into 7 fields separated by '|':
    // ROD_SERVER_V1|<tcpPort>|<online>|<max>|<proto>|<seed>|<serverName>
    std::string_view fields[7];
    size_t pos = 0;
    for (int i = 0; i < 6; ++i) {
        const size_t sep = packet.find('|', pos);
        if (sep == std::string_view::npos) return false;
        fields[i] = packet.substr(pos, sep - pos);
        pos = sep + 1;
    }
    fields[6] = packet.substr(pos);
    // Reject extra delimiters or control characters in the server name.
    if (fields[6].empty() || fields[6].size() > kMaxServerNameLen) return false;
    for (char c : fields[6]) {
        const unsigned char uc = static_cast<unsigned char>(c);
        if (uc < 32 || uc > 126 || c == '|') return false;
    }

    if (fields[0] != kLanResponsePrefix) return false;

    uint16_t tcpPort = 0;
    uint16_t onlinePlayers = 0;
    uint16_t maxPlayers = 0;
    uint16_t protoVersion = 0;
    uint64_t seed = 0;
    if (!parseUnsigned(fields[1], tcpPort) || tcpPort == 0) return false;
    if (!parseUnsigned(fields[2], onlinePlayers)) return false;
    if (!parseUnsigned(fields[3], maxPlayers) || maxPlayers == 0) return false;
    if (!parseUnsigned(fields[4], protoVersion) || protoVersion == 0) return false;
    if (!parseUnsigned(fields[5], seed)) return false;

    out.tcpPort = tcpPort;
    out.onlinePlayers = onlinePlayers;
    out.maxPlayers = maxPlayers;
    out.protoVersion = protoVersion;
    out.seed = seed;
    out.serverName = std::string(fields[6]);
    return true;
}

// --- LanResponder ---

LanResponder::~LanResponder() { stop(); }

LanResponder::LanResponder(LanResponder&& o) noexcept : fd_(std::exchange(o.fd_, -1)) {}

LanResponder& LanResponder::operator=(LanResponder&& o) noexcept {
    if (this != &o) {
        stop();
        fd_ = std::exchange(o.fd_, -1);
    }
    return *this;
}

bool LanResponder::start(uint16_t discoveryPort) {
    stop();
    if (!os::startSockets()) return false;
    const int fd = os::openSocket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (fd < 0) return false;
    if (!os::configure(fd)) {
        os::closeSocket(fd);
        return false;
    }
    os::reuseAddressUdp(fd);
    const sockaddr_in bindAddr = makeIpv4Addr(INADDR_ANY, discoveryPort);
    if (!os::bindSocket(fd, reinterpret_cast<const sockaddr*>(&bindAddr), sizeof(bindAddr))) {
        os::closeSocket(fd);
        return false;
    }
    fd_ = fd;
    return true;
}

void LanResponder::stop() {
    if (fd_ >= 0) {
        os::closeSocket(fd_);
        fd_ = -1;
    }
}

uint16_t LanResponder::localPort() const {
    return fd_ >= 0 ? os::localPort(fd_) : 0;
}

void LanResponder::poll(const LanServerEntry& info) {
    if (fd_ < 0) return;

    std::string encoded;
    uint8_t buf[kMaxPacketBytes];
    for (int i = 0; i < kMaxPacketsPerPoll; ++i) {
        sockaddr_storage sender{};
        size_t senderLen = sizeof(sender);
        const long long n = os::receiveFrom(fd_, buf, sizeof(buf), reinterpret_cast<sockaddr*>(&sender), &senderLen);
        if (n < 0) {
            const int err = os::lastError();
            if (os::interrupted(err)) continue;
            break;
        }
        if (size_t(n) != kLanDiscoverRequest.size()) continue;
        if (std::memcmp(buf, kLanDiscoverRequest.data(), kLanDiscoverRequest.size()) != 0) continue;

        if (encoded.empty()) encoded = encodeLanResponse(info);
        os::sendTo(fd_, reinterpret_cast<const uint8_t*>(encoded.data()), encoded.size(),
                   reinterpret_cast<const sockaddr*>(&sender), senderLen);
    }
}

// --- LanBrowser ---

LanBrowser::~LanBrowser() { stop(); }

LanBrowser::LanBrowser(LanBrowser&& o) noexcept
    : fd_(std::exchange(o.fd_, -1)), entries_(std::move(o.entries_)) {}

LanBrowser& LanBrowser::operator=(LanBrowser&& o) noexcept {
    if (this != &o) {
        stop();
        fd_ = std::exchange(o.fd_, -1);
        entries_ = std::move(o.entries_);
    }
    return *this;
}

bool LanBrowser::start() {
    stop();
    if (!os::startSockets()) return false;
    const int fd = os::openSocket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (fd < 0) return false;
    if (!os::configure(fd)) {
        os::closeSocket(fd);
        return false;
    }
    os::enableBroadcast(fd);
    // Bind to an ephemeral local port so recvfrom() works cleanly on both POSIX and Windows Winsock2.
    const sockaddr_in bindAddr = makeIpv4Addr(INADDR_ANY, 0);
    if (!os::bindSocket(fd, reinterpret_cast<const sockaddr*>(&bindAddr), sizeof(bindAddr))) {
        os::closeSocket(fd);
        return false;
    }
    fd_ = fd;
    return true;
}

void LanBrowser::stop() {
    if (fd_ >= 0) {
        os::closeSocket(fd_);
        fd_ = -1;
    }
}

void LanBrowser::clear() { entries_.clear(); }

bool LanBrowser::sendProbe(uint16_t discoveryPort) {
    if (fd_ < 0 && !start()) return false;

    const auto* payload = reinterpret_cast<const uint8_t*>(kLanDiscoverRequest.data());
    const size_t payloadLen = kLanDiscoverRequest.size();

    const sockaddr_in bcastAddr = makeIpv4Addr(INADDR_BROADCAST, discoveryPort);
    const long long sentBcast =
        os::sendTo(fd_, payload, payloadLen, reinterpret_cast<const sockaddr*>(&bcastAddr), sizeof(bcastAddr));

    const sockaddr_in localAddr = makeIpv4Addr(INADDR_LOOPBACK, discoveryPort);
    const long long sentLocal =
        os::sendTo(fd_, payload, payloadLen, reinterpret_cast<const sockaddr*>(&localAddr), sizeof(localAddr));

    return sentBcast > 0 || sentLocal > 0;
}

const std::vector<LanServerEntry>& LanBrowser::poll(double nowSec) {
    if (fd_ >= 0) {
        uint8_t buf[kMaxPacketBytes];
        for (int i = 0; i < kMaxPacketsPerPoll; ++i) {
            sockaddr_storage sender{};
            size_t senderLen = sizeof(sender);
            const long long n = os::receiveFrom(fd_, buf, sizeof(buf), reinterpret_cast<sockaddr*>(&sender), &senderLen);
            if (n < 0) {
                const int err = os::lastError();
                if (os::interrupted(err)) continue;
                break;
            }
            if (n == 0) continue;

            LanServerEntry entry;
            if (!decodeLanResponse(std::string_view(reinterpret_cast<const char*>(buf), size_t(n)), entry)) continue;
            entry.host = os::formatAddress(reinterpret_cast<const sockaddr*>(&sender));
            if (entry.host.empty()) continue;
            entry.lastSeenSec = nowSec;

            bool updated = false;
            for (LanServerEntry& existing : entries_) {
                if (existing.host == entry.host && existing.tcpPort == entry.tcpPort) {
                    existing = entry;
                    updated = true;
                    break;
                }
            }
            if (!updated) entries_.push_back(std::move(entry));
        }
    }

    // Expire stale entries older than 8.0s.
    entries_.erase(std::remove_if(entries_.begin(), entries_.end(),
                                  [nowSec](const LanServerEntry& e) { return nowSec - e.lastSeenSec > kLanEntryExpirySec; }),
                   entries_.end());

    // Deterministic ordering for stable UI rendering.
    std::sort(entries_.begin(), entries_.end(), [](const LanServerEntry& a, const LanServerEntry& b) {
        if (a.serverName != b.serverName) return a.serverName < b.serverName;
        if (a.host != b.host) return a.host < b.host;
        return a.tcpPort < b.tcpPort;
    });

    return entries_;
}

}  // namespace wx::net
