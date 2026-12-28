#include "net/client.h"

#include <algorithm>
#include <cerrno>
#include <cstring>
#include "galaxy/spin.h"
#include "net/socket_os.h"
#include <utility>

namespace wx::net {

namespace {

template <typename T>
std::vector<T> takeQueue(std::vector<T>& q) {
    std::vector<T> out;
    out.swap(q);
    return out;
}

}  // namespace

bool NetClient::connect(const std::string& host, uint16_t port, const std::string& playerName, uint8_t avatarVariant, std::string& error,
                        uint8_t explorerRank, const std::string& token) {
    disconnect();

    playerName_ = playerName.empty() ? "Pilot" : playerName.substr(0, kMaxPlayerNameLen);
    avatarVariant_ = avatarVariant;
    explorerRank_ = explorerRank;
    token_ = token;

    if (!socket_.connectNonBlocking(host, port, error)) {
        state_ = ConnectionState::Failed;
        lastError_ = error;
        return false;
    }

    state_ = socket_.state() == SocketState::Connected ? ConnectionState::Handshaking : ConnectionState::Connecting;
    return true;
}

void NetClient::disconnect() {
    if (state_ == ConnectionState::Connected) socket_.flushSend();      // what was said last
    socket_.close();
    state_ = ConnectionState::Disconnected;
    lastError_.clear();
    helloSent_ = false;
    login_.clear();
    localPlayerId_ = 0;
    universeSeed_ = kOfficialSeed;
    hubPlanet_ = PlanetKey{};
    interpolator_.clear();
    chat_.clear();
    snapshots_.clear();
    deltas_.clear();
    actionResults_.clear();
    directory_.clear();
    gateEvents_.clear();
    worldUpdates_.clear();
    leaderboards_.clear();
    marketSnapshots_.clear();
    marketUpdates_.clear();
    coopBeacons_.clear();
    onlineRosters_.clear();
    relayCoopBonuses_.clear();
    visitorTips_.clear();
    outpostYieldResults_.clear();
    squadUpdates_.clear();
    communityEvents_.clear();
    walletSyncs_.clear();
}

double NetClient::worldClock() const {
    return welcomeClock_ + std::chrono::duration<double>(std::chrono::steady_clock::now() - welcomeAt_).count() * kGameSecondsPerSecond;
}

bool NetClient::sendHello() {
    HelloMsg m;
    m.version = kProtoVersion;
    m.playerName = playerName_;
    m.avatarVariant = avatarVariant_;
    m.explorerRank = explorerRank_;
    m.token = token_;
    if (!socket_.queueFrame(MsgType::Hello, encodeHello(m)) || !socket_.flushSend()) {
        state_ = ConnectionState::Failed;
        lastError_ = socket_.lastError().empty() ? "failed to send Hello" : socket_.lastError();
        socket_.close();
        return false;
    }
    return true;
}

void NetClient::poll(double dtSec) {
    if (dtSec > 0.0) localClockSec_ += dtSec;
    if (state_ == ConnectionState::Disconnected || state_ == ConnectionState::Failed) return;
    if (socket_.fd() < 0) {
        state_ = ConnectionState::Disconnected;
        return;
    }

    pollfd pfd = os::pollEntry(socket_.fd(), POLLIN);
    if (state_ == ConnectionState::Connecting || socket_.hasPendingSend()) pfd.events |= POLLOUT;

    int rc = 0;
    do {
        rc = os::pollSockets(&pfd, 1, 0);
    } while (rc < 0 && os::interrupted(os::lastError()));

    if (rc < 0) {
        state_ = ConnectionState::Failed;
        lastError_ = os::errorText(os::lastError());
        socket_.close();
        return;
    }

    if (state_ == ConnectionState::Connecting) {
        if (pfd.revents & (POLLOUT | POLLERR | POLLHUP)) {
            socket_.checkConnectComplete();
            if (socket_.state() == SocketState::Connected) {
                state_ = ConnectionState::Handshaking;
            } else if (socket_.state() == SocketState::Failed) {
                state_ = ConnectionState::Failed;
                lastError_ = socket_.lastError();
                return;
            }
        }
        if (state_ == ConnectionState::Connecting) return;
    }

    // The first time, what the encryption begins with.
    if ((pfd.revents & POLLOUT) || socket_.hasPendingSend() || !helloSent_) {
        if (!socket_.flushSend()) {
            state_ = ConnectionState::Failed;
            lastError_ = socket_.lastError();
            return;
        }
    }

    if (pfd.revents & (POLLIN | POLLHUP | POLLERR)) {
        std::vector<Frame> frames;
        const bool alive = socket_.pumpRecv(frames);
        for (const Frame& f : frames) handleFrame(f);
        if (!alive) {
            const bool joining = state_ == ConnectionState::Handshaking;
            state_ = (joining || socket_.state() == SocketState::Failed) ? ConnectionState::Failed : ConnectionState::Disconnected;
            lastError_ = socket_.lastError();
            if (joining) lastError_ = "the server closed the connection: it may run another version of the game";
            return;
        }
    }
    if (!helloSent_ && socket_.secure()) {
        std::string why;
        if (serverCheck_ && !serverCheck_(socket_.serverFingerprint(), token_, why)) {
            state_ = ConnectionState::Failed;
            lastError_ = why;
            socket_.close();
            return;
        }
        helloSent_ = true;
        if (!sendHello()) return;
    }

    if (socket_.hasPendingSend() && !socket_.flushSend()) {
        state_ = ConnectionState::Failed;
        lastError_ = socket_.lastError();
        return;
    }

    interpolator_.pruneStale(localClockSec_);
}

void NetClient::handleFrame(const Frame& f) {
    const uint8_t* p = f.payload.data();
    const size_t n = f.payload.size();

    switch (f.type) {
        case MsgType::Welcome: {
            WelcomeMsg m;
            if (decodeWelcome(p, n, m)) {
                localPlayerId_ = m.playerId;
                universeSeed_ = m.seed;
                hubPlanet_ = m.hubPlanet;
                login_ = m.login;
                welcomeClock_ = m.worldClock;
                welcomeAt_ = std::chrono::steady_clock::now();
                state_ = ConnectionState::Connected;
            }
            break;
        }
        case MsgType::PlayerState: {
            RemotePlayerState s;
            if (decodePlayerState(p, n, s) && s.id != localPlayerId_) {
                interpolator_.pushSnapshot(s, localClockSec_);
            }
            break;
        }
        case MsgType::PlayerLeft: {
            PlayerLeftMsg m;
            if (decodePlayerLeft(p, n, m)) interpolator_.removePlayer(m.playerId);
            break;
        }
        case MsgType::GateIncoming: {
            GateEventMsg m;
            if (decodeGateEvent(p, n, m)) gateEvents_.push_back(m);
            break;
        }
        case MsgType::ChatRecv: {
            ChatMessage m;
            if (decodeChatRecv(p, n, m)) chat_.push_back(std::move(m));
            break;
        }
        case MsgType::PlanetSnapshot: {
            PlanetSnapshotMsg m;
            if (decodePlanetSnapshot(p, n, m)) snapshots_.push_back(std::move(m));
            break;
        }
        case MsgType::DeltaBroadcast: {
            DeltaBroadcastMsg m;
            if (decodeDeltaBroadcast(p, n, m)) deltas_.push_back(std::move(m));
            break;
        }
        case MsgType::ActionResult: {
            ActionResultMsg m;
            if (decodeActionResult(p, n, m)) actionResults_.push_back(std::move(m));
            break;
        }
        case MsgType::DirectoryResponse: {
            DirectoryResponseMsg m;
            if (decodeDirectoryResponse(p, n, m)) directory_.push_back(std::move(m));
            break;
        }
        case MsgType::WorldUpdate: {
            WorldUpdateMsg m;
            if (decodeWorldUpdate(p, n, m)) worldUpdates_.push_back(std::move(m));
            break;
        }
        case MsgType::LeaderboardResponse: {
            LeaderboardResponseMsg m;
            if (decodeLeaderboardResponse(p, n, m)) leaderboards_.push_back(std::move(m));
            break;
        }
        case MsgType::MarketSnapshot: {
            MarketSnapshotMsg m;
            if (decodeMarketSnapshot(p, n, m)) marketSnapshots_.push_back(std::move(m));
            break;
        }
        case MsgType::MarketUpdate: {
            MarketUpdateMsg m;
            if (decodeMarketUpdate(p, n, m)) marketUpdates_.push_back(std::move(m));
            break;
        }
        case MsgType::CoopBeacon: {
            CoopBeaconMsg m;
            if (decodeCoopBeacon(p, n, m)) coopBeacons_.push_back(std::move(m));
            break;
        }
        case MsgType::OnlineRosterResponse: {
            OnlineRosterResponseMsg m;
            if (decodeOnlineRosterResponse(p, n, m)) onlineRosters_.push_back(std::move(m));
            break;
        }
        case MsgType::RelayCoopBonus: {
            RelayCoopBonusMsg m;
            if (decodeRelayCoopBonus(p, n, m)) relayCoopBonuses_.push_back(std::move(m));
            break;
        }
        case MsgType::VisitorTip: {
            VisitorTipMsg m;
            if (decodeVisitorTip(p, n, m)) visitorTips_.push_back(std::move(m));
            break;
        }
        case MsgType::OutpostYieldResult: {
            OutpostYieldResultMsg m;
            if (decodeOutpostYieldResult(p, n, m)) outpostYieldResults_.push_back(std::move(m));
            break;
        }
        case MsgType::SquadUpdate: {
            SquadUpdateMsg m;
            if (decodeSquadUpdate(p, n, m)) squadUpdates_.push_back(std::move(m));
            break;
        }
        case MsgType::CommunityEventSync: {
            CommunityEventSyncMsg m;
            if (decodeCommunityEventSync(p, n, m)) communityEvents_.push_back(std::move(m));
            break;
        }
        case MsgType::WalletSync: {
            WalletSyncMsg m;
            if (decodeWalletSync(p, n, m)) walletSyncs_.push_back(std::move(m));
            break;
        }
        default: break;
    }
}

bool NetClient::sendPlayerState(const RemotePlayerState& state) {
    if (state_ != ConnectionState::Connected) return false;
    return socket_.queueFrame(MsgType::PlayerState, encodePlayerState(state));
}

bool NetClient::sendChat(bool global, const ZoneKey& zone, const std::string& text) {
    if (state_ != ConnectionState::Connected || text.empty()) return false;
    return socket_.queueFrame(MsgType::ChatSend, encodeChatSend({global, zone, text.substr(0, kMaxChatLen)}));
}

bool NetClient::sendGateEvent(const GateEventMsg& event) {
    if (state_ != ConnectionState::Connected) return false;
    return socket_.queueFrame(MsgType::GateEvent, encodeGateEvent(event));
}

bool NetClient::subscribePlanet(const PlanetKey& planet) {
    if (state_ != ConnectionState::Connected) return false;
    return socket_.queueFrame(MsgType::SubscribePlanet, encodeSubscribePlanet({planet}));
}

uint32_t NetClient::claimPlanet(const PlanetKey& planet, const std::string& customName) {
    if (state_ != ConnectionState::Connected) return 0;
    const uint32_t id = nextRequestId_++;
    if (!socket_.queueFrame(MsgType::ClaimPlanet, encodeClaimPlanet({id, planet, customName}))) return 0;
    return id;
}

uint32_t NetClient::claimParcel(const PlanetKey& planet, const std::string& title, const dvec3& anchorDir,
                                double anchorHeightKm, float radiusM, uint32_t flags, uint8_t style) {
    if (state_ != ConnectionState::Connected) return 0;
    const uint32_t id = nextRequestId_++;
    ClaimParcelMsg m{id, planet, title, anchorDir, anchorHeightKm, radiusM, flags, style};
    if (!socket_.queueFrame(MsgType::ClaimParcel, encodeClaimParcel(m))) return 0;
    return id;
}

uint32_t NetClient::setParcelStyle(const PlanetKey& planet, ParcelId parcelId, uint8_t style) {
    if (state_ != ConnectionState::Connected) return 0;
    const uint32_t id = nextRequestId_++;
    SetParcelStyleMsg m{id, planet, parcelId, style};
    if (!socket_.queueFrame(MsgType::SetParcelStyle, encodeSetParcelStyle(m))) return 0;
    return id;
}

uint32_t NetClient::setParcelPolicy(const PlanetKey& planet, ParcelId parcelId, uint8_t accessPolicy) {
    if (state_ != ConnectionState::Connected) return 0;
    const uint32_t id = nextRequestId_++;
    SetParcelPolicyMsg m{id, planet, parcelId, accessPolicy};
    if (!socket_.queueFrame(MsgType::SetParcelPolicy, encodeSetParcelPolicy(m))) return 0;
    return id;
}

uint32_t NetClient::collectOutpostYield(const PlanetKey& planet, ParcelId parcelId) {
    if (state_ != ConnectionState::Connected || parcelId == 0) return 0;
    const uint32_t id = nextRequestId_++;
    CollectOutpostYieldMsg m{id, planet, parcelId};
    if (!socket_.queueFrame(MsgType::CollectOutpostYield, encodeCollectOutpostYield(m))) return 0;
    return id;
}

uint32_t NetClient::placeStructure(const PlanetKey& planet, const StructureRecord& structure) {
    if (state_ != ConnectionState::Connected) return 0;
    const uint32_t id = nextRequestId_++;
    if (!socket_.queueFrame(MsgType::PlaceStructure, encodePlaceStructure({id, planet, structure}))) return 0;
    return id;
}

uint32_t NetClient::removeStructure(const PlanetKey& planet, StructureId structureId) {
    if (state_ != ConnectionState::Connected) return 0;
    const uint32_t id = nextRequestId_++;
    if (!socket_.queueFrame(MsgType::RemoveStructure, encodeRemoveStructure({id, planet, structureId}))) return 0;
    return id;
}

uint32_t NetClient::publishScan(const PlanetKey& planet) {
    if (state_ != ConnectionState::Connected) return 0;
    const uint32_t id = nextRequestId_++;
    if (!socket_.queueFrame(MsgType::PublishScan, encodePublishScan({id, planet}))) return 0;
    return id;
}

uint32_t NetClient::installCore(const PlanetKey& gate) {
    if (state_ != ConnectionState::Connected) return 0;
    const uint32_t id = nextRequestId_++;
    if (!socket_.queueFrame(MsgType::InstallCore, encodeInstallCore({id, gate}))) return 0;
    return id;
}

uint32_t NetClient::takeResource(const PlanetKey& planet, uint32_t resource) {
    if (state_ != ConnectionState::Connected) return 0;
    const uint32_t id = nextRequestId_++;
    if (!socket_.queueFrame(MsgType::TakeResource, encodeTakeResource({id, planet, resource}))) return 0;
    return id;
}

bool NetClient::requestLeaderboard(uint32_t maxEntries) {
    if (state_ != ConnectionState::Connected) return false;
    return socket_.queueFrame(MsgType::LeaderboardRequest, encodeLeaderboardRequest({maxEntries}));
}

bool NetClient::requestDirectory(uint32_t maxEntries) {
    if (state_ != ConnectionState::Connected) return false;
    return socket_.queueFrame(MsgType::DirectoryRequest, encodeDirectoryRequest({maxEntries}));
}

bool NetClient::queryMarket(const PlanetKey& planet) {
    if (state_ != ConnectionState::Connected) return false;
    return socket_.queueFrame(MsgType::MarketQuery, encodeMarketQuery({planet}));
}

uint32_t NetClient::accountSign(AccountSignMsg sign) {
    if (state_ != ConnectionState::Connected) return 0;
    sign.requestId = nextRequestId_++;
    return socket_.queueFrame(MsgType::AccountSign, encodeAccountSign(sign)) ? sign.requestId : 0;
}

uint32_t NetClient::accountAction(AccountActionMsg action) {
    if (state_ != ConnectionState::Connected) return 0;
    action.requestId = nextRequestId_++;
    return socket_.queueFrame(MsgType::AccountAction, encodeAccountAction(action)) ? action.requestId : 0;
}

uint32_t NetClient::marketTrade(const PlanetKey& planet, uint8_t commodityId, int32_t quantity, bool isBuy) {
    if (state_ != ConnectionState::Connected) return 0;
    const uint32_t id = nextRequestId_++;
    MarketTradeMsg m{id, planet, commodityId, quantity, isBuy};
    if (!socket_.queueFrame(MsgType::MarketTrade, encodeMarketTrade(m))) return 0;
    return id;
}

bool NetClient::sendCoopBeacon(const CoopBeaconMsg& beacon) {
    if (state_ != ConnectionState::Connected) return false;
    return socket_.queueFrame(MsgType::CoopBeacon, encodeCoopBeacon(beacon));
}

bool NetClient::requestOnlineRoster(uint32_t maxEntries) {
    if (state_ != ConnectionState::Connected) return false;
    return socket_.queueFrame(MsgType::OnlineRosterRequest, encodeOnlineRosterRequest({maxEntries}));
}

bool NetClient::sendVisitorRefuel(const PlanetKey& planet, ParcelId parcelId, PlayerId ownerId) {
    if (state_ != ConnectionState::Connected || parcelId == 0 || ownerId == 0) return false;
    VisitorRefuelMsg m{planet, parcelId, ownerId};
    return socket_.queueFrame(MsgType::VisitorRefuel, encodeVisitorRefuel(m));
}

uint32_t NetClient::sendSquadAction(SquadOp op, const std::string& tag, const std::string& name) {
    if (state_ != ConnectionState::Connected) return 0;
    const uint32_t id = nextRequestId_++;
    SquadActionMsg m{id, uint8_t(op), tag, name};
    if (!socket_.queueFrame(MsgType::SquadAction, encodeSquadAction(m))) return 0;
    return id;
}

std::vector<ChatMessage> NetClient::drainChat() { return takeQueue(chat_); }
std::vector<GateEventMsg> NetClient::drainGateEvents() { return takeQueue(gateEvents_); }
std::vector<PlanetSnapshotMsg> NetClient::drainSnapshots() { return takeQueue(snapshots_); }
std::vector<DeltaBroadcastMsg> NetClient::drainDeltas() { return takeQueue(deltas_); }
std::vector<ActionResultMsg> NetClient::drainActionResults() { return takeQueue(actionResults_); }
std::vector<DirectoryResponseMsg> NetClient::drainDirectory() { return takeQueue(directory_); }
std::vector<WorldUpdateMsg> NetClient::drainWorldUpdates() { return takeQueue(worldUpdates_); }
std::vector<LeaderboardResponseMsg> NetClient::drainLeaderboards() { return takeQueue(leaderboards_); }
std::vector<MarketSnapshotMsg> NetClient::drainMarketSnapshots() { return takeQueue(marketSnapshots_); }
std::vector<MarketUpdateMsg> NetClient::drainMarketUpdates() { return takeQueue(marketUpdates_); }
std::vector<CoopBeaconMsg> NetClient::drainCoopBeacons() { return takeQueue(coopBeacons_); }
std::vector<OnlineRosterResponseMsg> NetClient::drainOnlineRoster() { return takeQueue(onlineRosters_); }
std::vector<RelayCoopBonusMsg> NetClient::drainRelayCoopBonuses() { return takeQueue(relayCoopBonuses_); }
std::vector<VisitorTipMsg> NetClient::drainVisitorTips() { return takeQueue(visitorTips_); }
std::vector<OutpostYieldResultMsg> NetClient::drainOutpostYieldResults() { return takeQueue(outpostYieldResults_); }
std::vector<SquadUpdateMsg> NetClient::drainSquadUpdates() { return takeQueue(squadUpdates_); }
std::vector<CommunityEventSyncMsg> NetClient::drainCommunityEvents() { return takeQueue(communityEvents_); }
std::vector<WalletSyncMsg> NetClient::drainWalletSync() { return takeQueue(walletSyncs_); }

}  // namespace wx::net
