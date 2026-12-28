// Single-threaded non-blocking multiplayer server coordinating presence, chat, persistence, and world directory.
#pragma once
#include <cstdint>
#include <deque>
#include <future>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "net/lan_discovery.h"
#include "net/protocol.h"
#include "net/transport.h"
#include "server/world_store.h"
#include "world/types.h"

namespace wx::server {

struct ServerConfig {
    std::string bindHost = "0.0.0.0";
    uint16_t port = 7777;
    uint64_t seed = kOfficialSeed;
    std::string dbPath = "relays-of-dawn-server.db";
    std::string serverName = "Relays of Dawn LAN";
    bool lanDiscovery = true;
    uint16_t lanDiscoveryPort = net::kLanDiscoveryPort;
    uint16_t maxPlayers = 64;
    std::string keyPath{};      // of the server's key (net/tls.h); empty: beside the database, or none kept for ":memory:"
};

class GameServer {
public:
    GameServer() = default;
    ~GameServer();
    GameServer(const GameServer&) = delete;
    GameServer& operator=(const GameServer&) = delete;

    bool start(const ServerConfig& cfg, std::string& error);
    void stop();
    void step(int pollTimeoutMs);

    uint16_t localPort() const { return listener_.localPort(); }
    // What the players know the server by (net::TlsIdentity).
    std::string keyFingerprint() const { return identity_ ? identity_->fingerprint() : std::string(); }
    const PlanetKey& hubPlanet() const { return hubPlanet_; }
    WorldStore& store() { return store_; }
    const CommunityEventState& communityEvent() const { return communityEvent_; }
    size_t indexedZoneCount() const { return zonePeers_.size(); }
    size_t indexedPlanetCount() const { return planetPeers_.size(); }
    size_t zonePeerCount(const ZoneKey& zone) const;
    size_t planetPeerCount(const PlanetKey& planet) const;

private:
    struct Peer {
        net::TcpSocket socket;
        uint64_t serial = 0;              // no two connections of a run have the same
        uint64_t acceptedMs = 0;
        std::string network;              // where it comes from (net::os::peerNetwork)
        std::string token;                // of the machine; empty: a guest
        bool signing = false;             // a password of his is being checked
        bool handshaked = false;
        PlayerId playerId = 0;
        std::string name;
        std::string squadTag;
        uint8_t avatarVariant = 0;
        uint8_t explorerRank = 0;
        bool onFoot = false;
        ZoneKey zone;
        bool hasSubscribedPlanet = false;
        PlanetKey subscribedPlanet;
        uint64_t lastCoopBeaconMs = 0;
        // What was changed in the universe, still to be told to someone who has just joined: one message
        // at a time, so that a long history does not fill his buffers. What changes meanwhile waits behind.
        std::deque<std::vector<uint8_t>> worldToSend;
        bool dead = false;
    };

    static uint64_t nowMs();
    // The world's clock, which turns the planets: the same for everyone, and it goes on between two
    // runs of the server, because it is read from the time of day.
    static double worldClock();
    static uint64_t unixNow();      // seconds, for what is kept: gates lit, resources taken
    static ZoneKey systemKeyOf(const ZoneKey& zone) { return ZoneKey{zone.galaxy, true, zone.star, -1}; }
    void setPeerZone(Peer& peer, const ZoneKey& newZone);
    void setPeerSubscribedPlanet(Peer& peer, const PlanetKey& planet);
    void unindexPeer(Peer& peer);
    void handleFrame(Peer& peer, const net::Frame& frame);
    void broadcastGlobalChat(const ChatMessage& msg);
    void broadcastToSystem(const ZoneKey& zone, net::MsgType type, const uint8_t* payload, size_t payloadLen, PlayerId excludeId = 0);
    void broadcastToSystem(const ZoneKey& zone, net::MsgType type, const std::vector<uint8_t>& payload, PlayerId excludeId = 0);
    void broadcastDelta(const PlanetKey& planet, const net::DeltaBroadcastMsg& delta);
    void broadcastMarketUpdate(const PlanetKey& planet, const net::MarketUpdateMsg& update, Peer* ensurePeer = nullptr);
    void sendDirectory(Peer& peer, uint32_t maxEntries);
    void sendOnlineRoster(Peer& peer, uint32_t maxEntries);
    void sendWorld(Peer& peer);                                  // all that was changed, to someone who joins
    void broadcastWorld(const net::WorldUpdateMsg& update);      // a change, to everyone
    void sendDiscovery(Peer& peer, const DiscoveryRecord& discovery);
    void sendCommunityEvent(Peer& peer, bool justCompleted = false);
    void broadcastCommunityEvent(bool justCompleted);
    void advanceCommunityEvent(CommunityGoalKind actionKind, uint32_t amount);
    void sendWalletSync(Peer& peer, const WalletState& wallet);

    // Accounts. A password takes long to check, on purpose: it is done aside, one at a time, while the
    // world goes on, and answered at a later step().
    struct SignJob {
        uint64_t peer = 0;            // Peer::serial
        PlayerId playerId = 0;        // the pilot who asked
        PlayerId account = 0;         // the pilot whose password it is; 0: no such login
        net::AccountSignMsg request;
        std::string kept;             // the password to check against; empty: nothing to check
        std::string network;          // where it was asked from
    };
    struct SignResult {
        bool matches = false;
        std::string made;             // the new password, as it is kept
    };
    struct Tries {
        int failed = 0;
        uint64_t lastMs = 0, untilMs = 0;
    };
    void sign(Peer& peer, net::AccountSignMsg& request);
    void stepSigning();
    void finishSigning(const SignJob& job, const SignResult& result);
    void answerSign(Peer& peer, uint32_t requestId, ActionError error, const std::string& why, uint64_t detail = 0);
    // Too many wrong passwords, for a login or from a place, and the next ones wait longer and longer.
    bool mayTry(const std::string& who) const;
    // Counted when it is asked, before it is known to be wrong, so that many at once are no way around;
    // taken back when it was right.
    void countTry(const std::string& who, int allowed);
    void takeBackTry(const std::string& who, int allowed);
    void dropForgottenMachines();
    uint64_t machinesCheckedMs_ = 0;

    std::shared_ptr<net::TlsIdentity> identity_;
    uint64_t nextSerial_ = 1;
    std::deque<SignJob> signJobs_;
    SignJob signJob_;                       // the one being worked on
    std::future<SignResult> signing_;
    std::unordered_map<std::string, Tries> tries_;
    net::TcpListener listener_;
    net::LanResponder lanResponder_;
    std::string serverName_ = "Relays of Dawn LAN";
    uint16_t maxPlayers_ = 64;
    WorldStore store_;
    PlanetKey hubPlanet_;
    std::vector<std::unique_ptr<Peer>> peers_;
    std::unordered_map<ZoneKey, std::vector<Peer*>, ZoneKeyHash> zonePeers_;
    std::unordered_map<PlanetKey, std::vector<Peer*>, PlanetKeyHash> planetPeers_;
    std::unordered_map<ParcelId, uint64_t> visitorRefuelCooldownMs_;      // when an outpost was last given a tip
    // Reusable scratch buffers to avoid per-message heap allocations on hot paths.
    std::vector<uint8_t> payloadBuf_;
    std::vector<uint8_t> frameBuf_;
    std::vector<net::Frame> recvFrames_;
    std::vector<std::pair<PlayerId, ZoneKey>> departed_;
    uint64_t purgedAt_ = 0;         // unix seconds, when the resources that came back were last forgotten
    CommunityEventState communityEvent_ = makeCommunityEvent(1);
};

}  // namespace wx::server
