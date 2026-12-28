#include "server/server.h"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstring>
#include "build/outpost_ops.h"
#include "galaxy/spin.h"
#include "net/socket_os.h"
#include "world/livery.h"
#include "world/reputation.h"
#include "world/resources.h"
#include <unordered_map>

namespace wx::server {

namespace {

constexpr uint64_t kHelloWithinMs = 15'000;
constexpr size_t kMostSignJobs = 32;
constexpr int kTriesForOneLogin = 5, kTriesFromOnePlace = 20;

constexpr uint64_t kCoopBeaconRateLimitMs = 5000;

template <typename PeerT>
void removePeerFromVec(std::vector<PeerT*>& vec, const PeerT* peer) {
    for (size_t i = 0; i < vec.size(); ++i) {
        if (vec[i] == peer) {
            vec[i] = vec.back();
            vec.pop_back();
            return;
        }
    }
}

}  // namespace

GameServer::~GameServer() { stop(); }

size_t GameServer::zonePeerCount(const ZoneKey& zone) const {
    if (!zone.inSystem) return 0;
    const auto it = zonePeers_.find(systemKeyOf(zone));
    return it == zonePeers_.end() ? 0 : it->second.size();
}

size_t GameServer::planetPeerCount(const PlanetKey& planet) const {
    const auto it = planetPeers_.find(planet);
    return it == planetPeers_.end() ? 0 : it->second.size();
}

void GameServer::setPeerZone(Peer& peer, const ZoneKey& newZone) {
    const bool wasIn = peer.zone.inSystem;
    const bool nowIn = newZone.inSystem;
    const bool sameSys = wasIn && nowIn && peer.zone.sameSystem(newZone);
    if (!sameSys) {
        if (wasIn) {
            const ZoneKey oldKey = systemKeyOf(peer.zone);
            if (auto it = zonePeers_.find(oldKey); it != zonePeers_.end()) {
                removePeerFromVec(it->second, &peer);
                if (it->second.empty()) zonePeers_.erase(it);
            }
        }
        if (nowIn) {
            zonePeers_[systemKeyOf(newZone)].push_back(&peer);
        }
    }
    peer.zone = newZone;
}

void GameServer::setPeerSubscribedPlanet(Peer& peer, const PlanetKey& planet) {
    if (peer.hasSubscribedPlanet && peer.subscribedPlanet == planet) return;
    if (peer.hasSubscribedPlanet) {
        if (auto it = planetPeers_.find(peer.subscribedPlanet); it != planetPeers_.end()) {
            removePeerFromVec(it->second, &peer);
            if (it->second.empty()) planetPeers_.erase(it);
        }
    }
    peer.hasSubscribedPlanet = true;
    peer.subscribedPlanet = planet;
    planetPeers_[planet].push_back(&peer);
}

void GameServer::unindexPeer(Peer& peer) {
    if (peer.zone.inSystem) {
        const ZoneKey key = systemKeyOf(peer.zone);
        if (auto it = zonePeers_.find(key); it != zonePeers_.end()) {
            removePeerFromVec(it->second, &peer);
            if (it->second.empty()) zonePeers_.erase(it);
        }
        peer.zone.inSystem = false;
    }
    if (peer.hasSubscribedPlanet) {
        if (auto it = planetPeers_.find(peer.subscribedPlanet); it != planetPeers_.end()) {
            removePeerFromVec(it->second, &peer);
            if (it->second.empty()) planetPeers_.erase(it);
        }
        peer.hasSubscribedPlanet = false;
    }
}

uint64_t GameServer::nowMs() {
    using namespace std::chrono;
    return uint64_t(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}

double GameServer::worldClock() {
    using namespace std::chrono;
    return worldClockAtUnixMs(uint64_t(duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count()));
}

uint64_t GameServer::unixNow() {
    using namespace std::chrono;
    return uint64_t(duration_cast<seconds>(system_clock::now().time_since_epoch()).count());
}

bool GameServer::start(const ServerConfig& cfg, std::string& error) {
    stop();
    if (!store_.open(cfg.dbPath, cfg.seed, error)) return false;
    hubPlanet_ = store_.hub();
    if (!store_.loadCommunityEvent(communityEvent_, error)) {
        store_.close();
        return false;
    }
    purgedAt_ = unixNow();
    store_.purgeTaken(purgedAt_);
    const bool kept = cfg.dbPath != ":memory:" && !cfg.dbPath.empty();
    identity_ = net::TlsIdentity::load(!cfg.keyPath.empty() ? cfg.keyPath : (kept ? cfg.dbPath + ".key" : std::string()), error);
    if (!identity_) {
        store_.close();
        return false;
    }
    if (!listener_.listen(cfg.bindHost, cfg.port, identity_, error)) {
        store_.close();
        return false;
    }
    serverName_ = cfg.serverName.empty() ? std::string("Relays of Dawn LAN") : cfg.serverName;
    maxPlayers_ = cfg.maxPlayers > 0 ? cfg.maxPlayers : 64;
    if (cfg.lanDiscovery) {
        // Best-effort UDP responder: never fail server startup if the discovery port is busy.
        lanResponder_.start(cfg.lanDiscoveryPort);
    }
    return true;
}

void GameServer::stop() {
    lanResponder_.stop();
    zonePeers_.clear();
    planetPeers_.clear();
    visitorRefuelCooldownMs_.clear();
    signJobs_.clear();
    signing_ = {};      // waits for the one being worked on
    tries_.clear();
    peers_.clear();
    listener_.close();
    store_.close();
}

void GameServer::step(int pollTimeoutMs) {
    if (listener_.fd() < 0) return;
    if (const uint64_t now = unixNow(); now < purgedAt_ || now - purgedAt_ >= 3600) {
        purgedAt_ = now;
        store_.purgeTaken(now);
        std::erase_if(tries_, [ms = nowMs()](const auto& t) { return ms - t.second.lastMs > 3600'000ull && ms >= t.second.untilMs; });
    }

    stepSigning();
    dropForgottenMachines();

    const size_t existingCount = peers_.size();
    std::vector<pollfd> pfds;
    pfds.reserve(1 + existingCount + (lanResponder_.active() ? 1 : 0));
    pfds.push_back(net::os::pollEntry(listener_.fd(), POLLIN));
    for (const auto& p : peers_) {
        short ev = POLLIN;
        if (p->socket.wantsWrite()) ev |= POLLOUT;
        pfds.push_back(net::os::pollEntry(p->socket.fd(), ev));
    }
    if (lanResponder_.active()) {
        pfds.push_back(net::os::pollEntry(lanResponder_.fd(), POLLIN));
    }

    int rc = 0;
    do {
        rc = net::os::pollSockets(pfds.data(), pfds.size(), pollTimeoutMs);
    } while (rc < 0 && net::os::interrupted(net::os::lastError()));
    if (rc < 0) return;

    if (pfds[0].revents & POLLIN) {
        while (auto sock = listener_.acceptOne()) {
            if (sock->fd() < 0) continue;
            auto p = std::make_unique<Peer>();
            p->socket = std::move(*sock);
            p->serial = nextSerial_++;
            p->acceptedMs = nowMs();
            p->network = net::os::peerNetwork(p->socket.fd());
            peers_.push_back(std::move(p));
        }
    }

    for (size_t i = 0; i < existingCount; ++i) {
        Peer& peer = *peers_[i];
        const short rev = pfds[i + 1].revents;
        if ((rev & POLLOUT) || peer.socket.hasPendingSend()) {
            if (!peer.socket.flushSend()) peer.dead = true;
        }
        if (!peer.dead && (rev & (POLLIN | POLLHUP | POLLERR))) {
            recvFrames_.clear();
            const bool alive = peer.socket.pumpRecv(recvFrames_);
            for (const net::Frame& f : recvFrames_) {
                if (!peer.dead) handleFrame(peer, f);
            }
            if (!alive) peer.dead = true;
        }
        // Whoever has not said who he is by now never will.
        if (!peer.handshaked && nowMs() - peer.acceptedMs > kHelloWithinMs) peer.dead = true;
    }

    for (auto& p : peers_) {
        Peer& peer = *p;
        if (!peer.dead && !peer.worldToSend.empty() && !peer.socket.hasPendingSend()) {
            peer.socket.queueFrame(net::MsgType::WorldUpdate, peer.worldToSend.front());
            peer.worldToSend.pop_front();
        }
        if (!peer.dead && peer.socket.hasPendingSend()) {
            if (!peer.socket.flushSend()) peer.dead = true;
        }
    }

    departed_.clear();
    for (auto it = peers_.begin(); it != peers_.end();) {
        Peer& peer = **it;
        if (peer.dead) {
            if (peer.handshaked && peer.zone.inSystem) departed_.emplace_back(peer.playerId, peer.zone);
            unindexPeer(peer);
            it = peers_.erase(it);
        } else {
            ++it;
        }
    }
    for (const auto& [pid, zone] : departed_) {
        broadcastToSystem(zone, net::MsgType::PlayerLeft, net::encodePlayerLeft({pid}), pid);
    }
    for (auto& p : peers_) {
        if (p->socket.hasPendingSend()) p->socket.flushSend();
    }

    if (lanResponder_.active()) {
        uint16_t online = 0;
        for (const auto& p : peers_) {
            if (p->handshaked && !p->dead) ++online;
        }
        net::LanServerEntry info;
        info.tcpPort = listener_.localPort();
        info.serverName = serverName_;
        info.onlinePlayers = online;
        info.maxPlayers = maxPlayers_;
        info.protoVersion = net::kProtoVersion;
        info.seed = store_.seed();
        lanResponder_.poll(info);
    }
}

void GameServer::handleFrame(Peer& peer, const net::Frame& frame) {
    const uint8_t* p = frame.payload.data();
    const size_t n = frame.payload.size();

    if (!peer.handshaked) {
        if (frame.type != net::MsgType::Hello) {
            peer.dead = true;
            return;
        }
        net::HelloMsg hello;
        if (!net::decodeHello(p, n, hello) || hello.version != net::kProtoVersion) {
            peer.dead = true;
            return;
        }
        const PlayerId id = store_.playerForToken(hello.token, hello.playerName.substr(0, kMaxPlayerNameLen), unixNow());
        if (id == 0) {
            peer.dead = true;
            return;
        }
        // One pilot, one connection: the older one is closed. Most often it is a link that broke without
        // the server having heard of it yet.
        for (auto& other : peers_) {
            if (other.get() == &peer || other->dead || !other->handshaked || other->playerId != id) continue;
            other->socket.queueFrame(net::MsgType::ActionResult,
                                     net::encodeActionResult({0, ActionError::AlreadyExists, 0, "this pilot has connected from elsewhere"}));
            other->socket.flushSend();
            other->dead = true;
        }
        peer.handshaked = true;
        peer.playerId = id;
        if (net::isValidToken(hello.token)) peer.token = hello.token;
        peer.name = hello.playerName.empty() ? ("Pilot-" + std::to_string(peer.playerId)) : hello.playerName.substr(0, kMaxPlayerNameLen);
        peer.avatarVariant = hello.avatarVariant;
        peer.explorerRank = uint8_t(clampRank(hello.explorerRank));

        net::WelcomeMsg welcome;
        welcome.playerId = peer.playerId;
        welcome.seed = store_.seed();
        welcome.hubPlanet = hubPlanet_;
        welcome.serverTimeMs = nowMs();
        welcome.worldClock = worldClock();
        welcome.login = store_.loginOf(peer.playerId);
        peer.socket.queueFrame(net::MsgType::Welcome, net::encodeWelcome(welcome));
        sendWalletSync(peer, store_.getOrCreateWallet(peer.playerId));
        if (SquadInfo squad; store_.getPlayerSquad(peer.playerId, squad)) peer.squadTag = squad.tag;
        sendWorld(peer);
        sendCommunityEvent(peer, false);
        return;
    }

    switch (frame.type) {
        case net::MsgType::PlayerState: {
            RemotePlayerState s;
            if (!net::decodePlayerState(p, n, s)) return;
            const ZoneKey oldZone = peer.zone;
            setPeerZone(peer, s.zone);
            peer.explorerRank = uint8_t(clampRank(s.explorerRank));
            peer.onFoot = s.onFoot;

            s.id = peer.playerId;
            s.explorerRank = peer.explorerRank;
            s.shipLivery = uint8_t(saneLivery(s.shipLivery));
            std::memset(s.name, 0, sizeof(s.name));
            const size_t copyLen = std::min(peer.name.size(), sizeof(s.name) - 1);
            std::memcpy(s.name, peer.name.data(), copyLen);
            s.serverTimeMs = nowMs();

            if (oldZone.inSystem && !oldZone.sameSystem(s.zone)) {
                broadcastToSystem(oldZone, net::MsgType::PlayerLeft, net::encodePlayerLeft({peer.playerId}), peer.playerId);
            }
            if (s.zone.inSystem) {
                net::encodePlayerStateInto(s, payloadBuf_);
                broadcastToSystem(s.zone, net::MsgType::PlayerState, payloadBuf_.data(), payloadBuf_.size(), peer.playerId);
            }
            break;
        }
        case net::MsgType::ChatSend: {
            net::ChatSendMsg req;
            if (!net::decodeChatSend(p, n, req) || req.text.empty()) return;
            ChatMessage msg;
            msg.senderId = peer.playerId;
            msg.senderName = peer.name;
            msg.senderRank = peer.explorerRank;
            msg.squadTag = peer.squadTag;
            msg.global = req.global;
            msg.zone = peer.zone.inSystem ? peer.zone : req.zone;
            msg.text = req.text.substr(0, kMaxChatLen);
            msg.timestampMs = nowMs();

            if (msg.global) {
                broadcastGlobalChat(msg);
            } else if (msg.zone.inSystem) {
                broadcastToSystem(msg.zone, net::MsgType::ChatRecv, net::encodeChatRecv(msg), 0);
            }
            break;
        }
        case net::MsgType::GateEvent: {
            // Passed on to everyone in the dialled system, so that its gate shows the call.
            net::GateEventMsg event;
            if (!net::decodeGateEvent(p, n, event) || event.to.planet < 0 || event.to == event.from) return;
            ZoneKey zone;
            zone.galaxy = event.to.galaxy;
            zone.inSystem = true;
            zone.star = event.to.star;
            broadcastToSystem(zone, net::MsgType::GateIncoming, net::encodeGateEvent(event), peer.playerId);
            break;
        }
        case net::MsgType::SubscribePlanet: {
            net::SubscribePlanetMsg req;
            if (!net::decodeSubscribePlanet(p, n, req)) return;
            setPeerSubscribedPlanet(peer, req.planet);
            store_.incrementBeaconVisit(req.planet);
            net::PlanetSnapshotMsg snap;
            std::string err;
            if (store_.loadPlanetSnapshot(req.planet, snap, err)) {
                peer.socket.queueFrame(net::MsgType::PlanetSnapshot, net::encodePlanetSnapshot(snap));
            }
            break;
        }
        case net::MsgType::ClaimPlanet: {
            net::ClaimPlanetMsg req;
            if (!net::decodeClaimPlanet(p, n, req)) return;
            DiscoveryRecord rec;
            std::string msg;
            const ActionError err = store_.claimPlanet(req.planet, req.customName, peer.name, nowMs(), rec, msg);
            peer.socket.queueFrame(net::MsgType::ActionResult, net::encodeActionResult({req.requestId, err, 0, msg}));
            if (err == ActionError::Ok) {
                net::DeltaBroadcastMsg delta;
                delta.planet = req.planet;
                delta.kind = net::DeltaKind::DiscoveryAdded;
                delta.discovery = rec;
                broadcastDelta(req.planet, delta);
                // A world with a name is in the directory, if it gives a signature at all.
                BeaconRecord beacon;
                store_.publishScan(req.planet, hubPlanet_, peer.name, beacon, msg);
                advanceCommunityEvent(CommunityGoalKind::DiscoverWorlds, 1);
            } else if (err == ActionError::AlreadyExists) {
                sendDiscovery(peer, rec);      // the name it has
            }
            break;
        }
        case net::MsgType::ClaimParcel: {
            net::ClaimParcelMsg req;
            if (!net::decodeClaimParcel(p, n, req)) return;
            ParcelRecord rec;
            std::string msg;
            const ActionError err = store_.claimParcel(req.planet, peer.playerId, peer.name, req.title, req.anchorDir,
                                                       req.anchorHeightKm, req.radiusM, req.flags, nowMs(), rec, msg, req.style, unixNow());
            peer.socket.queueFrame(net::MsgType::ActionResult, net::encodeActionResult({req.requestId, err, rec.id, msg}));
            if (err == ActionError::Ok) {
                net::DeltaBroadcastMsg delta;
                delta.planet = req.planet;
                delta.kind = net::DeltaKind::ParcelAdded;
                delta.parcel = rec;
                broadcastDelta(req.planet, delta);
            }
            break;
        }
        case net::MsgType::SetParcelStyle: {
            net::SetParcelStyleMsg req;
            if (!net::decodeSetParcelStyle(p, n, req)) return;
            std::string msg;
            const ActionError err = store_.setParcelStyle(req.planet, peer.playerId, req.parcelId, req.style, msg);
            peer.socket.queueFrame(net::MsgType::ActionResult, net::encodeActionResult({req.requestId, err, req.parcelId, msg}));
            if (err == ActionError::Ok) {
                net::DeltaBroadcastMsg delta;
                delta.planet = req.planet;
                delta.kind = net::DeltaKind::ParcelStyleUpdated;
                delta.styledParcelId = req.parcelId;
                delta.parcelStyle = req.style;
                broadcastDelta(req.planet, delta);
            }
            break;
        }
        case net::MsgType::PlaceStructure: {
            net::PlaceStructureMsg req;
            if (!net::decodePlaceStructure(p, n, req)) return;
            const double matCost = prefabMaterialCost(req.structure.prefabId);
            if (matCost > 0.0) {
                const WalletState preWallet = store_.getOrCreateWallet(peer.playerId);
                if (preWallet.materials + 1e-9 < matCost) {
                    peer.socket.queueFrame(
                        net::MsgType::ActionResult,
                        net::encodeActionResult({req.requestId, ActionError::InvalidArgument, 0, "Insufficient materials"}));
                    break;
                }
            }
            StructureRecord rec;
            std::string msg;
            const ActionError err = store_.placeStructure(req.planet, peer.playerId, req.structure, rec, msg);
            peer.socket.queueFrame(net::MsgType::ActionResult, net::encodeActionResult({req.requestId, err, rec.id, msg}));
            if (err == ActionError::Ok) {
                WalletState wallet;
                if (store_.spendStructureMaterials(peer.playerId, matCost, &wallet)) {
                    sendWalletSync(peer, wallet);
                }
                net::DeltaBroadcastMsg delta;
                delta.planet = req.planet;
                delta.kind = net::DeltaKind::StructureAdded;
                delta.structure = rec;
                broadcastDelta(req.planet, delta);
                advanceCommunityEvent(CommunityGoalKind::BuildOutpostModules, 1);
            }
            break;
        }
        case net::MsgType::RemoveStructure: {
            net::RemoveStructureMsg req;
            if (!net::decodeRemoveStructure(p, n, req)) return;
            ParcelId parcelId = 0;
            uint16_t removedPrefabId = 0;
            std::string msg;
            const ActionError err =
                store_.removeStructure(req.planet, peer.playerId, req.structureId, parcelId, msg, &removedPrefabId);
            (void)parcelId;
            peer.socket.queueFrame(net::MsgType::ActionResult, net::encodeActionResult({req.requestId, err, req.structureId, msg}));
            if (err == ActionError::Ok) {
                const double refund = moduleRefund(removedPrefabId);
                WalletState wallet;
                if (store_.refundStructureMaterials(peer.playerId, refund, &wallet)) {
                    sendWalletSync(peer, wallet);
                }
                net::DeltaBroadcastMsg delta;
                delta.planet = req.planet;
                delta.kind = net::DeltaKind::StructureRemoved;
                delta.removedStructureId = req.structureId;
                broadcastDelta(req.planet, delta);
            }
            break;
        }
        case net::MsgType::PublishScan: {
            net::PublishScanMsg req;
            if (!net::decodePublishScan(p, n, req)) return;
            BeaconRecord rec;
            std::string msg;
            const ActionError err = store_.publishScan(req.planet, hubPlanet_, peer.name, rec, msg);
            peer.socket.queueFrame(net::MsgType::ActionResult, net::encodeActionResult({req.requestId, err, 0, msg}));
            if (err == ActionError::Ok) {
                advanceCommunityEvent(CommunityGoalKind::DiscoverWorlds, 1);
            }
            // Whoever finds a world that has a name learns it.
            std::optional<DiscoveryRecord> named;
            if (store_.findDiscovery(req.planet, named, msg) && named) sendDiscovery(peer, *named);
            break;
        }
        case net::MsgType::InstallCore: {
            net::InstallCoreMsg req;
            if (!net::decodeInstallCore(p, n, req)) return;
            GateRecord rec;
            std::string msg;
            // One of his own cores, at the gate itself.
            ActionError err = ActionError::PermissionDenied;
            if (peer.zone.planetKey() != req.gate) msg = "you are not at this gate";
            else if (store_.getOrCreateWallet(peer.playerId).cores <= 0) msg = "no energy core in the hold";
            else err = store_.installCore(req.gate, peer.name, unixNow(), rec, msg);
            if (err == ActionError::Ok) store_.addCores(peer.playerId, -1);
            if (err == ActionError::Ok) broadcastWorld({{rec}, {}});
            peer.socket.queueFrame(net::MsgType::ActionResult, net::encodeActionResult({req.requestId, err, 0, msg}));
            // The bounty for a gate lit: on a server each gate is lit once, by one pilot.
            if (err == ActionError::Ok && rec.lit()) store_.adjustWallet(peer.playerId, kRelayReigniteBaseCredits + kRelayReigniteFirstBonusCredits, 0.0);
            sendWalletSync(peer, store_.getOrCreateWallet(peer.playerId));
            if (err == ActionError::Ok && rec.lit()) {
                const ZoneKey gateZone{req.gate.galaxy, true, req.gate.star, req.gate.planet};
                ChatMessage announce;
                announce.senderId = 0;
                announce.senderName = "[Dawn Network]";
                announce.global = true;
                announce.zone = gateZone;
                announce.text = (peer.name + " reignited a Dawn Relay in " + store_.systemNameOf(req.gate) + "!").substr(0, kMaxChatLen);
                announce.timestampMs = nowMs();
                broadcastGlobalChat(announce);

                std::vector<Peer*> recipients;
                bool activatorIncluded = false;
                if (const auto it = zonePeers_.find(systemKeyOf(gateZone)); it != zonePeers_.end()) {
                    for (Peer* other : it->second) {
                        if (other->dead || !other->handshaked) continue;
                        recipients.push_back(other);
                        if (other == &peer) activatorIncluded = true;
                    }
                }
                if (!activatorIncluded && !peer.dead && peer.handshaked) {
                    recipients.push_back(&peer);
                }

                const RelayCoopReward coop = computeRelayCoopBonus(recipients.size());
                if (coop.eligible) {
                    net::RelayCoopBonusMsg bonus;
                    bonus.planet = req.gate;
                    bonus.activatorId = peer.playerId;
                    bonus.activatorName = peer.name;
                    bonus.participants = coop.participants;
                    bonus.bonusCredits = coop.bonusCredits;
                    bonus.bonusXp = coop.bonusXp;
                    const std::vector<uint8_t> bonusPayload = net::encodeRelayCoopBonus(bonus);
                    net::encodeFrameInto(net::MsgType::RelayCoopBonus, bonusPayload.data(), bonusPayload.size(), frameBuf_);
                    for (Peer* recipient : recipients) {
                        recipient->socket.queueRawFrame(frameBuf_.data(), frameBuf_.size());
                        if (coop.bonusCredits > 0) {
                            WalletState wallet;
                            if (store_.adjustWallet(recipient->playerId, coop.bonusCredits, 0.0, &wallet)) {
                                sendWalletSync(*recipient, wallet);
                            }
                        }
                    }
                }
                advanceCommunityEvent(CommunityGoalKind::ReigniteRelays, 1);
            }
            break;
        }
        case net::MsgType::TakeResource: {
            net::TakeResourceMsg req;
            if (!net::decodeTakeResource(p, n, req)) return;
            TakenRecord rec;
            std::string msg;
            const bool core = req.resource < kFirstDepositId;
            ActionError err = ActionError::PermissionDenied;
            if (peer.zone.planetKey() != req.planet) msg = "you are not there";
            else if (core && store_.getOrCreateWallet(peer.playerId).cores >= play::kCoresHeld) msg = "the hold takes no more energy cores";
            else err = store_.takeResource(req.planet, req.resource, peer.name, unixNow(), rec, msg);
            if (err == ActionError::Ok) broadcastWorld({{}, {rec}});
            peer.socket.queueFrame(net::MsgType::ActionResult, net::encodeActionResult({req.requestId, err, 0, msg}));
            if (err == ActionError::Ok) {
                if (core) store_.addCores(peer.playerId, 1);
                else store_.awardEmptiedDeposit(peer.playerId, req.planet, req.resource);
            }
            sendWalletSync(peer, store_.getOrCreateWallet(peer.playerId));
            break;
        }
        case net::MsgType::AccountAction: {
            net::AccountActionMsg req;
            if (!net::decodeAccountAction(p, n, req)) return;
            WalletState wallet;
            std::string msg;
            const ActionError err = store_.applyAccountAction(peer.playerId, req, peer.zone, peer.explorerRank, unixNow(), wallet, msg);
            uint64_t left = 0;
            if (err == ActionError::Ok && req.kind == net::AccountActionKind::MineDeposit)
                left = uint64_t(std::llround(store_.depositLeft(peer.playerId, req.planet, req.a) * net::kLeftScale));
            // The answer first: the game reads it against the account as it was before.
            peer.socket.queueFrame(net::MsgType::ActionResult, net::encodeActionResult({req.requestId, err, left, msg}));
            sendWalletSync(peer, err == ActionError::Ok ? wallet : store_.getOrCreateWallet(peer.playerId));
            break;
        }
        case net::MsgType::AccountSign: {
            net::AccountSignMsg req;
            if (!net::decodeAccountSign(p, n, req)) return;
            sign(peer, req);
            break;
        }
        case net::MsgType::LeaderboardRequest: {
            net::LeaderboardRequestMsg req;
            if (!net::decodeLeaderboardRequest(p, n, req)) return;
            peer.socket.queueFrame(net::MsgType::LeaderboardResponse, net::encodeLeaderboardResponse({store_.leaderboard(req.maxEntries)}));
            break;
        }
        case net::MsgType::DirectoryRequest: {
            net::DirectoryRequestMsg req;
            if (!net::decodeDirectoryRequest(p, n, req)) return;
            sendDirectory(peer, req.maxEntries);
            break;
        }
        case net::MsgType::MarketQuery: {
            net::MarketQueryMsg req;
            if (!net::decodeMarketQuery(p, n, req)) return;
            net::MarketSnapshotMsg snap;
            std::string msg;
            if (store_.loadMarketSnapshot(req.planet, unixNow(), snap, msg) == ActionError::Ok) {
                peer.socket.queueFrame(net::MsgType::MarketSnapshot, net::encodeMarketSnapshot(snap));
            }
            break;
        }
        case net::MsgType::MarketTrade: {
            net::MarketTradeMsg req;
            if (!net::decodeMarketTrade(p, n, req)) return;
            int64_t total = 0;
            const double bonus = store_.beaconTradeBonus(peer.playerId, req.planet);
            std::string msg;
            const uint64_t now = unixNow();
            const ActionError previewErr =
                store_.previewMarketTrade(req.planet, req.commodityId, req.quantity, req.isBuy, now, total, msg, bonus);
            if (previewErr != ActionError::Ok) {
                if (previewErr == ActionError::OutOfBounds) {
                    net::MarketSnapshotMsg snap;
                    std::string snapMsg;
                    if (store_.loadMarketSnapshot(req.planet, now, snap, snapMsg) == ActionError::Ok) {
                        peer.socket.queueFrame(net::MsgType::MarketSnapshot, net::encodeMarketSnapshot(snap));
                    }
                }
                peer.socket.queueFrame(net::MsgType::ActionResult,
                                       net::encodeActionResult({req.requestId, previewErr, 0, msg}));
                break;
            }

            WalletState wallet;
            std::string walletReason;
            if (!store_.executeAuthoritativeTrade(peer.playerId, req.planet, req.commodityId, req.quantity, req.isBuy,
                                                  total, &wallet, &walletReason)) {
                peer.socket.queueFrame(
                    net::MsgType::ActionResult,
                    net::encodeActionResult({req.requestId, ActionError::InvalidArgument, 0, walletReason}));
                break;
            }

            net::MarketUpdateMsg upd;
            const ActionError err =
                store_.executeMarketTrade(req.planet, req.commodityId, req.quantity, req.isBuy, peer.name, now, upd,
                                          total, msg, bonus);
            if (err == ActionError::Ok) {
                broadcastMarketUpdate(req.planet, upd, &peer);
                if (req.quantity > 0) {
                    advanceCommunityEvent(CommunityGoalKind::TradeVolume, uint32_t(req.quantity));
                }
            } else {
                // Market mutation failed after wallet adjustment: roll back the wallet trade.
                std::string rollbackReason;
                store_.executeAuthoritativeTrade(peer.playerId, req.planet, req.commodityId, req.quantity, !req.isBuy,
                                                 total, nullptr, &rollbackReason);
                if (err == ActionError::OutOfBounds) {
                    net::MarketSnapshotMsg snap;
                    std::string snapMsg;
                    if (store_.loadMarketSnapshot(req.planet, now, snap, snapMsg) == ActionError::Ok) {
                        peer.socket.queueFrame(net::MsgType::MarketSnapshot, net::encodeMarketSnapshot(snap));
                    }
                }
            }
            peer.socket.queueFrame(net::MsgType::ActionResult,
                                   net::encodeActionResult({req.requestId, err, uint64_t(std::max<int64_t>(0, total)), msg}));
            if (err == ActionError::Ok) sendWalletSync(peer, wallet);      // after the answer, as for AccountAction
            break;
        }
        case net::MsgType::CoopBeacon: {
            net::CoopBeaconMsg req;
            if (!net::decodeCoopBeacon(p, n, req)) return;
            const uint64_t now = nowMs();
            if (peer.lastCoopBeaconMs != 0 && now >= peer.lastCoopBeaconMs && (now - peer.lastCoopBeaconMs) < kCoopBeaconRateLimitMs) {
                break;
            }
            peer.lastCoopBeaconMs = now;
            req.senderId = peer.playerId;
            req.senderName = peer.name;
            req.senderRank = peer.explorerRank;
            if (req.ttlSeconds == 0) req.ttlSeconds = net::kDefaultCoopBeaconTtlSec;
            else req.ttlSeconds = std::min(req.ttlSeconds, net::kMaxCoopBeaconTtlSec);
            if (req.label.size() > kMaxTitleLen) req.label.resize(kMaxTitleLen);

            const std::vector<uint8_t> payload = net::encodeCoopBeacon(req);
            net::encodeFrameInto(net::MsgType::CoopBeacon, payload.data(), payload.size(), frameBuf_);
            for (auto& other : peers_) {
                if (!other->dead && other->handshaked) {
                    other->socket.queueRawFrame(frameBuf_.data(), frameBuf_.size());
                }
            }
            break;
        }
        case net::MsgType::OnlineRosterRequest: {
            net::OnlineRosterRequestMsg req;
            if (!net::decodeOnlineRosterRequest(p, n, req)) return;
            sendOnlineRoster(peer, req.maxEntries);
            break;
        }
        case net::MsgType::VisitorRefuel: {
            net::VisitorRefuelMsg req;
            if (!net::decodeVisitorRefuel(p, n, req)) return;
            if (req.parcelId == 0 || req.ownerId == 0 || req.ownerId == peer.playerId || peer.zone.planetKey() != req.planet) return;
            std::string msg;
            if (store_.validateVisitorRefuel(req.planet, req.parcelId, req.ownerId, msg) != ActionError::Ok) return;
            const uint64_t now = nowMs();
            // One for the outpost, whoever comes: a visitor who leaves and joins as somebody else gives no more.
            const ParcelId key = req.parcelId;
            constexpr uint64_t kCooldownMs = build::kVisitorRefuelCooldownSec * 1000ull;
            if (const auto it = visitorRefuelCooldownMs_.find(key); it != visitorRefuelCooldownMs_.end()) {
                if (now >= it->second && (now - it->second) < kCooldownMs) return;
            }
            visitorRefuelCooldownMs_[key] = now;
            WalletState ownerWallet;
            const bool credited = store_.adjustWallet(req.ownerId, build::kVisitorRefuelTipCredits, 0.0, &ownerWallet);
            for (auto& other : peers_) {
                if (!other->dead && other->handshaked && other->playerId == req.ownerId) {
                    net::VisitorTipMsg tip;
                    tip.planet = req.planet;
                    tip.parcelId = req.parcelId;
                    tip.visitorName = peer.name;
                    tip.tipCredits = build::kVisitorRefuelTipCredits;
                    other->socket.queueFrame(net::MsgType::VisitorTip, net::encodeVisitorTip(tip));
                    if (credited) sendWalletSync(*other, ownerWallet);
                    break;
                }
            }
            break;
        }
        case net::MsgType::SetParcelPolicy: {
            net::SetParcelPolicyMsg req;
            if (!net::decodeSetParcelPolicy(p, n, req)) return;
            std::string msg;
            const ActionError err = store_.setParcelPolicy(req.planet, peer.playerId, req.parcelId, req.accessPolicy, msg);
            peer.socket.queueFrame(net::MsgType::ActionResult, net::encodeActionResult({req.requestId, err, req.parcelId, msg}));
            if (err == ActionError::Ok) {
                net::DeltaBroadcastMsg delta;
                delta.planet = req.planet;
                delta.kind = net::DeltaKind::ParcelPolicyUpdated;
                delta.policyParcelId = req.parcelId;
                delta.parcelAccessPolicy = req.accessPolicy;
                broadcastDelta(req.planet, delta);
            }
            break;
        }
        case net::MsgType::CollectOutpostYield: {
            net::CollectOutpostYieldMsg req;
            if (!net::decodeCollectOutpostYield(p, n, req)) return;
            net::OutpostYieldResultMsg res;
            store_.collectParcelYield(req.planet, peer.playerId, req.parcelId, unixNow(), res);
            res.requestId = req.requestId;
            peer.socket.queueFrame(net::MsgType::OutpostYieldResult, net::encodeOutpostYieldResult(res));
            if (res.ok && (res.creditsAwarded > 0 || res.materialsAwarded > 0.0)) {
                WalletState wallet;
                if (store_.adjustWallet(peer.playerId, res.creditsAwarded, res.materialsAwarded, &wallet)) {
                    sendWalletSync(peer, wallet);
                }
            }
            break;
        }
        case net::MsgType::SquadAction: {
            net::SquadActionMsg req;
            if (!net::decodeSquadAction(p, n, req)) return;
            net::SquadUpdateMsg res;
            res.requestId = req.requestId;
            SquadInfo info;
            std::string msg;
            switch (net::SquadOp(req.op)) {
                case net::SquadOp::Create: {
                    const ActionError err =
                        store_.createSquad(peer.playerId, peer.name, req.tag, req.name, nowMs(), info, msg);
                    res.ok = (err == ActionError::Ok);
                    if (res.ok) {
                        res.squadId = info.id;
                        res.tag = info.tag;
                        res.name = info.name;
                        res.members = std::move(info.members);
                        peer.squadTag = info.tag;
                    }
                    res.message = msg;
                    break;
                }
                case net::SquadOp::Join: {
                    const ActionError err = store_.joinSquad(peer.playerId, peer.name, req.tag, info, msg);
                    res.ok = (err == ActionError::Ok);
                    if (res.ok) {
                        res.squadId = info.id;
                        res.tag = info.tag;
                        res.name = info.name;
                        res.members = std::move(info.members);
                        peer.squadTag = info.tag;
                    }
                    res.message = msg;
                    break;
                }
                case net::SquadOp::Leave: {
                    const ActionError err = store_.leaveSquad(peer.playerId, msg);
                    res.ok = (err == ActionError::Ok);
                    if (res.ok) {
                        peer.squadTag.clear();
                    }
                    res.message = msg;
                    break;
                }
                case net::SquadOp::Info: {
                    if (store_.getPlayerSquad(peer.playerId, info)) {
                        res.ok = true;
                        res.squadId = info.id;
                        res.tag = info.tag;
                        res.name = info.name;
                        res.members = std::move(info.members);
                        res.message = "Squad [" + info.tag + "] " + info.name;
                        peer.squadTag = info.tag;
                    } else {
                        res.ok = false;
                        res.message = "You are not in a squad. Use /squad create <TAG> <Name> or /squad join <TAG>";
                        peer.squadTag.clear();
                    }
                    break;
                }
            }
            peer.socket.queueFrame(net::MsgType::SquadUpdate, net::encodeSquadUpdate(res));
            break;
        }
        default: break;
    }
}

void GameServer::broadcastGlobalChat(const ChatMessage& msg) {
    const std::vector<uint8_t> payload = net::encodeChatRecv(msg);
    net::encodeFrameInto(net::MsgType::ChatRecv, payload.data(), payload.size(), frameBuf_);
    for (auto& other : peers_) {
        if (!other->dead && other->handshaked) {
            other->socket.queueRawFrame(frameBuf_.data(), frameBuf_.size());
        }
    }
}

void GameServer::broadcastToSystem(const ZoneKey& zone, net::MsgType type, const uint8_t* payload, size_t payloadLen, PlayerId excludeId) {
    if (!zone.inSystem) return;
    const auto it = zonePeers_.find(systemKeyOf(zone));
    if (it == zonePeers_.end() || it->second.empty()) return;
    net::encodeFrameInto(type, payload, payloadLen, frameBuf_);
    for (Peer* other : it->second) {
        if (other->dead || !other->handshaked) continue;
        if (excludeId != 0 && other->playerId == excludeId) continue;
        other->socket.queueRawFrame(frameBuf_.data(), frameBuf_.size());
    }
}

void GameServer::broadcastToSystem(const ZoneKey& zone, net::MsgType type, const std::vector<uint8_t>& payload, PlayerId excludeId) {
    broadcastToSystem(zone, type, payload.data(), payload.size(), excludeId);
}

void GameServer::broadcastDelta(const PlanetKey& planet, const net::DeltaBroadcastMsg& delta) {
    const auto it = planetPeers_.find(planet);
    if (it == planetPeers_.end() || it->second.empty()) return;
    const std::vector<uint8_t> payload = net::encodeDeltaBroadcast(delta);
    net::encodeFrameInto(net::MsgType::DeltaBroadcast, payload.data(), payload.size(), frameBuf_);
    for (Peer* other : it->second) {
        if (!other->dead && other->handshaked) {
            other->socket.queueRawFrame(frameBuf_.data(), frameBuf_.size());
        }
    }
}

void GameServer::broadcastMarketUpdate(const PlanetKey& planet, const net::MarketUpdateMsg& update, Peer* ensurePeer) {
    const std::vector<uint8_t> payload = net::encodeMarketUpdate(update);
    net::encodeFrameInto(net::MsgType::MarketUpdate, payload.data(), payload.size(), frameBuf_);
    bool sentToEnsure = false;
    if (const auto it = planetPeers_.find(planet); it != planetPeers_.end()) {
        for (Peer* other : it->second) {
            if (!other->dead && other->handshaked) {
                other->socket.queueRawFrame(frameBuf_.data(), frameBuf_.size());
                if (other == ensurePeer) sentToEnsure = true;
            }
        }
    }
    if (ensurePeer && !sentToEnsure && !ensurePeer->dead && ensurePeer->handshaked) {
        ensurePeer->socket.queueRawFrame(frameBuf_.data(), frameBuf_.size());
    }
}

void GameServer::sendWorld(Peer& peer) {
    const std::vector<GateRecord> gates = store_.ledger().gates();
    const std::vector<TakenRecord> taken = store_.ledger().takenNow(unixNow());
    constexpr size_t kStep = net::kWorldUpdateRecords;
    for (size_t i = 0; i < std::max(gates.size(), taken.size()); i += kStep) {
        net::WorldUpdateMsg m;
        for (size_t k = i; k < std::min(i + kStep, gates.size()); ++k) m.gates.push_back(gates[k]);
        for (size_t k = i; k < std::min(i + kStep, taken.size()); ++k) m.taken.push_back(taken[k]);
        peer.worldToSend.push_back(net::encodeWorldUpdate(m));
    }
}

void GameServer::broadcastWorld(const net::WorldUpdateMsg& update) {
    const std::vector<uint8_t> payload = net::encodeWorldUpdate(update);
    net::encodeFrameInto(net::MsgType::WorldUpdate, payload.data(), payload.size(), frameBuf_);
    for (auto& other : peers_) {
        if (other->dead || !other->handshaked) continue;
        if (other->worldToSend.empty()) other->socket.queueRawFrame(frameBuf_.data(), frameBuf_.size());
        else other->worldToSend.push_back(payload);
    }
}

void GameServer::sendDiscovery(Peer& peer, const DiscoveryRecord& discovery) {
    net::DeltaBroadcastMsg delta;
    delta.planet = discovery.planet;
    delta.kind = net::DeltaKind::DiscoveryAdded;
    delta.discovery = discovery;
    peer.socket.queueFrame(net::MsgType::DeltaBroadcast, net::encodeDeltaBroadcast(delta));
}

void GameServer::sendDirectory(Peer& peer, uint32_t maxEntries) {
    std::unordered_map<PlanetKey, uint32_t, PlanetKeyHash> onlineByPlanet;
    for (const auto& p : peers_) {
        if (!p->dead && p->handshaked && p->zone.inSystem && p->zone.planet >= 0) {
            ++onlineByPlanet[p->zone.planetKey()];
        }
    }

    net::DirectoryResponseMsg resp;
    BeaconRecord hub;
    hub.code = "HUB";
    hub.planet = hubPlanet_;
    hub.title = "Ground Zero Hub";
    hub.ownerName = "Universe";
    if (auto it = onlineByPlanet.find(hubPlanet_); it != onlineByPlanet.end()) hub.onlineCount = it->second;
    resp.entries.push_back(std::move(hub));

    if (maxEntries > 1) {
        std::vector<BeaconRecord> beacons = store_.listBeacons(maxEntries - 1);
        for (BeaconRecord& b : beacons) {
            if (auto it = onlineByPlanet.find(b.planet); it != onlineByPlanet.end()) b.onlineCount = it->second;
            resp.entries.push_back(std::move(b));
        }
        std::sort(resp.entries.begin() + 1, resp.entries.end(), [](const BeaconRecord& a, const BeaconRecord& b) {
            if (a.onlineCount != b.onlineCount) return a.onlineCount > b.onlineCount;
            if (a.visits != b.visits) return a.visits > b.visits;
            return a.code < b.code;
        });
    }

    peer.socket.queueFrame(net::MsgType::DirectoryResponse, net::encodeDirectoryResponse(resp));
}

void GameServer::sendOnlineRoster(Peer& peer, uint32_t maxEntries) {
    net::OnlineRosterResponseMsg resp;
    resp.players.reserve(peers_.size());
    for (const auto& p : peers_) {
        if (p->dead || !p->handshaked) continue;
        net::OnlinePlayerEntry entry;
        entry.playerId = p->playerId;
        entry.playerName = p->name;
        entry.explorerRank = p->explorerRank;
        entry.zone = p->zone;
        entry.planet = p->zone.planetKey();
        entry.onFoot = p->onFoot;
        entry.squadTag = p->squadTag;
        resp.players.push_back(std::move(entry));
    }
    std::sort(resp.players.begin(), resp.players.end(), [](const net::OnlinePlayerEntry& a, const net::OnlinePlayerEntry& b) {
        if (a.explorerRank != b.explorerRank) return a.explorerRank > b.explorerRank;
        if (a.playerName != b.playerName) return a.playerName < b.playerName;
        return a.playerId < b.playerId;
    });
    const size_t limit = maxEntries == 0 ? 64u : std::min<size_t>(maxEntries, 256u);
    if (resp.players.size() > limit) resp.players.resize(limit);
    peer.socket.queueFrame(net::MsgType::OnlineRosterResponse, net::encodeOnlineRosterResponse(resp));
}

void GameServer::sendCommunityEvent(Peer& peer, bool justCompleted) {
    net::CommunityEventSyncMsg msg;
    msg.cycleId = communityEvent_.cycleId;
    msg.kind = uint8_t(communityEvent_.kind);
    msg.progress = communityEvent_.progress;
    msg.target = communityEvent_.target;
    msg.rewardCredits = communityEvent_.rewardCredits;
    msg.rewardXp = communityEvent_.rewardXp;
    msg.justCompleted = justCompleted;
    msg.title = communityEvent_.title;
    peer.socket.queueFrame(net::MsgType::CommunityEventSync, net::encodeCommunityEventSync(msg));
}

void GameServer::broadcastCommunityEvent(bool justCompleted) {
    net::CommunityEventSyncMsg msg;
    msg.cycleId = communityEvent_.cycleId;
    msg.kind = uint8_t(communityEvent_.kind);
    msg.progress = communityEvent_.progress;
    msg.target = communityEvent_.target;
    msg.rewardCredits = communityEvent_.rewardCredits;
    msg.rewardXp = communityEvent_.rewardXp;
    msg.justCompleted = justCompleted;
    msg.title = communityEvent_.title;
    const std::vector<uint8_t> payload = net::encodeCommunityEventSync(msg);
    net::encodeFrameInto(net::MsgType::CommunityEventSync, payload.data(), payload.size(), frameBuf_);
    for (auto& other : peers_) {
        if (!other->dead && other->handshaked) {
            other->socket.queueRawFrame(frameBuf_.data(), frameBuf_.size());
        }
    }
}

void GameServer::advanceCommunityEvent(CommunityGoalKind actionKind, uint32_t amount) {
    if (amount == 0 || communityEvent_.kind != actionKind) return;
    const int64_t completedRewardCredits = communityEvent_.rewardCredits;
    const bool completed = contributeCommunityEvent(communityEvent_, actionKind, amount);
    std::string err;
    store_.saveCommunityEvent(communityEvent_, err);
    broadcastCommunityEvent(completed);
    if (completed && completedRewardCredits > 0) {
        for (auto& other : peers_) {
            if (!other->dead && other->handshaked) {
                WalletState wallet;
                if (store_.adjustWallet(other->playerId, completedRewardCredits, 0.0, &wallet)) {
                    sendWalletSync(*other, wallet);
                }
            }
        }
    }
}

void GameServer::sendWalletSync(Peer& peer, const WalletState& wallet) {
    net::WalletSyncMsg msg;
    msg.credits = wallet.credits;
    msg.materials = wallet.materials;
    msg.cargo = wallet.cargo;
    msg.cores = wallet.cores;
    msg.rare = wallet.rare.counts;
    msg.upgrades = wallet.upgrades;
    msg.contract = wallet.contract;
    msg.tradeLinks = wallet.tradeLinks;
    peer.socket.queueFrame(net::MsgType::WalletSync, net::encodeWalletSync(msg));
}

// ---- Accounts ------------------------------------------------------------------------------------

bool GameServer::mayTry(const std::string& who) const {
    const auto it = tries_.find(who);
    return it == tries_.end() || nowMs() >= it->second.untilMs;
}

void GameServer::countTry(const std::string& who, int allowed) {
    Tries& t = tries_[who];
    const uint64_t now = nowMs();
    if (now - t.lastMs > 3600'000ull) t.failed = 0;
    t.lastMs = now;
    // Half a minute, then twice as long each time, up to a quarter of an hour.
    if (++t.failed >= allowed) t.untilMs = now + (30'000ull << std::min(t.failed - allowed, 5));
}

void GameServer::takeBackTry(const std::string& who, int allowed) {
    const auto it = tries_.find(who);
    if (it == tries_.end()) return;
    if (--it->second.failed < allowed) it->second.untilMs = 0;
    if (it->second.failed <= 0) tries_.erase(it);
}

// The password was reset or changed: a machine that is no longer known as this pilot stops being him,
// even while it plays. Whoever runs the server resets it from another process, so the database is asked.
void GameServer::dropForgottenMachines() {
    if (nowMs() - machinesCheckedMs_ < 2000) return;
    machinesCheckedMs_ = nowMs();
    for (auto& p : peers_) {
        if (p->dead || !p->handshaked || p->token.empty() || store_.tokenHolder(p->token) == p->playerId) continue;
        p->socket.queueFrame(net::MsgType::ActionResult, net::encodeActionResult({0, ActionError::PermissionDenied, 0, "the password was changed: sign in again"}));
        p->socket.flushSend();
        p->dead = true;
    }
}

void GameServer::answerSign(Peer& peer, uint32_t requestId, ActionError error, const std::string& why, uint64_t detail) {
    peer.socket.queueFrame(net::MsgType::ActionResult, net::encodeActionResult({requestId, error, detail, why}));
}

void GameServer::sign(Peer& peer, net::AccountSignMsg& request) {
    auto refuse = [&](ActionError error, const std::string& why, uint64_t detail = 0) { answerSign(peer, request.requestId, error, why, detail); };
    if (peer.signing) return refuse(ActionError::QuotaExceeded, "one thing at a time");
    const std::string own = store_.loginOf(peer.playerId);
    request.login = net::accountLogin(request.login);
    SignJob job;
    job.peer = peer.serial;
    job.playerId = peer.playerId;
    std::string login = own;      // whose password is tried
    switch (request.op) {
        case net::SignOp::SignOut:
            if (own.empty()) return refuse(ActionError::PermissionDenied, "this pilot has no account: he would be lost");
            if (!store_.forgetToken(peer.token)) return refuse(ActionError::InternalError, "the server cannot do it now");
            peer.token.clear();
            return answerSign(peer, request.requestId, ActionError::Ok, {});
        case net::SignOp::Create:
            if (!own.empty()) return refuse(ActionError::AlreadyExists, "this pilot has an account already");
            if (request.login.empty()) return refuse(ActionError::InvalidArgument, "a login has 3 to 24 letters without accents, digits, - or _");
            if (const std::string problem = net::passwordProblem(request.password, request.login); !problem.empty()) return refuse(ActionError::InvalidArgument, problem);
            if (!mayTry("from " + peer.network)) return refuse(ActionError::QuotaExceeded, "too many tries: wait a few minutes");
            if (store_.findAccount(request.login)) {
                countTry("from " + peer.network, kTriesFromOnePlace);
                return refuse(ActionError::AlreadyExists, "this login is taken");
            }
            break;
        case net::SignOp::SignIn: {
            if (peer.token.empty()) return refuse(ActionError::PermissionDenied, "this game keeps no identity: a guest cannot sign in");
            if (!own.empty()) return refuse(ActionError::AlreadyExists, "sign out first");
            login = request.login;
            const std::optional<WorldStore::Account> account = store_.findAccount(login);
            if (account) job.account = account->playerId;
            // A login nobody has takes as long to refuse as a wrong password, and is refused alike.
            static const std::string nobody = net::hashPassword(net::randomHex(16));
            job.kept = account ? account->password : nobody;
            break;
        }
        case net::SignOp::ChangePassword: {
            const std::optional<WorldStore::Account> account = store_.findAccount(own);
            if (!account) return refuse(ActionError::PermissionDenied, "this pilot has no account");
            if (const std::string problem = net::passwordProblem(request.newPassword, own); !problem.empty()) return refuse(ActionError::InvalidArgument, problem);
            job.account = account->playerId;
            job.kept = account->password;
            break;
        }
    }
    if (!mayTry("from " + peer.network) || (!job.kept.empty() && !mayTry("login " + login))) {
        return refuse(ActionError::QuotaExceeded, "too many tries: wait a few minutes");
    }
    if (signJobs_.size() >= kMostSignJobs) return refuse(ActionError::QuotaExceeded, "the server is busy: try again");
    if (request.op == net::SignOp::ChangePassword) request.login = own;
    countTry("from " + peer.network, kTriesFromOnePlace);
    if (!job.kept.empty()) countTry("login " + login, kTriesForOneLogin);
    job.network = peer.network;
    job.request = std::move(request);
    peer.signing = true;
    signJobs_.push_back(std::move(job));
}

void GameServer::stepSigning() {
    if (signing_.valid()) {
        if (signing_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
        finishSigning(signJob_, signing_.get());
        signJob_ = {};
    }
    // Those who have left without waiting are not worth the work.
    auto gone = [&](const SignJob& job) {
        return std::none_of(peers_.begin(), peers_.end(), [&](const auto& p) { return p->serial == job.peer && !p->dead; });
    };
    while (!signJobs_.empty() && gone(signJobs_.front())) signJobs_.pop_front();
    if (signJobs_.empty()) return;
    signJob_ = std::move(signJobs_.front());
    signJobs_.pop_front();
    signing_ = std::async(std::launch::async, [kept = signJob_.kept, request = signJob_.request] {
        SignResult result;
        result.matches = kept.empty() || net::checkPassword(request.password, kept);
        if (request.op == net::SignOp::Create) result.made = net::hashPassword(request.password);
        if (request.op == net::SignOp::ChangePassword && result.matches) result.made = net::hashPassword(request.newPassword);
        return result;
    });
}

void GameServer::finishSigning(const SignJob& job, const SignResult& result) {
    const auto it = std::find_if(peers_.begin(), peers_.end(), [&](const auto& p) { return p->serial == job.peer; });
    Peer* peer = it != peers_.end() && !(*it)->dead ? it->get() : nullptr;
    const net::AccountSignMsg& request = job.request;
    if (peer) peer->signing = false;
    if (!result.matches) {
        if (peer) answerSign(*peer, request.requestId, ActionError::PermissionDenied, request.op == net::SignOp::SignIn ? "wrong login or password" : "wrong password");
        return;
    }
    if (request.op != net::SignOp::Create) {      // nobody needs many accounts: those stay counted
        tries_.erase("login " + request.login);
        takeBackTry("from " + job.network, kTriesFromOnePlace);
    }
    if (!peer) return;
    ActionError error = ActionError::InternalError;
    std::string why = "the server cannot do it now";
    uint64_t detail = 0;
    switch (request.op) {
        case net::SignOp::Create:
            if (!result.made.empty()) error = store_.createAccount(job.playerId, request.login, result.made, unixNow(), why);
            break;
        case net::SignOp::ChangePassword:
            // It may have been reset while the old one was being checked.
            if (const auto account = store_.findAccount(request.login); !account || account->password != job.kept) {
                error = ActionError::PermissionDenied;
                why = "wrong password";
            } else if (store_.setPassword(job.account, result.made) && store_.forgetOtherTokens(job.account, peer->token)) error = ActionError::Ok;
            break;
        case net::SignOp::SignIn:
            // The password may have been changed while this one was being checked.
            if (const auto account = store_.findAccount(request.login); !account || account->password != job.kept) {
                error = ActionError::PermissionDenied;
                why = "wrong login or password";
            } else if (!request.leavePilot && store_.loginOf(job.playerId).empty() && store_.hasProgress(job.playerId)) {
                error = ActionError::PermissionDenied;
                why = "the pilot who is playing has no account and would be lost";
                detail = net::kPilotWouldBeLost;
            } else if (store_.bindToken(peer->token, job.account, unixNow())) {
                peer->token.clear();      // this connection is not that pilot's yet: the next one is
                error = ActionError::Ok;
            }
            break;
        case net::SignOp::SignOut: break;
    }
    answerSign(*peer, request.requestId, error, error == ActionError::Ok ? std::string() : why, detail);
}

}  // namespace wx::server
