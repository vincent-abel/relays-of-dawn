#include "game/net_session.h"

#include <algorithm>
#include <cstdio>

namespace wx {

bool NetSession::connect(const std::string& host, uint16_t port, const std::string& playerName, uint8_t explorerRank,
                         const std::string& token) {
    disconnect();
    serverHost_ = host;
    playerName_ = playerName;
    client_ = std::make_unique<net::NetClient>();
    lastState_ = net::ConnectionState::Disconnected;
    client_->checkServersWith([this](const std::string& key, std::string& known, std::string& error) { return host_.serverKey(key, known, error); });
    std::string err;
    if (client_->connect(host, port, playerName, 0, err, explorerRank, token)) return true;
    host_.notify("Offline: " + err);
    return false;
}

void NetSession::disconnect() {
    if (!client_) return;
    close();
    host_.notify("Disconnected");
}

void NetSession::close() {
    if (!client_) return;
    client_->disconnect();
    client_.reset();
    login_.clear();
    dropRequests();
    publishRequests_.clear();
    names_.clear();
    directory_.clear();
    leaderboard_.clear();
    onlineRoster_.clear();
    squadId_ = 0;
    squadTag_.clear();
    squadName_.clear();
    squadMembers_.clear();
}

std::string NetSession::status() const {
    if (!client_) return "offline";
    switch (client_->state()) {
        case net::ConnectionState::Connected: return "connected";
        case net::ConnectionState::Connecting: return "connecting...";
        default: return "not connected";
    }
}

std::vector<RemotePlayerState> NetSession::remotePlayers() const {
    if (!online()) return {};
    return client_->remotePlayers();
}

void NetSession::resubscribe() {
    subscribed_ = false;
    subscribedPlanet_ = {};
}

// ---- Each frame ----------------------------------------------------------------------------------

void NetSession::update(double dt, const NetSituation& at) {
    if (!client_) return;
    client_->poll(dt);
    const net::ConnectionState st = client_->state();
    if (st != lastState_) {
        if (st == net::ConnectionState::Connected) {
            login_ = client_->login();
            host_.notify("Connected to " + serverHost_ + " as " + playerName_);
            host_.worldBegins();
            client_->requestDirectory(kDirectoryEntries);
            if (directoryOpen_ && directoryTab_ == DirectoryTab::Discoverers) requestLeaderboard();
            if (directoryOpen_ && directoryTab_ == DirectoryTab::Online) requestOnlineRoster();
            subscribed_ = false;
        } else if (st == net::ConnectionState::Failed) {
            host_.notify("Server disconnected: " + client_->lastError());
        } else if (st == net::ConnectionState::Disconnected && lastState_ == net::ConnectionState::Connected) {
            // It says why in its last words, which answer nothing that was asked.
            std::string why;
            for (const net::ActionResultMsg& r : client_->drainActionResults())
                if (r.requestId == 0 && r.error != ActionError::Ok) why = r.message;
            host_.notify(why.empty() ? std::string("Server disconnected") : "Server disconnected: " + why);
        }
        if (lastState_ == net::ConnectionState::Connected) dropRequests();
        lastState_ = st;
    }
    if (st != net::ConnectionState::Connected) return;

    if (const std::optional<PlanetKey> cur = at.planet()) {
        if (!subscribed_ || subscribedPlanet_ != *cur) {
            client_->subscribePlanet(*cur);
            client_->queryMarket(*cur);
            subscribed_ = true;
            subscribedPlanet_ = *cur;
        }
    }
    sendState(dt, at);
    receive(at);
}

// Where the player is, fifteen times a second.
void NetSession::sendState(double dt, const NetSituation& at) {
    sendAccum_ += dt;
    if (sendAccum_ < 1.0 / 15.0) return;
    sendAccum_ = 0.0;
    RemotePlayerState ps = at.self;
    std::snprintf(ps.name, sizeof(ps.name), "%s", at.playerName.c_str());
    client_->sendPlayerState(ps);
}

// GCC 15 reports the copy of a discovery's strings as maybe uninitialized once inlined here (a false
// positive of its inliner); the value is fully built before it is copied.
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wmaybe-uninitialized"
#endif
void NetSession::receive(const NetSituation& at) {
    for (const net::GateEventMsg& e : client_->drainGateEvents()) host_.gateEvent(e);
    for (ChatMessage& m : client_->drainChat()) addChatLine(m.senderName, m.text, m.global, m.senderRank, m.squadTag);
    for (const net::WorldUpdateMsg& m : client_->drainWorldUpdates()) {
        for (const GateRecord& g : m.gates) host_.gateChanged(g);
        for (const TakenRecord& t : m.taken) host_.resourceTaken(t);
    }
    // What is kept of the planet the ship is near, and of the others (left behind since) only the name.
    const std::optional<PlanetKey> planet = at.planet();
    for (const net::PlanetSnapshotMsg& snap : client_->drainSnapshots()) {
        if (snap.hasDiscovery) names_.insert_or_assign(snap.planet, snap.discovery);
        if (planet && snap.planet == *planet) host_.planetSnapshot(snap);
    }
    std::vector<net::DeltaBroadcastMsg> deltas = client_->drainDeltas();
    for (const net::DeltaBroadcastMsg& d : deltas)
        if (d.kind == net::DeltaKind::DiscoveryAdded) names_.insert_or_assign(d.planet, d.discovery);
    std::erase_if(deltas, [&](const net::DeltaBroadcastMsg& d) { return !planet || d.planet != *planet; });
    if (!deltas.empty()) host_.planetDeltas(deltas);
    for (const net::ActionResultMsg& r : client_->drainActionResults()) {
        // A discovery someone else published first is no failure: it is in the directory already.
        if (const auto it = std::find(publishRequests_.begin(), publishRequests_.end(), r.requestId); it != publishRequests_.end()) {
            publishRequests_.erase(it);
            if (r.error == ActionError::Ok) host_.notify(r.message);
            continue;
        }
        if (answered(r)) continue;
        if (r.error != ActionError::Ok) host_.notify("Action failed: " + r.message);
        else if (!r.message.empty()) host_.notify(r.message);
    }
    auto dirs = client_->drainDirectory();
    if (!dirs.empty()) {
        directory_ = std::move(dirs.back().entries);
        // What the directory lists was shared: its worlds are known.
        for (const BeaconRecord& b : directory_)
            if (b.planet.planet >= 0 && at.seed == client_->universeSeed()) host_.learn(b.planet);
        for (const BeaconRecord& b : directory_)
            if (!b.worldName.empty()) names_.insert_or_assign(b.planet, DiscoveryRecord{b.planet, b.worldName, b.discoveredBy, 0});
    }
    auto boards = client_->drainLeaderboards();
    if (!boards.empty()) leaderboard_ = std::move(boards.back().rows);
    for (const net::MarketSnapshotMsg& snap : client_->drainMarketSnapshots()) host_.marketSnapshot(snap);
    for (const net::MarketUpdateMsg& upd : client_->drainMarketUpdates()) host_.marketUpdate(upd);
    for (const net::CoopBeaconMsg& beacon : client_->drainCoopBeacons()) host_.coopBeacon(beacon);
    auto rosters = client_->drainOnlineRoster();
    if (!rosters.empty()) onlineRoster_ = std::move(rosters.back().players);
    for (const net::RelayCoopBonusMsg& b : client_->drainRelayCoopBonuses()) host_.relayCoopBonus(b);
    for (const net::VisitorTipMsg& tip : client_->drainVisitorTips()) host_.visitorTip(tip);
    for (const net::OutpostYieldResultMsg& y : client_->drainOutpostYieldResults()) host_.outpostYieldResult(y);
    for (const net::SquadUpdateMsg& su : client_->drainSquadUpdates()) {
        if (su.ok) {
            squadId_ = su.squadId;
            squadTag_ = su.tag;
            squadName_ = su.name;
            squadMembers_ = su.members;
            if (su.squadId != 0) {
                std::string summary = su.message.empty() ? ("Squad [" + su.tag + "] " + su.name) : su.message;
                if (!su.members.empty()) {
                    summary += " (";
                    for (size_t i = 0; i < su.members.size(); ++i) {
                        if (i > 0) summary += ", ";
                        summary += su.members[i];
                    }
                    summary += ")";
                }
                host_.notify(summary);
                addChatLine("[Squad]", summary, false);
            } else {
                const std::string msg = su.message.empty() ? "Left squad" : su.message;
                host_.notify(msg);
                addChatLine("[Squad]", msg, false);
            }
        } else {
            const std::string msg = su.message.empty() ? "Squad action failed" : su.message;
            host_.notify(msg);
            addChatLine("[Squad]", msg, false);
        }
    }
    for (const net::CommunityEventSyncMsg& ev : client_->drainCommunityEvents()) host_.communityEventSync(ev);
    for (const net::WalletSyncMsg& w : client_->drainWalletSync()) host_.walletSync(w);
}

bool NetSession::answered(const net::ActionResultMsg& r) {
    const bool ok = r.error == ActionError::Ok;
    if (sign_ && sign_->id == r.requestId) {
        const SignRequest asked = *sign_;
        sign_.reset();
        if (ok && asked.op == net::SignOp::Create) login_ = asked.login;
        host_.signAnswered(asked.op, r.error, !ok && r.createdId == net::kPilotWouldBeLost, r.message);
        return true;
    }
    for (auto it = coreRequests_.begin(); it != coreRequests_.end(); ++it) {
        if (it->first != r.requestId) continue;
        const PlanetKey gate = it->second;
        coreRequests_.erase(it);
        host_.coreAnswered(gate, ok, r.message);
        return true;
    }
    for (auto it = takeRequests_.begin(); it != takeRequests_.end(); ++it) {
        if (it->id != r.requestId) continue;
        const TakeRequest request = *it;
        takeRequests_.erase(it);
        if (!ok) host_.takeRefused(request.planet, request.resource, r.message);
        return true;
    }
    for (auto it = nameRequests_.begin(); it != nameRequests_.end(); ++it) {
        if (it->id != r.requestId) continue;
        if (ok) {
            names_.insert_or_assign(it->planet, DiscoveryRecord{it->planet, it->name, playerName_, 0});
            // The directory shown has changed with it.
            if (directoryOpen_) setDirectoryOpen(true, directoryTab_);
        }
        nameRequests_.erase(it);
        host_.notify(ok ? r.message : "Not named: " + r.message);
        return true;
    }
    for (auto it = marketTradeRequests_.begin(); it != marketTradeRequests_.end(); ++it) {
        if (it->id != r.requestId) continue;
        const MarketTradeRequest req = *it;
        marketTradeRequests_.erase(it);
        host_.marketTradeAnswered(req.planet, req.commodity, req.quantity, req.isBuy, ok,
                                  int64_t(r.createdId), r.message);
        return true;
    }
    for (auto it = accountRequests_.begin(); it != accountRequests_.end(); ++it) {
        if (it->requestId != r.requestId) continue;
        net::AccountActionMsg action = *it;
        if (action.kind == net::AccountActionKind::MineDeposit) action.units = double(r.createdId) / net::kLeftScale;
        accountRequests_.erase(it);
        host_.accountAnswered(action, ok, r.message);
        return true;
    }
    return false;
}

void NetSession::dropRequests() {
    const std::string why = "the connection to the server was lost";
    // Taken out first: the game may ask for something else while it is told.
    for (const auto& [id, gate] : std::exchange(coreRequests_, {})) host_.coreAnswered(gate, false, why);
    for (const TakeRequest& t : std::exchange(takeRequests_, {})) host_.takeRefused(t.planet, t.resource, why);
    for (const MarketTradeRequest& m : std::exchange(marketTradeRequests_, {})) {
        host_.marketTradeAnswered(m.planet, m.commodity, m.quantity, m.isBuy, false, 0, why);
    }
    for (const net::AccountActionMsg& a : std::exchange(accountRequests_, {})) host_.accountAnswered(a, false, why);
    if (const std::optional<SignRequest> asked = std::exchange(sign_, std::nullopt)) host_.signAnswered(asked->op, ActionError::InternalError, false, why);
    nameRequests_.clear();
}

bool applyPlanetDelta(const net::DeltaBroadcastMsg& d, std::optional<DiscoveryRecord>& discovery,
                      std::vector<ParcelRecord>& parcels, std::vector<StructureRecord>& structures) {
    switch (d.kind) {
        case net::DeltaKind::DiscoveryAdded:
            discovery = d.discovery;
            return false;
        case net::DeltaKind::ParcelAdded:
            if (std::any_of(parcels.begin(), parcels.end(), [&](const ParcelRecord& p) { return p.id == d.parcel.id; })) return false;
            parcels.push_back(d.parcel);
            return true;
        case net::DeltaKind::StructureAdded:
            if (std::any_of(structures.begin(), structures.end(), [&](const StructureRecord& s) { return s.id == d.structure.id; })) return false;
            structures.push_back(d.structure);
            return true;
        case net::DeltaKind::StructureRemoved:
            return std::erase_if(structures, [&](const StructureRecord& s) { return s.id == d.removedStructureId; }) != 0;
        case net::DeltaKind::ParcelStyleUpdated:
            for (ParcelRecord& p : parcels) {
                if (p.id == d.styledParcelId) {
                    if (p.style == d.parcelStyle) return false;
                    p.style = d.parcelStyle;
                    return true;
                }
            }
            return false;
        case net::DeltaKind::ParcelPolicyUpdated:
            for (ParcelRecord& p : parcels) {
                if (p.id == d.policyParcelId) {
                    if (p.accessPolicy == d.parcelAccessPolicy) return false;
                    p.accessPolicy = d.parcelAccessPolicy;
                    return true;
                }
            }
            return false;
    }
    return false;
}
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic pop
#endif

// ---- Requests ------------------------------------------------------------------------------------

void NetSession::claimParcel(const PlanetKey& planet, const std::string& title, const dvec3& anchorDir, double anchorHeightKm,
                             float radiusM, uint32_t flags, uint8_t style) {
    if (online()) client_->claimParcel(planet, title, anchorDir, anchorHeightKm, radiusM, flags, style);
}

void NetSession::setParcelStyle(const PlanetKey& planet, ParcelId parcelId, uint8_t style) {
    if (online()) client_->setParcelStyle(planet, parcelId, style);
}

void NetSession::setParcelPolicy(const PlanetKey& planet, ParcelId parcelId, uint8_t accessPolicy) {
    if (online()) client_->setParcelPolicy(planet, parcelId, accessPolicy);
}

uint32_t NetSession::collectOutpostYield(const PlanetKey& planet, ParcelId parcelId) {
    return online() ? client_->collectOutpostYield(planet, parcelId) : 0;
}

void NetSession::placeStructure(const PlanetKey& planet, const StructureRecord& structure) {
    if (online()) client_->placeStructure(planet, structure);
}

void NetSession::removeStructure(const PlanetKey& planet, StructureId id) {
    if (online()) client_->removeStructure(planet, id);
}

void NetSession::sendGateEvent(const net::GateEventMsg& event) {
    if (online()) client_->sendGateEvent(event);
}

void NetSession::publishScan(const PlanetKey& planet) {
    if (!online()) return;
    if (const uint32_t id = client_->publishScan(planet)) publishRequests_.push_back(id);
}

bool NetSession::installCore(const PlanetKey& gate) {
    const uint32_t id = online() ? client_->installCore(gate) : 0;
    if (id) coreRequests_.emplace_back(id, gate);
    return id != 0;
}

bool NetSession::takeResource(const PlanetKey& planet, uint32_t resource) {
    const uint32_t id = online() ? client_->takeResource(planet, resource) : 0;
    if (id) takeRequests_.push_back({id, planet, resource});
    return id != 0;
}

void NetSession::queryMarket(const PlanetKey& planet) {
    if (online()) client_->queryMarket(planet);
}

bool NetSession::marketTrade(const PlanetKey& planet, Commodity commodity, int quantity, bool isBuy) {
    const uint32_t id = online() ? client_->marketTrade(planet, uint8_t(commodity), int32_t(quantity), isBuy) : 0;
    if (id) marketTradeRequests_.push_back({id, planet, commodity, quantity, isBuy});
    return id != 0;
}

bool NetSession::accountAction(const net::AccountActionMsg& action) {
    const uint32_t id = online() ? client_->accountAction(action) : 0;
    if (id) accountRequests_.emplace_back(action).requestId = id;
    return id != 0;
}

bool NetSession::sign(const net::AccountSignMsg& request) {
    if (sign_ || !online()) return false;
    const uint32_t id = client_->accountSign(request);
    if (id) sign_ = SignRequest{id, request.op, net::accountLogin(request.login)};
    return id != 0;
}

bool NetSession::accountPending(net::AccountActionKind kind) const {
    return std::any_of(accountRequests_.begin(), accountRequests_.end(), [&](const net::AccountActionMsg& a) { return a.kind == kind; });
}

bool NetSession::sendCoopBeacon(const net::CoopBeaconMsg& beacon) {
    if (!online()) return false;
    return client_->sendCoopBeacon(beacon);
}

void NetSession::sendVisitorRefuel(const PlanetKey& planet, ParcelId parcelId, PlayerId ownerId) {
    if (online()) client_->sendVisitorRefuel(planet, parcelId, ownerId);
}

uint32_t NetSession::sendSquadAction(net::SquadOp op, const std::string& tag, const std::string& name) {
    return online() ? client_->sendSquadAction(op, tag, name) : 0;
}

void NetSession::nameWorld(const PlanetKey& planet, const std::string& name) {
    if (!online()) return;
    const std::string clean = cleanWorldName(name);
    if (const uint32_t id = client_->claimPlanet(planet, clean)) nameRequests_.push_back({id, planet, clean});
}

const DiscoveryRecord* NetSession::nameOf(const PlanetKey& planet) const {
    const auto it = names_.find(planet);
    return it == names_.end() ? nullptr : &it->second;
}

// ---- The chat ------------------------------------------------------------------------------------

void NetSession::openChat() {
    chatInput_ = true;
    chatDraft_.clear();
}

void NetSession::type(uint32_t codepoint) {
    if (codepoint >= 32 && codepoint <= 126 && chatDraft_.size() < kMaxChatLen) chatDraft_ += char(codepoint);
}

void NetSession::erase() {
    if (!chatDraft_.empty()) chatDraft_.pop_back();
}

void NetSession::cancelChat() {
    chatInput_ = false;
    chatDraft_.clear();
}

void NetSession::sendChat(const NetSituation& at) {
    submit(at);
    cancelChat();
}

void NetSession::submit(const NetSituation& at) {
    if (chatDraft_.empty()) return;
    const bool on = online();
    if (chatDraft_.rfind("/g ", 0) == 0) {
        const std::string msg = chatDraft_.substr(3);
        if (!msg.empty()) {
            if (on) client_->sendChat(true, at.zone, msg);
            else addChatLine(at.playerName, msg, true, at.self.explorerRank);
        }
        return;
    }
    if (chatDraft_.rfind("/claim ", 0) == 0) {
        const std::string name = cleanWorldName(chatDraft_.substr(7));
        const std::optional<PlanetKey> planet = at.planet();
        if (!planet) {
            host_.notify("Fly near a planet to claim it");
            return;
        }
        if (name.empty()) {
            host_.notify("Usage: /claim <planet name>, of letters, digits, spaces and hyphens");
            return;
        }
        if (on) {
            nameWorld(*planet, name);
            host_.notify("Claiming planet as " + name);
        } else {
            host_.namePlanet(DiscoveryRecord{*planet, name, at.playerName, 0});
        }
        return;
    }
    if (chatDraft_.rfind("/parcel", 0) == 0) {
        std::string title;
        if (chatDraft_.size() > 8 && chatDraft_[7] == ' ') title = chatDraft_.substr(8);
        host_.claimParcel(title);
        return;
    }
    if (chatDraft_ == "/squad" || chatDraft_.rfind("/squad ", 0) == 0) {
        if (!on) {
            host_.notify("Connect to a server to use /squad commands");
            return;
        }
        std::string args = chatDraft_.size() > 6 ? chatDraft_.substr(6) : std::string();
        auto trim = [](const std::string& s) -> std::string {
            size_t b = 0;
            while (b < s.size() && (s[b] == ' ' || s[b] == '\t')) ++b;
            size_t e = s.size();
            while (e > b && (s[e - 1] == ' ' || s[e - 1] == '\t')) --e;
            return s.substr(b, e - b);
        };
        args = trim(args);
        if (args.empty() || args == "info") {
            sendSquadAction(net::SquadOp::Info);
            return;
        }
        if (args == "leave") {
            sendSquadAction(net::SquadOp::Leave);
            return;
        }
        if (args.rfind("join ", 0) == 0) {
            const std::string tag = normalizeSquadTag(trim(args.substr(5)));
            if (tag.empty()) {
                host_.notify("Usage: /squad join <TAG> (1-5 letters/digits)");
                return;
            }
            sendSquadAction(net::SquadOp::Join, tag);
            return;
        }
        if (args.rfind("create ", 0) == 0) {
            const std::string rest = trim(args.substr(7));
            const size_t sp = rest.find(' ');
            if (sp == std::string::npos) {
                host_.notify("Usage: /squad create <TAG> <Name>");
                return;
            }
            const std::string tag = normalizeSquadTag(rest.substr(0, sp));
            const std::string name = trim(rest.substr(sp + 1));
            if (tag.empty() || name.empty()) {
                host_.notify("Usage: /squad create <TAG> <Name> (TAG: 1-5 letters/digits)");
                return;
            }
            sendSquadAction(net::SquadOp::Create, tag, name);
            return;
        }
        host_.notify("Usage: /squad [create <TAG> <Name> | join <TAG> | leave]");
        return;
    }
    if (on) client_->sendChat(false, at.zone, chatDraft_);
    else addChatLine(at.playerName, chatDraft_, false, at.self.explorerRank, squadTag_);
}

void NetSession::addChatLine(const std::string& sender, const std::string& text, bool global, uint8_t senderRank,
                             const std::string& squadTag) {
    ChatMessage m;
    m.senderName = sender;
    m.senderRank = senderRank;
    m.squadTag = squadTag;
    m.text = text;
    m.global = global;
    chatLog_.push_back(std::move(m));
    if (chatLog_.size() > kChatKept) chatLog_.erase(chatLog_.begin(), chatLog_.begin() + ptrdiff_t(chatLog_.size() - kChatKept));
}

// ---- The directory -------------------------------------------------------------------------------

void NetSession::setDirectoryOpen(bool open, DirectoryTab tab) {
    directoryOpen_ = open;
    directoryTab_ = tab;
    if (!open || !online()) return;
    if (tab == DirectoryTab::Discoverers) requestLeaderboard();
    else if (tab == DirectoryTab::Online) requestOnlineRoster();
    else client_->requestDirectory(kDirectoryEntries);
}

void NetSession::nextDirectoryTab() {
    if (!directoryOpen_) setDirectoryOpen(true);
    else if (directoryTab_ == DirectoryTab::Worlds) setDirectoryOpen(true, DirectoryTab::Discoverers);
    else if (directoryTab_ == DirectoryTab::Discoverers) setDirectoryOpen(true, DirectoryTab::Online);
    else setDirectoryOpen(false);
}

void NetSession::requestLeaderboard() {
    if (online()) client_->requestLeaderboard(kLeaderboardRows);
}

void NetSession::requestOnlineRoster() {
    if (online()) client_->requestOnlineRoster(kOnlineRosterLimit);
}

}  // namespace wx
