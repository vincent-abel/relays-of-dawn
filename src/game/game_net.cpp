// The game on a server: connecting, what the session reports (game/net_session.h), and the
// multiplayer overlay.
#include "game/game.h"
#include "game/server_identity.h"

namespace wx {

void Game::connectToServer(bool fromCommandLine) {
    if (opt_.hidden && !fromCommandLine) return;
    std::string host = settings_.server;
    uint16_t port = 7777;
    const size_t colon = host.rfind(':');
    if (colon != std::string::npos) {
        port = uint16_t(std::strtoul(host.c_str() + colon + 1, nullptr, 10));
        host.resize(colon);
    }
    if (host.empty() || port == 0) {
        notify("No server address");
        return;
    }
    endTutorial();
    sendMinedOre();
    net_.disconnect();
    updateAccount();
    opt_.serverHost = host;
    opt_.serverPort = port;
    opt_.playerName = settings_.playerName.empty() ? std::string("Pilot") : settings_.playerName;
    const uint8_t rank = uint8_t(rankForXp(reputation().xp).index);
    identityPath_ = !opt_.identityFile.empty() ? opt_.identityFile : (opt_.hidden ? std::string() : defaultIdentityPath());
    changedKey_.clear();
    guestNote_.clear();
    serverVerified_ = false;
    rejoin_ = false;
    net_.connect(opt_.serverHost, opt_.serverPort, opt_.playerName, rank);
}

// The server has shown its key; nothing was said to it yet.
bool Game::NetLink::serverKey(const std::string& key, std::string& token, std::string& error) {
    const std::string& path = game_.identityPath_;
    if (path.empty()) return true;
    std::string why;
    const ServerTrust trust = checkServerKey(path, game_.opt_.serverHost, game_.opt_.serverPort, key, why);
    if (trust == ServerTrust::Changed) {
        game_.changedKey_ = key;
        error = tr("account.server_changed");
        return false;
    }
    if (trust == ServerTrust::Known) token = serverSecret(path, key, why);
    game_.serverVerified_ = net::isValidToken(token);
    if (!why.empty()) game_.guestNote_ = "You are a guest here, nothing will be kept: " + why;
    return true;
}

void Game::askSign(net::AccountSignMsg request) {
    request.leavePilot = request.op == net::SignOp::SignIn && request.login == leavesPilotFor_;
    leavesPilotFor_.clear();
    if (net_.signPending()) return;
    if (!serverVerified_) {
        accountStatus_ = tr("account.unverified");
        return;
    }
    sendMinedOre();
    accountStatus_ = net_.sign(request) ? tr("account.asking") : tr("account.offline");
    if (request.op == net::SignOp::SignIn) askedLogin_ = request.login;
}

void Game::NetLink::signAnswered(net::SignOp op, ActionError answer, bool wouldLosePilot, const std::string& why) {
    if (answer != ActionError::Ok) {
        switch (answer) {
            case ActionError::PermissionDenied: game_.accountStatus_ = tr(wouldLosePilot ? "account.would_lose" : "account.wrong"); break;
            case ActionError::AlreadyExists: game_.accountStatus_ = tr("account.taken"); break;
            case ActionError::QuotaExceeded: game_.accountStatus_ = tr("account.wait"); break;
            case ActionError::InvalidArgument: game_.accountStatus_ = tr("account.unfit"); break;
            default: game_.accountStatus_ = why; break;
        }
        if (wouldLosePilot) game_.leavesPilotFor_ = game_.askedLogin_;
        return;
    }
    game_.menu_.forgetPasswords();
    switch (op) {
        case net::SignOp::Create: game_.accountStatus_ = tr("account.created"); break;
        case net::SignOp::ChangePassword: game_.accountStatus_ = tr("account.changed"); break;
        case net::SignOp::SignIn: game_.accountStatus_ = tr("account.in"); break;
        case net::SignOp::SignOut: game_.accountStatus_ = tr("account.out"); break;
    }
    if (op == net::SignOp::SignIn || op == net::SignOp::SignOut) game_.rejoin_ = true;      // once the session is done with this answer
}

void Game::disconnectFromServer() {
    sendMinedOre();
    net_.disconnect();
    updateAccount();
}

Game::~Game() {
    sendMinedOre();
    net_.close();          // first: what the server did not answer comes back to the pilot
    if (farLightsCancel_) farLightsCancel_->store(true);   // it stops while the rest is put away
    updateAccount();       // and his own purse
    saveProgress(true);
    loading_.reset();      // waits for the worker threads of a galaxy still being generated
    abandoned_.clear();
    audio_.reset();
    buildRenderer_.reset();
    siteRenderer_.reset();
    if (settlementLoading_.valid()) settlementLoading_.wait();
    if (placesLoading_.valid()) placesLoading_.wait();
    if (farLightsLoading_.valid()) farLightsLoading_.wait();
    towns_.clear();
    townPool_.clear();
    townCrowd_.reset();
    farSettlements_.reset();
    bridgeRenderer_.reset();
    modelGpu_.reset();
    cockpit_.reset();
    ship_.reset();
    sunShadows_.reset();
    occlusion_.reset();
    bloom_.reset();
    temporal_.reset();
    environment_.reset();
    effects_.reset();
    scanRenderer_.reset();
    blackHole_.reset();
    nebulaRenderer_.reset();
    far_.reset();
    planets_.reset();
    stars_.reset();
    text_.reset();
    jobs_.reset();
    // The other members go now, the window and its context last (windowSystem_).
}


NetSituation Game::netSituation() const {
    NetSituation at;
    at.seed = universe_.seed();
    at.zone = {frame_.cell, inSystem_, inSystem_ ? system_.id : StarId{}, inSystem_ ? nearPlanet_ : -1};
    at.playerName = opt_.playerName;
    RemotePlayerState& ps = at.self;
    ps.zone = at.zone;
    // A ship standing on a slope is seen leaning along it.
    const Quat seenRot = onFoot_ ? rot_ : restLean(rot_);
    ps.rot = seenRot;
    ps.velKmS = onFoot_ ? footVelKmS_ : shipVelDir_ * speedKmS_;
    if (inSystem_ && nearPlanet_ >= 0) {
        // Near a planet: in that planet's own frame, which turns with it, so that the others see
        // this player on the same ground whatever their clock reads.
        const Quat toBody = spin(nearPlanet_).conjugate();
        ps.posKm = toBody.rotate(sysKm_ - system_.planets[size_t(nearPlanet_)].posKm);
        ps.rot = (toBody * seenRot).normalized();
        ps.velKmS = toBody.rotate(ps.velKmS);
    } else if (inSystem_) {
        ps.posKm = sysKm_;
    } else {
        ps.posKm = dvec3();
    }
    ps.onFoot = onFoot_;
    ps.shipDesign = uint8_t(shipDesign_);
    ps.shipLivery = uint8_t(shipLivery_);
    ps.explorerRank = uint8_t(rankForXp(reputation().xp).index);
    ps.thrust = float(thrust_);
    ps.gear = float(shipGear());
    ps.walked = float(std::fmod(walkedM_, 100000.0));
    // The legs of the ship he stands by or sits in, stretched to the slope under it.
    static_assert(kNetShipFeet == kMostFeet, "every foot of a ship is sent");
    for (int i = 0; i < kMostFeet; ++i) ps.legM[i] = float(restLegs_[i]);
    if (onFoot_ && shipIsHere() && nearPlanet_ >= 0 && parked_.planet == nearPlanet_) {
        const Quat toBody = spin(nearPlanet_).conjugate();
        ps.shipHere = true;
        ps.shipKm = toBody.rotate(parked_.posKm - system_.planets[size_t(nearPlanet_)].posKm);
        ps.shipRot = (toBody * restLean(parked_.rot)).normalized();
    }
    return at;
}

void Game::handleChatKey(int key) {
    if (key == GLFW_KEY_ESCAPE) net_.cancelChat();
    else if (key == GLFW_KEY_BACKSPACE) net_.erase();
    else if (key == GLFW_KEY_ENTER || key == GLFW_KEY_KP_ENTER) net_.sendChat(netSituation());
}

void Game::NetLink::notify(const std::string& text) { game_.notify(text); }

void Game::NetLink::learn(const PlanetKey& place) { game_.markKnown(place.galaxy, place.star, place.planet); }

void Game::NetLink::gateEvent(const net::GateEventMsg& event) { game_.receiveGateEvent(event); }

void Game::NetLink::planetSnapshot(const net::PlanetSnapshotMsg& snap) {
    game_.builder_.replace(snap.parcels, snap.structures, game_.buildSituation());
}

void Game::NetLink::planetDeltas(const std::vector<net::DeltaBroadcastMsg>& deltas) {
    bool changed = false;
    for (const net::DeltaBroadcastMsg& d : deltas) {
        switch (d.kind) {
            case net::DeltaKind::DiscoveryAdded: break;      // the session keeps the names
            case net::DeltaKind::ParcelAdded: changed |= game_.builder_.addParcel(d.parcel); break;
            case net::DeltaKind::StructureAdded: 
                // What one builds is taken from his account by the server.
                changed |= game_.builder_.addStructure(d.structure);
                break;
            case net::DeltaKind::StructureRemoved: 
                changed |= game_.builder_.removeStructure(d.removedStructureId);
                break;
            case net::DeltaKind::ParcelStyleUpdated:
                changed |= game_.builder_.updateParcelStyle(d.styledParcelId, d.parcelStyle);
                break;
            case net::DeltaKind::ParcelPolicyUpdated:
                changed |= game_.builder_.updateParcelPolicy(d.policyParcelId, d.parcelAccessPolicy);
                break;
        }
    }
    if (changed) game_.builder_.refresh(game_.buildSituation());
}

// Alone, /claim follows the same rules as the key.
void Game::NetLink::namePlanet(const DiscoveryRecord& discovery) {
    switch (game_.nameState(discovery.planet)) {
        case NameState::Free: game_.namingLink_.giveName(discovery.planet, discovery.customName); break;
        case NameState::Named: game_.notify("This world has a name already"); break;
        case NameState::Unknown: game_.notify("Cannot name a world that is not known: probe it, or fly closer"); break;
        case NameState::Sol: game_.notify("The planets of Sol have their names already"); break;
    }
}

// What travellers have changed in the server's universe: kept in a ledger of its own, apart from the pilot's.
void Game::NetLink::worldBegins() {
    game_.serverLedger_.begin(game_.net_.universeSeed(), game_.net_.hubPlanet());
    game_.serverJoinedAt_ = game_.time_;
    if (!game_.guestNote_.empty()) game_.notify(game_.guestNote_);
}

void Game::NetLink::gateChanged(const GateRecord& gate) {
    game_.serverLedger_.put(gate);
    // Somebody else set a core in the gate the pilot stands at: he sees it.
    if (!game_.coreAsked_ && game_.time_ - game_.serverJoinedAt_ > 3.0) game_.coreInstalled(gate, false);
}

void Game::NetLink::resourceTaken(const TakenRecord& taken) { game_.serverLedger_.put(taken); }

void Game::NetLink::coreAnswered(const PlanetKey& gate, bool accepted, const std::string& why) {
    game_.coreAsked_ = false;
    if (accepted) {
        if (const GateRecord* record = game_.serverLedger_.record(gate)) game_.coreInstalled(*record, true);
        return;
    }
    game_.hold().cores = std::min(game_.hold().cores + 1, play::kCoresHeld);
    game_.keepProgress();
    game_.notify("Core refused: " + why);
}

// Someone was quicker. A core goes back out of the hold; what was mined of a deposit stays mined.
void Game::NetLink::takeRefused(const PlanetKey&, uint32_t resource, const std::string& why) {
    if (resource >= kFirstDepositId) return;
    game_.hold().cores = std::max(0, game_.hold().cores - 1);
    game_.keepProgress();
    game_.notify("Not taken: " + why);
}

void Game::NetLink::claimParcel(const std::string& title) { game_.builder_.claim(title, game_.buildSituation()); }

void Game::NetLink::marketSnapshot(const net::MarketSnapshotMsg& snapshot) {
    game_.applyOnlineMarketSnapshot(snapshot);
}

void Game::NetLink::marketUpdate(const net::MarketUpdateMsg& update) {
    game_.applyOnlineMarketUpdate(update);
}

void Game::NetLink::marketTradeAnswered(const PlanetKey& planet, Commodity commodity, int quantity, bool isBuy,
                                        bool accepted, int64_t total, const std::string& why) {
    game_.onOnlineTradeAnswered(planet, commodity, quantity, isBuy, accepted, total, why);
}

void Game::NetLink::accountAnswered(const net::AccountActionMsg& action, bool accepted, const std::string& why) {
    game_.onAccountAnswered(action, accepted, why);
}

void Game::NetLink::coopBeacon(const net::CoopBeaconMsg& beacon) {
    game_.onCoopBeacon(beacon);
}

void Game::NetLink::relayCoopBonus(const net::RelayCoopBonusMsg& bonus) {
    game_.onRelayCoopBonus(bonus);
}

void Game::NetLink::visitorTip(const net::VisitorTipMsg& tip) {
    game_.onVisitorTip(tip);
}

void Game::NetLink::outpostYieldResult(const net::OutpostYieldResultMsg& result) {
    game_.onOutpostYieldResult(result);
}

void Game::NetLink::communityEventSync(const net::CommunityEventSyncMsg& ev) {
    game_.onCommunityEventSync(ev);
}

void Game::NetLink::walletSync(const net::WalletSyncMsg& wallet) {
    game_.onWalletSync(wallet);
}

void Game::onRelayCoopBonus(const net::RelayCoopBonusMsg& bonus) {
    if (!rulesHold()) return;
    if (bonus.bonusCredits <= 0 && bonus.bonusXp <= 0) return;

    const ReputationAward award = awardRelayCoopBonus(reputation(), bonus.bonusXp, bonus.bonusCredits);
    const std::string toast = fmt("CO-OP RELAY BONUS: +%lld cr / +%d XP (%u explorers)",
                                  static_cast<long long>(bonus.bonusCredits), bonus.bonusXp,
                                  static_cast<unsigned>(bonus.participants));
    if (award.rankedUp) {
        applyReputationAward(award, "Co-op Relay Reignition", false);
        notify(toast);
        return;
    }
    if (award.creditBounty > 0) {
        earn(award.creditBounty);
    }
    keepProgress();
    reputationBannerHeading_ = "CO-OP RELAY BONUS";
    reputationBannerSub_ = fmt("+%lld cr / +%d XP (%u explorers)",
                               static_cast<long long>(bonus.bonusCredits), bonus.bonusXp,
                               static_cast<unsigned>(bonus.participants));
    reputationBannerIsRankUp_ = false;
    reputationBannerTime_ = time_;
    if (synth_) synth_->trigger(Sound::GateOpen);
    notify(toast);
}

void Game::onVisitorTip(const net::VisitorTipMsg& tip) {
    if (!rulesHold() || tip.tipCredits <= 0) return;
    earn(tip.tipCredits);
    keepProgress();
    if (synth_) synth_->trigger(Sound::Ping);
    const std::string visitor = tip.visitorName.empty() ? std::string("A visitor") : tip.visitorName;
    notify(fmt("%s refueled at your outpost (+%lld cr)", visitor.c_str(), static_cast<long long>(tip.tipCredits)));
}

void Game::onOutpostYieldResult(const net::OutpostYieldResultMsg& result) {
    if (!rulesHold()) return;
    if (!result.ok) {
        if (!result.reason.empty()) notify("Outpost yield: " + result.reason);
        return;
    }
    if (result.creditsAwarded <= 0 && result.materialsAwarded < 0.01) return;

    progress_.here().outpostCollectEpoch[result.parcelId] = unixNow();
    earn(result.creditsAwarded);
    const double addedMat = clampd(result.materialsAwarded, 0.0, std::max(0.0, maxMaterialsCapacity(upgrades()) - hold().materials));

    keepProgress();
    if (synth_) synth_->trigger(Sound::Ping);

    std::string name = "Outpost";
    for (const ActiveParcel& p : builder_.parcels()) {
        if (p.record.id == result.parcelId && !p.record.title.empty()) {
            name = p.record.title;
            break;
        }
    }
    if (addedMat >= 0.05) {
        notify(fmt("Collected +%lld cr (+%.1f mat) from %s",
                   static_cast<long long>(result.creditsAwarded), addedMat, name.c_str()));
    } else {
        notify(fmt("Collected +%lld cr from %s",
                   static_cast<long long>(result.creditsAwarded), name.c_str()));
    }
}

void Game::awardCommunityEventCompletion(int64_t rewardCredits, int32_t rewardXp) {
    if (!rulesHold()) return;
    if (rewardCredits <= 0 && rewardXp <= 0) return;

    const ReputationAward award = awardRelayCoopBonus(reputation(), rewardXp, rewardCredits);
    const std::string toast = fmt("GALACTIC EVENT COMPLETE: +%lld cr / +%d XP",
                                  static_cast<long long>(rewardCredits), rewardXp);
    if (award.rankedUp) {
        applyReputationAward(award, "Galactic Community Event", false);
        notify(toast);
        return;
    }
    if (award.creditBounty > 0) {
        earn(award.creditBounty);
    }
    keepProgress();
    reputationBannerHeading_ = "GALACTIC EVENT COMPLETE";
    reputationBannerSub_ = fmt("+%lld cr / +%d XP",
                               static_cast<long long>(rewardCredits), rewardXp);
    reputationBannerIsRankUp_ = false;
    reputationBannerTime_ = time_;
    if (synth_) synth_->trigger(Sound::GateOpen);
    notify(toast);
}

void Game::onCommunityEventSync(const net::CommunityEventSyncMsg& ev) {
    if (ev.justCompleted) {
        const CommunityEventState completedEv = makeCommunityEvent(ev.cycleId > 1u ? ev.cycleId - 1u : 1u);
        awardCommunityEventCompletion(completedEv.rewardCredits, completedEv.rewardXp);
    }
    communityEvent_.cycleId = ev.cycleId;
    communityEvent_.kind = isValidCommunityGoalKind(ev.kind) ? CommunityGoalKind(ev.kind) : CommunityGoalKind::ReigniteRelays;
    communityEvent_.progress = ev.progress;
    communityEvent_.target = std::max<uint32_t>(1u, ev.target);
    communityEvent_.rewardCredits = ev.rewardCredits;
    communityEvent_.rewardXp = ev.rewardXp;
    communityEvent_.title = ev.title.empty() ? makeCommunityEvent(ev.cycleId).title : ev.title;
}

void Game::contributeOfflineCommunityEvent(CommunityGoalKind actionKind, uint32_t amount) {
    if (net_.online() || !rulesHold() || amount == 0) return;
    const int64_t cr = communityEvent_.rewardCredits;
    const int32_t xp = communityEvent_.rewardXp;
    if (contributeCommunityEvent(communityEvent_, actionKind, amount)) {
        awardCommunityEventCompletion(cr, xp);
    }
}

std::vector<Game::OtherPlayer> Game::otherPlayers() const {
    std::vector<OtherPlayer> out;
    if (!net_.online() || !inSystem_) return out;
    for (const RemotePlayerState& rp : net_.remotePlayers()) {
        if (rp.zone.galaxy != frame_.cell || !rp.zone.inSystem || !(rp.zone.star == system_.id)) continue;
        OtherPlayer o;
        o.state = rp;
        o.posKm = rp.posKm;
        o.rot = rp.rot;
        o.shipKm = rp.onFoot ? rp.shipKm : rp.posKm;
        o.shipRot = rp.onFoot ? rp.shipRot : rp.rot;
        o.hasShip = !rp.onFoot || rp.shipHere;
        if (rp.zone.planet >= 0 && rp.zone.planet < int(system_.planets.size())) {
            // Near a planet a player is placed in that planet's own frame: out of it, as it stands now.
            const Quat turned = spin(rp.zone.planet);
            const dvec3& centre = system_.planets[size_t(rp.zone.planet)].posKm;
            o.posKm = centre + turned.rotate(o.posKm);
            o.rot = (turned * o.rot).normalized();
            o.shipKm = centre + turned.rotate(o.shipKm);
            o.shipRot = (turned * o.shipRot).normalized();
        }
        out.push_back(o);
    }
    return out;
}

namespace {

constexpr double kOnSiteKm = 3.0;        // nearer than this to a gate a player on foot is drawn with its site
constexpr double kPilotSeenKm = 0.45;    // further, a person is too small to see

// A player on foot as a person standing in a view, from where his eyes are from the camera, and how
// far he went since the last frame (km, system frame).
PilotFigure figureOf(const RemotePlayerState& s, const dvec3& eyesKm, const Quat& rot, const dvec3& movedKm, const SiteView& v) {
    const dvec3 m = (eyesKm - v.originKm) * 1000.0, fwd = basisFromQuat(rot).fwd, moved = movedKm * 1000.0;
    PilotFigure f;
    f.movedM = {dot(moved, v.east), dot(moved, v.up), dot(moved, v.north)};
    f.atM = {dot(m, v.east), dot(m, v.up) - kEyeM, dot(m, v.north)};
    f.heading = std::atan2(dot(fwd, v.east), dot(fwd, v.north));
    f.lookPitch = std::asin(clampd(dot(fwd, v.up), -1.0, 1.0));
    f.walked = s.walked;
    f.paceMS = length(s.velKmS) * 1000.0;
    for (const char* c = s.name; *c && c < s.name + sizeof(s.name); ++c) f.seed = uint32_t(hashCombine(uint64_t(f.seed), uint64_t(uint8_t(*c))));
    return f;
}

}  // namespace

void Game::trackPilots() {
    std::unordered_map<PlayerId, PilotTrack> now;
    for (const OtherPlayer& o : otherPlayers()) {
        const int planet = o.state.zone.planet;
        if (!o.state.onFoot || planet < 0 || planet >= int(system_.planets.size())) continue;
        PilotTrack t{planet, o.state.posKm, time_, {}};
        const auto was = pilotTracks_.find(o.state.id);
        // None after a pause, a jump in time or a move to another world.
        if (was != pilotTracks_.end() && was->second.planet == planet && time_ > was->second.time && time_ - was->second.time < 0.25) {
            const dvec3 moved = spin(planet).rotate(t.bodyKm - was->second.bodyKm);
            if (length(moved) < 0.03) t.movedKm = moved;
        }
        now.emplace(o.state.id, t);
    }
    pilotTracks_.swap(now);
}

dvec3 Game::pilotMovedKm(PlayerId id) const {
    const auto it = pilotTracks_.find(id);
    return it != pilotTracks_.end() ? it->second.movedKm : dvec3();
}

std::vector<PilotFigure> Game::pilotsOnSite(const SiteView& site) const {
    std::vector<PilotFigure> out;
    const dvec3 camKm = sysKm_ + cameraOffsetKm_;
    for (const OtherPlayer& o : otherPlayers())
        if (o.state.onFoot && o.state.zone.planet == sitePlanet_ && length(o.posKm - camKm - site.originKm) < kOnSiteKm) {
            out.push_back(figureOf(o.state, o.posKm - camKm, o.rot, pilotMovedKm(o.state.id), site));
            putInWater(out.back(), o.state.id);
        }
    return out;
}

// Those far from any gate, each in a view of his own.
void Game::drawPilotsInTheWild(const dvec3& camKm, const Mat4& viewProj, const std::optional<SiteView>& site) {
    for (const OtherPlayer& o : otherPlayers()) {
        const int planet = o.state.zone.planet;
        if (!o.state.onFoot || planet < 0 || planet >= int(system_.planets.size())) continue;
        if (length(o.posKm - camKm) > kPilotSeenKm) continue;
        if (site && planet == sitePlanet_ && length(o.posKm - camKm - site->originKm) < kOnSiteKm) continue;
        dvec3 feet = spin(planet).conjugate().rotate(o.posKm - system_.planets[size_t(planet)].posKm);
        feet -= normalize(feet) * (kEyeM / 1000.0);
        SiteView v = wildView(planet, feet, camKm, viewProj);
        v.pilots.push_back(figureOf(o.state, o.posKm - camKm, o.rot, pilotMovedKm(o.state.id), v));
        putInWater(v.pilots.back(), o.state.id);
        siteRenderer_->drawPilots(v);
    }
}

namespace {

std::string formatRankedName(const std::string& name, uint8_t rank) {
    if (rank > 0) return std::string("[") + rankName(rank) + "] " + name;
    return name;
}

const char* coopBeaconKindTag(uint8_t kind) {
    switch (net::CoopBeaconKind(kind)) {
        case net::CoopBeaconKind::DormantRelay: return "DORMANT RELAY";
        case net::CoopBeaconKind::RichSite: return "RICH SITE";
        case net::CoopBeaconKind::Rally:
        default: return "RALLY";
    }
}

}  // namespace

void Game::dropCoopBeacon() {
    if (!inWorld_) return;
    if (time_ - lastCoopBeaconDropAt_ < 5.0) {
        notify("Co-op Beacon recharging (5s cooldown)");
        return;
    }
    lastCoopBeaconDropAt_ = time_;

    const NetSituation at = netSituation();
    net::CoopBeaconMsg b;
    b.senderId = net_.online() ? net_.localPlayerId() : 0;
    b.senderName = opt_.playerName;
    b.senderRank = at.self.explorerRank;
    b.kind = uint8_t(net::CoopBeaconKind::Rally);
    b.zone = at.zone;
    b.planet = at.zone.planetKey();
    b.posLocal = at.self.posKm;
    b.ttlSeconds = net::kDefaultCoopBeaconTtlSec;

    std::string placeLabel = "Deep Space";
    if (inSystem_) {
        placeLabel = system_.name;
        if (nearPlanet_ >= 0 && nearPlanet_ < int(system_.planets.size())) {
            const Planet& pl = system_.planets[size_t(nearPlanet_)];
            placeLabel = planetDisplayName(pl);
            const PlanetKey pk{frame_.cell, system_.id, nearPlanet_};
            GateWorld gw;
            const bool isGate = galaxy_ && gateWorldOfCell(*galaxy_, system_.id.cell, gw) && gw.star == system_.id && gw.planet == nearPlanet_;
            if (isGate && !gateLit(pk)) {
                b.kind = uint8_t(net::CoopBeaconKind::DormantRelay);
                placeLabel = "Dormant Relay - " + placeLabel;
            } else if (!builder_.parcels().empty()) {
                b.kind = uint8_t(net::CoopBeaconKind::RichSite);
                placeLabel = "Outpost - " + placeLabel;
            }
        }
    }
    b.label = placeLabel.substr(0, kMaxTitleLen);

    if (net_.online()) {
        net_.sendCoopBeacon(b);
        notify("Co-op Beacon broadcast: " + b.label);
    } else {
        onCoopBeacon(b);
        notify("Co-op Beacon broadcast (local): " + b.label);
    }
    if (synth_) synth_->trigger(Sound::Click);
}

void Game::onCoopBeacon(const net::CoopBeaconMsg& beacon) {
    const double ttl = beacon.ttlSeconds > 0 ? double(beacon.ttlSeconds) : double(net::kDefaultCoopBeaconTtlSec);
    bool updated = false;
    for (ActiveCoopBeacon& existing : activeCoopBeacons_) {
        if (existing.msg.senderId == beacon.senderId && existing.msg.senderName == beacon.senderName) {
            existing.msg = beacon;
            existing.remainingSec = ttl;
            updated = true;
            break;
        }
    }
    if (!updated) {
        activeCoopBeacons_.push_back({beacon, ttl});
        if (activeCoopBeacons_.size() > 16) activeCoopBeacons_.erase(activeCoopBeacons_.begin());
    }
    const bool fromPeer = !net_.online() ? false : (beacon.senderId != net_.localPlayerId());
    if (fromPeer) {
        const std::string who = formatRankedName(beacon.senderName, beacon.senderRank);
        const std::string what = beacon.label.empty() ? std::string(coopBeaconKindTag(beacon.kind)) : beacon.label;
        notify("Co-op Beacon from " + who + ": " + what);
    }
}

void Game::updateCoopBeacons(double dt) {
    if (dt <= 0.0 || activeCoopBeacons_.empty()) return;
    for (ActiveCoopBeacon& b : activeCoopBeacons_) b.remainingSec -= dt;
    std::erase_if(activeCoopBeacons_, [](const ActiveCoopBeacon& b) { return b.remainingSec <= 0.0; });
}

void Game::drawMultiplayerOverlay() {
    ui::Canvas& ui = *ui_;
    using ui::Tone;
    using ui::Type;
    const float W = float(fbW_), H = float(fbH_), lh = ui.lineHeight();

    if (gate_.transit() <= 0) {
        for (const OtherPlayer& other : otherPlayers()) {
            const RemotePlayerState& rp = other.state;
            const dvec3 relKm = other.posKm - sysKm_ - cameraOffsetKm_;
            const double distKm = length(relKm);
            if (distKm > 50000.0) continue;
            float x = 0, y = 0;
            if (project(relKm, x, y) && x > 0 && x < W && y > 0 && y < H) {
                // The name of another player, over them, after a small figure or a ship.
                const std::string label = formatRankedName(rp.name, rp.explorerRank);
                const std::string distance = formatDistanceKm(distKm);
                const float size = ui.px(15), w = size + ui.px(6) + ui.tagWidth(label, distance), left = std::round(x - w / 2), top = y - ui.px(38);
                ui.icon(rp.onFoot ? ui::Icon::Walker : ui::Icon::Ship, left + size / 2, top + lh / 2, size, ui.tone(Tone::Accent));
                ui.tag(left + size + ui.px(6), top, label, distance, Tone::Accent);
            }
        }

        // Active Co-op Waypoint Beacons in the current star system.
        if (inSystem_ && !activeCoopBeacons_.empty()) {
            TextRenderer& tr = ui.renderer();
            const float cx = W * 0.5f, cy = H * 0.5f;
            const float edgeRadius = std::min(W, H) * 0.42f;
            const Basis camBasis = basisFromQuat(viewRotation());
            for (const ActiveCoopBeacon& ab : activeCoopBeacons_) {
                const net::CoopBeaconMsg& b = ab.msg;
                if (!b.zone.inSystem || !(b.zone.galaxy == frame_.cell) || !(b.zone.star == system_.id)) continue;
                dvec3 beaconKm = b.posLocal;
                if (b.zone.planet >= 0 && b.zone.planet < int(system_.planets.size())) {
                    beaconKm = system_.planets[size_t(b.zone.planet)].posKm + spin(b.zone.planet).rotate(b.posLocal);
                }
                const dvec3 relKm = beaconKm - sysKm_ - cameraOffsetKm_;
                const double distKm = length(relKm);
                const Tone tone = (b.kind == uint8_t(net::CoopBeaconKind::DormantRelay)) ? Tone::Warn : Tone::Accent;
                const std::string title = std::string("[") + coopBeaconKindTag(b.kind) + "] " +
                                          (b.label.empty() ? formatRankedName(b.senderName, b.senderRank) : b.label);
                const std::string detail = fmt("%s  %ds", formatDistanceKm(distKm).c_str(), int(std::ceil(ab.remainingSec)));

                float x = 0, y = 0;
                if (project(relKm, x, y) && x > ui.px(24) && x < W - ui.px(24) && y > ui.px(24) && y < H - ui.px(24)) {
                    const float r = ui.px(11);
                    const float lw = ui.px(2);
                    const Rgba col = ui.tone(tone, 0.95f);
                    tr.line(x, y - r, x + r, y, lw, col);
                    tr.line(x + r, y, x, y + r, lw, col);
                    tr.line(x, y + r, x - r, y, lw, col);
                    tr.line(x - r, y, x, y - r, lw, col);
                    ui.tag(x, y - r - lh - ui.px(6), title, detail, tone, ui::Align::Centre);
                } else {
                    const double rx = dot(relKm, camBasis.right);
                    const double ry = -dot(relKm, camBasis.up);
                    const double len = std::hypot(rx, ry);
                    const float dx = len > 1e-9 ? float(rx / len) : 0.0f;
                    const float dy = len > 1e-9 ? float(ry / len) : -1.0f;
                    ui.edgeArrow(cx, cy, dx, dy, edgeRadius, title, detail, tone, 0.90f);
                }
            }
        }
    }

    drawChat(ui, net_, time_, H, onFoot_ ? ui.lineHeight(Type::Small) + ui.px(30) : 0.0f);   // on foot, above the bar of prompts

    if (net_.directoryOpen()) drawDirectory(ui, directoryView(), W, H);
    drawNaming();
    drawTutorial();
}

void Game::setDirectoryTab(DirectoryTabFilter tab) {
    directoryTab_ = tab;
    NetSession::DirectoryTab netTab = NetSession::DirectoryTab::Worlds;
    if (tab == DirectoryTabFilter::Discoverers) netTab = NetSession::DirectoryTab::Discoverers;
    else if (tab == DirectoryTabFilter::Online) netTab = NetSession::DirectoryTab::Online;
    net_.setDirectoryOpen(true, netTab);
    setBookmarkPanel(false);
}

void Game::cycleDirectoryTab(bool allowClose) {
    if (!net_.directoryOpen()) {
        setDirectoryTab(DirectoryTabFilter::All);
        return;
    }
    const int next = int(directoryTab_) + 1;
    if (next >= kDirectoryTabCount) {
        if (allowClose) {
            net_.setDirectoryOpen(false);
            directoryTab_ = DirectoryTabFilter::All;
        } else {
            setDirectoryTab(DirectoryTabFilter::All);
        }
        return;
    }
    setDirectoryTab(DirectoryTabFilter(next));
}

bool Game::directoryHudClick(double x, double y) {
    if (!net_.directoryOpen() || !ui_) return false;
    DirectoryTabFilter hit = DirectoryTabFilter::All;
    if (directoryTabHit(*ui_, float(fbW_), float(fbH_), x, y, hit)) {
        setDirectoryTab(hit);
        if (synth_) synth_->trigger(Sound::Click);
        return true;
    }
    if (directoryTab_ == DirectoryTabFilter::Online) {
        const DirectoryView view = directoryView();
        size_t rowIndex = 0;
        if (directoryOnlineRowHit(*ui_, view, float(fbW_), float(fbH_), x, y, rowIndex) &&
            rowIndex < view.onlinePlayers.size()) {
            const DirectoryView::OnlinePlayer& peer = view.onlinePlayers[rowIndex];
            if (!peer.isSelf && peer.zone.inSystem) {
                Bookmark b;
                b.seed = universe_.seed();
                b.galaxy = peer.zone.galaxy;
                b.star = peer.zone.star;
                b.planet = peer.planet.planet;
                b.name = formatRankedName(peer.name, peer.explorerRank);
                targetPlace(b);
                if (!hasActiveRoute()) notify("Course set to " + b.name + " (" + peer.location + ")");
                if (synth_) synth_->trigger(Sound::Click);
            } else if (!peer.isSelf) {
                notify(peer.name + " is in deep interstellar space");
            }
            return true;
        }
    }
    return false;
}

// The server's directory, or alone the worlds the pilot named, the relays known/lit, and outposts.
DirectoryView Game::directoryView() const {
    DirectoryView v;
    v.online = net_.online();
    v.activeTab = directoryTab_;
    v.discoverers = directoryTab_ == DirectoryTabFilter::Discoverers;
    v.onlineTab = directoryTab_ == DirectoryTabFilter::Online;
    v.codexTab = directoryTab_ == DirectoryTabFilter::Codex;
    v.key = keyName(settings_.key[int(Action::Directory)]);
    v.self = opt_.playerName;
    v.reputation = reputation();
    v.communityEvent = communityEvent_;
    v.codex = codex();
    v.lore = lore();
    auto relitBy = [&](const PlanetKey& world) {
        const GateRecord* gate = ledger().record(world);
        return gate ? gate->litBy : std::string();
    };
    auto isGateWorld = [&](const PlanetKey& world) -> bool {
        if (!galaxy_ || !(world.galaxy == frame_.cell)) return false;
        GateWorld gw;
        return gateWorldOfCell(*galaxy_, world.star.cell, gw) && gw.star == world.star && gw.planet == world.planet;
    };
    auto codeOf = [&](const PlanetKey& world) {
        std::string code;
        encodePlanetCode(world, frame_.cell, code);
        return code;
    };
    auto passesFilter = [&](const DirectoryView::World& w) -> bool {
        switch (directoryTab_) {
            case DirectoryTabFilter::All: return true;
            case DirectoryTabFilter::ActiveRelays: return w.hasRelay && w.relayLit;
            case DirectoryTabFilter::Dormant: return w.hasRelay && !w.relayLit;
            case DirectoryTabFilter::Outposts: return w.isOutpost;
            case DirectoryTabFilter::Discoverers:
            case DirectoryTabFilter::Online:
            case DirectoryTabFilter::Codex: return false;
        }
        return true;
    };

    if (v.online) {
        v.rows = net_.leaderboard();
        const PlayerId myId = net_.localPlayerId();
        for (const net::OnlinePlayerEntry& e : net_.onlineRoster()) {
            DirectoryView::OnlinePlayer op;
            op.playerId = e.playerId;
            op.name = e.playerName;
            op.squadTag = e.squadTag;
            op.explorerRank = e.explorerRank;
            op.onFoot = e.onFoot;
            op.isSelf = (e.playerId == myId);
            op.zone = e.zone;
            op.planet = e.planet;
            if (!e.zone.inSystem) {
                op.location = "Interstellar space";
            } else if (e.planet.planet >= 0) {
                const DiscoveryRecord* named = net_.nameOf(e.planet);
                const std::string code = codeOf(e.planet);
                op.location = named && !named->customName.empty()
                                  ? formatDisplayAddress(named->customName, code)
                                  : code;
            } else {
                op.location = "In star system";
            }
            v.onlinePlayers.push_back(std::move(op));
        }
        std::unordered_map<PlanetKey, bool, PlanetKeyHash> seen;
        for (const BeaconRecord& b : net_.directory()) {
            DirectoryView::World w;
            const bool parcel = b.code.rfind("P-", 0) == 0;
            w.name = formatDisplayAddress(b.worldName.empty() ? b.title : b.worldName, codeOf(b.planet));
            if (parcel) w.about = (b.worldName.empty() ? "trade outpost" : b.title) + " of " + b.ownerName;
            else if (b.code == "HUB") w.about = "shared trade hub & starting world";
            else if (!b.worldName.empty()) w.about = b.title;
            w.discoveredBy = b.discoveredBy;
            w.relitBy = relitBy(b.planet);
            w.traffic = fmt("%u online   %u visits", unsigned(b.onlineCount), unsigned(b.visits));
            w.isOutpost = parcel || b.code == "HUB";
            w.hasRelay = isGateWorld(b.planet) || !w.relitBy.empty() || b.code == "HUB";
            w.relayLit = w.hasRelay && gateLit(b.planet);
            seen[b.planet] = true;
            if (passesFilter(w)) v.worlds.push_back(std::move(w));
        }
        // Also surface known dormant relays in this galaxy so the Dormant tab is actionable online too.
        if (galaxy_ && (directoryTab_ == DirectoryTabFilter::All || directoryTab_ == DirectoryTabFilter::Dormant)) {
            for (const KnownPlace& k : known_.places()) {
                if (k.seed != universe_.seed() || !(k.galaxy == frame_.cell) || k.planet < 0) continue;
                const PlanetKey pk{k.galaxy, k.star, k.planet};
                if (seen.count(pk) || !isGateWorld(pk) || gateLit(pk)) continue;
                seen[pk] = true;
                DirectoryView::World w;
                w.name = codeOf(pk);
                w.about = "dormant relay gate - requires 3 energy cores";
                w.hasRelay = true;
                w.relayLit = false;
                if (passesFilter(w)) v.worlds.push_back(std::move(w));
            }
        }
        return v;
    }

    const UniverseProgress& mine = progress_.here();
    DiscovererRecord self{opt_.playerName, uint32_t(mine.names.size()), 0};
    std::unordered_map<PlanetKey, size_t, PlanetKeyHash> indexByPlanet;
    std::vector<DirectoryView::World> all;

    auto ensureEntry = [&](const PlanetKey& pk, const std::string& displayName) -> DirectoryView::World& {
        auto it = indexByPlanet.find(pk);
        if (it != indexByPlanet.end()) return all[it->second];
        DirectoryView::World w;
        w.name = displayName;
        w.hasRelay = isGateWorld(pk);
        w.relayLit = w.hasRelay && gateLit(pk);
        w.relitBy = relitBy(pk);
        if (!w.relitBy.empty()) {
            w.hasRelay = true;
            w.relayLit = true;
        }
        indexByPlanet.emplace(pk, all.size());
        all.push_back(std::move(w));
        return all.back();
    };

    std::vector<DiscoveryRecord> names;
    for (const auto& [world, d] : mine.names) names.push_back(d);
    std::sort(names.begin(), names.end(), [](const DiscoveryRecord& a, const DiscoveryRecord& b) {
        return a.discoveredAt != b.discoveredAt ? a.discoveredAt > b.discoveredAt : a.customName < b.customName;
    });
    for (const DiscoveryRecord& d : names) {
        DirectoryView::World& w = ensureEntry(d.planet, formatDisplayAddress(d.customName, codeOf(d.planet)));
        w.discoveredBy = d.discovererName;
    }
    for (const GateRecord& g : mine.world.gates()) {
        if (!g.lit()) continue;
        ++self.gates;
        DirectoryView::World& w = ensureEntry(g.gate, codeOf(g.gate));
        w.hasRelay = true;
        w.relayLit = true;
        w.relitBy = g.litBy;
    }
    for (const auto& [pk, base] : mine.bases) {
        if (base.parcels.empty()) continue;
        const std::string& title = base.parcels.front().title;
        DirectoryView::World& w = ensureEntry(pk, title.empty() ? codeOf(pk) : formatDisplayAddress(title, codeOf(pk)));
        w.isOutpost = true;
        if (w.about.empty()) w.about = fmt("player outpost (%zu parcel%s)", base.parcels.size(), base.parcels.size() == 1 ? "" : "s");
    }
    if (galaxy_) {
        for (const KnownPlace& k : known_.places()) {
            if (k.seed != universe_.seed() || !(k.galaxy == frame_.cell) || k.planet < 0) continue;
            const PlanetKey pk{k.galaxy, k.star, k.planet};
            if (!isGateWorld(pk)) continue;
            DirectoryView::World& w = ensureEntry(pk, codeOf(pk));
            w.hasRelay = true;
            w.relayLit = gateLit(pk);
            if (!w.relayLit && w.about.empty()) w.about = "dormant relay gate - requires 3 energy cores";
        }
    }
    for (DirectoryView::World& w : all) {
        if (passesFilter(w)) v.worlds.push_back(std::move(w));
    }
    v.rows = {self};
    return v;
}

}  // namespace wx
