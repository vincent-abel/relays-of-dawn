// Parcels and the structures built on them.
#include "game/game.h"

namespace wx {

uint64_t Game::localOwnerId() const {
    if (net_.online() && net_.localPlayerId() != 0) {
        return net_.localPlayerId();
    }
    return 1;
}

void Game::syncCurrentPlanetState() {
    if (!builder_.follow(inSystem_ ? nearPlanet_ : -1)) return;
    net_.resubscribe();
    // Played alone, what the pilot built here before stands here still.
    if (net_.online() || !inSystem_ || nearPlanet_ < 0) return;
    const auto& bases = progress_.here().bases;
    if (const auto base = bases.find(currentPlanetKey()); base != bases.end()) builder_.replace(base->second.parcels, base->second.structures, buildSituation());
}

// The parcels are anchored to the ground, which turns: their frames as they stand now.
void Game::turnParcelFrames() {
    if (builder_.parcels().empty() || !inSystem_ || nearPlanet_ < 0) return;
    builder_.turn(spin(nearPlanet_));
}

// ---- The builder -------------------------------------------------------------------------------

BuildSituation Game::buildSituation() const {
    BuildSituation at;
    at.nearWorld = inSystem_ && nearPlanet_ >= 0 && planets_;
    at.planet = currentPlanetKey();
    if (at.nearWorld) {
        at.terrain = planets_->terrain(nearPlanet_);
        at.spin = spin(nearPlanet_);
        at.relKm = sysKm_ - system_.planets[size_t(nearPlanet_)].posKm;
    }
    at.aim = mouseLook_ ? viewBasis().fwd : cursorRay();
    at.onFoot = onFoot_;
    at.landed = landed_;
    at.ownerId = localOwnerId();
    at.playerName = opt_.playerName;
    return at;
}

// Online, the server decides what is built: the builder's requests go to it.
bool Game::BuildLink::online() const { return game_.net_.online(); }

void Game::BuildLink::requestParcel(const ParcelRecord& c) {
    game_.net_.claimParcel(c.planet, c.title, c.anchorDir, c.anchorHeightKm, c.radiusM, c.flags, c.style);
}

void Game::BuildLink::requestParcelStyle(const PlanetKey& planet, ParcelId parcelId, uint8_t style) {
    game_.net_.setParcelStyle(planet, parcelId, style);
}

void Game::BuildLink::requestPlacement(const PlanetKey& planet, const StructureRecord& structure) {
    game_.sendMinedOre();      // it may take the ore just mined
    game_.net_.placeStructure(planet, structure);
}

void Game::BuildLink::requestRemoval(const PlanetKey& planet, StructureId structure) { game_.net_.removeStructure(planet, structure); }

std::string Game::BuildLink::keyName(Action action) const { return wx::keyName(game_.settings_.key[int(action)]); }

void Game::BuildLink::notify(const std::string& text) { game_.notify(text); }

double Game::BuildLink::materials() const { return game_.rulesHold() ? game_.hold().materials : std::numeric_limits<double>::infinity(); }

void Game::BuildLink::useMaterials(double units) {
    if (!game_.rulesHold()) return;
    game_.hold().materials = clampd(game_.hold().materials - units, 0.0, maxMaterialsCapacity(game_.upgrades()));
    game_.keepProgress();
}

void Game::BuildLink::changed() {
    const PlanetKey key = game_.currentPlanetKey();
    const size_t beforeParcels = game_.progress_.here().bases[key].parcels.size();
    const size_t beforeStructures = game_.progress_.here().bases[key].structures.size();
    const auto claimed = game_.builder_.claimed();
    const auto built = game_.builder_.built();
    game_.progress_.here().bases[key] = {claimed, built};
    const uint64_t now = game_.unixNow();
    auto& epochs = game_.progress_.here().outpostCollectEpoch;
    for (const ParcelRecord& p : claimed) {
        if (epochs.find(p.id) == epochs.end()) {
            epochs[p.id] = p.createdAt > 0 ? p.createdAt : now;
        }
    }
    if (game_.rulesHold() && claimed.size() > beforeParcels) {
        const ReputationAward award = awardOutpostFounded(game_.reputation());
        game_.applyReputationAward(award, "Outpost Founded", false);
    } else {
        game_.keepProgress();
    }
    if (built.size() > beforeStructures) {
        game_.contributeOfflineCommunityEvent(CommunityGoalKind::BuildOutpostModules,
                                              uint32_t(built.size() - beforeStructures));
    }
    if (!claimed.empty() && !built.empty()) {
        game_.triggerMilestone(MilestoneId::ClaimTheHorizon);
    }
}

void Game::BuildLink::sound(Sound sound) { game_.synth_->trigger(sound); }

// The site stands on a planet that turns: its place and its axes in the frame of the system, now.
Game::SiteFrame Game::siteFrame() const { return siteFrame(spin(sitePlanet_)); }
Game::SiteFrame Game::siteFrame(const Quat& turned) const {
    const Planet& p = system_.planets[size_t(sitePlanet_)];
    const SpunTerrain t(planets_->terrain(sitePlanet_), turned);
    return {p.posKm + t.siteDir() * (p.radiusKm + t.siteHeightKm()), t.siteEast(), t.siteDir(), t.siteNorth()};
}

// A position of the current system in the site's metres (x east, y up, z north), and back.
dvec3 Game::toSiteM(const dvec3& posKm) const {
    const SiteFrame f = siteFrame();
    const dvec3 rel = (posKm - f.originKm) * 1000.0;
    return {dot(rel, f.east), dot(rel, f.up), dot(rel, f.north)};
}
dvec3 Game::fromSiteM(const dvec3& m) const {
    const SiteFrame f = siteFrame();
    return f.originKm + (f.east * m.x + f.up * m.y + f.north * m.z) / 1000.0;
}

// ---- Functional outpost operations -------------------------------------------------------------

const ActiveParcel* Game::nearestPlayerOutpost(double extraReachM) const {
    if (!inSystem_ || nearPlanet_ < 0 || nearPlanet_ >= int(system_.planets.size())) return nullptr;
    if (!landed_ && !onFoot_) return nullptr;
    const dvec3 relKm = sysKm_ - system_.planets[size_t(nearPlanet_)].posKm;
    const ActiveParcel* nearest = nullptr;
    double bestDist = 1e18;
    for (const ActiveParcel& p : builder_.parcels()) {
        const dvec3 localM = build::worldKmToParcel(p.frame, relKm);
        const double distM = std::hypot(localM.x, localM.z);
        const double reachM = double(p.record.radiusM) + extraReachM;
        if (distM <= reachM && distM < bestDist) {
            bestDist = distM;
            nearest = &p;
        }
    }
    return nearest;
}

build::OutpostCapabilities Game::currentOutpostCapabilities(const ActiveParcel** outParcel) const {
    const ActiveParcel* parcel = nearestPlayerOutpost();
    if (outParcel) *outParcel = parcel;
    if (!parcel) return {};
    return build::computeOutpostCapabilities(parcel->structures);
}

build::OutpostCapabilities Game::systemOutpostCapabilities() const {
    build::OutpostCapabilities total;
    if (!inSystem_) return total;
    const PlanetKey currentKey = nearPlanet_ >= 0 ? currentPlanetKey() : PlanetKey{};
    bool countedCurrent = false;
    for (const auto& [key, base] : progress_.here().bases) {
        if (!(key.galaxy == frame_.cell) || !(key.star == system_.id)) continue;
        if (key.planet < 0 || key.planet >= int(system_.planets.size())) continue;
        if (nearPlanet_ >= 0 && key == currentKey) {
            countedCurrent = true;
            total = build::combineOutpostCapabilities(total, build::computeOutpostCapabilities(builder_.built()));
        } else {
            total = build::combineOutpostCapabilities(total, build::computeOutpostCapabilities(base.structures));
        }
    }
    if (!countedCurrent && nearPlanet_ >= 0 && !builder_.built().empty()) {
        total = build::combineOutpostCapabilities(total, build::computeOutpostCapabilities(builder_.built()));
    }
    return total;
}

bool Game::hasAutomatedTradeLink(const PlanetKey& key) const {
    return progress_.here().automatedLinks.find(key) != progress_.here().automatedLinks.end();
}

int Game::activeSystemAutomatedLinks() const {
    if (!inSystem_) return 0;
    int count = 0;
    for (const PlanetKey& lk : progress_.here().automatedLinks) {
        if (lk.galaxy == frame_.cell && lk.star == system_.id) ++count;
    }
    return count;
}

void Game::refreshSystemNpcTraffic() {
    if (!inSystem_) {
        systemNpcTraffic_.clear();
        return;
    }
    systemNpcTraffic_ = generateSystemNpcTraffic(system_, activeSystemAutomatedLinks());
}

bool Game::fundAutomatedTradeLink() {
    if (!inSystem_ || nearPlanet_ < 0) return false;
    const ActiveParcel* parcel = nullptr;
    const build::OutpostCapabilities caps = currentOutpostCapabilities(&parcel);
    if (!parcel) return false;
    if (build::isVisitorOutpost(parcel->record, localOwnerId(), net_.online())) return false;

    const PlanetKey key = currentPlanetKey();
    if (hasAutomatedTradeLink(key)) {
        notify("Automated Trade Link already active on this world (+40% yield)");
        return true;
    }
    if (!canEstablishAutomatedLink(caps)) {
        notify("Auto-Trade Link requires both a LandingPad and a BeaconPylon");
        return true;
    }
    if (rulesHold()) {
        if (credits() < kAutomatedTradeLinkCost) {
            notify(fmt("Need %lld cr to fund Auto-Trade Link (have %lld cr)",
                       static_cast<long long>(kAutomatedTradeLinkCost),
                       static_cast<long long>(credits())));
            return true;
        }
        if (net_.online()) {
            askAccount(net::AccountActionKind::FundTradeLink);
            return true;
        }
        progress_.here().credits -= kAutomatedTradeLinkCost;
    }

    progress_.here().automatedLinks.insert(key);
    keepProgress();
    refreshSystemNpcTraffic();
    if (synth_) synth_->trigger(Sound::Ping);
    notify("Auto-Trade Link established! (+40% outpost credit yield, shuttle dispatched)");
    return true;
}

build::OutpostYieldSnapshot Game::previewOutpostYield(const ActiveParcel& parcel,
                                                      const build::OutpostCapabilities& caps) const {
    if (caps.habitatCount <= 0) return {};
    const auto& epochs = progress_.here().outpostCollectEpoch;
    const auto it = epochs.find(parcel.record.id);
    const uint64_t lastEpoch = (it != epochs.end() && it->second > 0) ? it->second : parcel.record.createdAt;
    if (lastEpoch == 0) return {};
    build::OutpostCapabilities effectiveCaps = caps;
    if (hasAutomatedTradeLink(currentPlanetKey())) {
        effectiveCaps.creditsPerMin *= kAutomatedTradeLinkYieldBonus;
    }
    const build::OutpostYieldAccumulator acc{lastEpoch};
    return acc.preview(effectiveCaps, unixNow());
}

bool Game::collectOutpostYield() {
    if (!rulesHold()) return false;
    const ActiveParcel* parcel = nullptr;
    const build::OutpostCapabilities caps = currentOutpostCapabilities(&parcel);
    if (!parcel || caps.habitatCount <= 0) return false;
    if (build::isVisitorOutpost(parcel->record, localOwnerId(), net_.online())) return false;

    if (net_.online()) {
        return net_.collectOutpostYield(currentPlanetKey(), parcel->record.id) != 0;
    }

    const uint64_t now = unixNow();
    auto& epochs = progress_.here().outpostCollectEpoch;
    uint64_t& lastEpoch = epochs[parcel->record.id];
    if (lastEpoch == 0) {
        lastEpoch = parcel->record.createdAt > 0 ? parcel->record.createdAt : now;
    }

    build::OutpostCapabilities effectiveCaps = caps;
    if (hasAutomatedTradeLink(currentPlanetKey())) {
        effectiveCaps.creditsPerMin *= kAutomatedTradeLinkYieldBonus;
    }

    build::OutpostYieldAccumulator acc{lastEpoch};
    const build::OutpostYieldSnapshot snap = acc.collect(effectiveCaps, now);
    if (snap.credits <= 0 && snap.materials < 0.01) return false;

    lastEpoch = acc.lastCollectEpoch;
    progress_.here().credits += snap.credits;
    const double maxMat = maxMaterialsCapacity(upgrades());
    const double beforeMat = hold().materials;
    hold().materials = clampd(beforeMat + snap.materials, 0.0, maxMat);
    const double addedMat = hold().materials - beforeMat;

    keepProgress();
    if (synth_) synth_->trigger(Sound::Ping);

    const std::string name = !parcel->record.title.empty() ? parcel->record.title : std::string("Outpost");
    if (addedMat >= 0.05) {
        notify(fmt("Collected +%lld cr (+%.1f mat) from %s", static_cast<long long>(snap.credits), addedMat, name.c_str()));
    } else {
        notify(fmt("Collected +%lld cr from %s", static_cast<long long>(snap.credits), name.c_str()));
    }
    return true;
}

bool Game::cycleOutpostPolicy() {
    const ActiveParcel* parcel = nearestPlayerOutpost(0.0);
    if (!parcel) return false;
    if (parcel->record.ownerId != localOwnerId()) {
        notify("Only the parcel owner can change outpost policy");
        return false;
    }

    const ParcelId parcelId = parcel->record.id;
    const ParcelAccessPolicy current = sanitizeParcelAccessPolicy(parcel->record.accessPolicy);
    const ParcelAccessPolicy next = nextParcelAccessPolicy(current);
    const uint8_t nextRaw = uint8_t(next);

    if (builder_.updateParcelPolicy(parcelId, nextRaw)) {
        builder_.refresh(buildSituation());
    }
    if (net_.online()) {
        net_.setParcelPolicy(currentPlanetKey(), parcelId, nextRaw);
    } else {
        buildLink_.changed();
    }
    if (synth_) synth_->trigger(Sound::Click);
    notify(std::string("Outpost Policy: ") + parcelAccessPolicyName(next));
    return true;
}

double Game::currentBeaconTradeBonus() const {
    if (!inSystem_) return 0.0;
    if (net_.online()) {
        // As the server counts it: the best of his own outposts on this world.
        double best = 0.0;
        for (const ActiveParcel& p : builder_.parcels()) {
            if (p.record.ownerId == localOwnerId()) best = std::max(best, build::computeOutpostCapabilities(p.structures).beaconTradeBonus);
        }
        return best;
    }
    const build::OutpostCapabilities localCaps = currentOutpostCapabilities();
    const build::OutpostCapabilities sysCaps = systemOutpostCapabilities();
    return std::max(localCaps.beaconTradeBonus, sysCaps.beaconTradeBonus);
}

float Game::drawOutpostOpsHud(float x, float y) {
    if (!inSystem_ || nearPlanet_ < 0) return y;
    const ActiveParcel* parcel = nullptr;
    const build::OutpostCapabilities caps = currentOutpostCapabilities(&parcel);
    if (!parcel && !builder_.building()) return y;

    ui::Canvas& ui = *ui_;
    using ui::Align;
    using ui::Tone;
    using ui::Type;

    const float pad = ui.px(14);
    const float lhLabel = ui.lineHeight(Type::Label);
    const float lhSmall = ui.lineHeight(Type::Small);
    const float width = ui.px(292);

    const bool isVisitor = parcel && build::isVisitorOutpost(parcel->record, localOwnerId(), net_.online());
    const ParcelAccessPolicy policy = parcel ? sanitizeParcelAccessPolicy(parcel->record.accessPolicy)
                                             : ParcelAccessPolicy::Visitors;
    const bool hasAutoLink = !isVisitor && parcel && hasAutomatedTradeLink(currentPlanetKey());
    const bool canFundAutoLink = !isVisitor && parcel && !hasAutoLink && canEstablishAutomatedLink(caps);
    const double effectiveCreditsPerMin =
        hasAutoLink ? caps.creditsPerMin * kAutomatedTradeLinkYieldBonus : caps.creditsPerMin;
    const build::OutpostYieldSnapshot yield = (!isVisitor && parcel) ? previewOutpostYield(*parcel, caps) : build::OutpostYieldSnapshot{};
    const bool showPower = !isVisitor || caps.hasAnyOps();
    const bool showStorage = !isVisitor && (caps.creditStorageCap > 0 || caps.storageCount > 0);
    const bool showYield = !isVisitor && caps.habitatCount > 0;
    const bool canCollect = rulesHold() && showYield && (yield.credits > 0 || yield.materials >= 0.05);

    std::string bonusLine;
    if (isVisitor) {
        if (policy == ParcelAccessPolicy::Private) {
            bonusLine = "VISITOR OUTPOST (Private)";
        } else if (caps.hasLandingPad) {
            bonusLine = (policy == ParcelAccessPolicy::Squad)
                            ? "SQUAD OUTPOST (Free Pad Refuel)"
                            : "VISITOR OUTPOST (Free Pad Refuel)";
        } else if (policy == ParcelAccessPolicy::Squad) {
            bonusLine = "SQUAD OUTPOST (Squadmates Can Build)";
        } else if (policy == ParcelAccessPolicy::OpenBuild) {
            bonusLine = "VISITOR OUTPOST (Open Build)";
        }
    } else {
        if (caps.hasLandingPad) bonusLine += "Pad: Free Refuel";
        if (caps.watchtowerCount > 0) {
            if (!bonusLine.empty()) bonusLine += "  ";
            bonusLine += fmt("Scan +%d%%", int(std::llround(caps.watchtowerScanBonus * 100.0)));
        }
        if (caps.beaconPylonCount > 0) {
            if (!bonusLine.empty()) bonusLine += "  ";
            bonusLine += fmt("Trade +%d%%", int(std::llround(caps.beaconTradeBonus * 100.0)));
        }
        if (hasAutoLink) {
            if (!bonusLine.empty()) bonusLine += "  ";
            bonusLine += "Auto-Link +40%";
        }
    }

    float height = ui.px(9) + lhLabel + ui.px(6) + lhSmall;
    if (showPower) height += ui.px(5) + lhSmall;
    if (showStorage) height += ui.px(5) + lhSmall;
    if (parcel) height += ui.px(5) + lhSmall;
    if (showYield) height += ui.px(6) + lhSmall + ui.px(6);
    if (!bonusLine.empty()) height += ui.px(5) + lhSmall;
    if (canFundAutoLink) height += ui.px(5) + lhSmall;
    if (canCollect && onFoot_ && !builder_.building()) height += ui.px(5) + lhSmall;
    height += ui.px(9);

    const ui::Rect box{x, y, width, std::round(height)};
    ui.panel(box, 0.55f);

    float at = box.y + ui.px(9);
    const char* heading = isVisitor ? "VISITOR OUTPOST" : "OUTPOST OPS";
    const std::string title = isVisitor
                                  ? (!parcel->record.ownerName.empty()
                                         ? parcel->record.ownerName
                                         : (!parcel->record.title.empty() ? parcel->record.title : std::string("Outpost")))
                                  : ((parcel && !parcel->record.title.empty()) ? parcel->record.title : std::string("Outpost"));
    ui.text(box.x + pad, at, heading, Type::Label, ui.tone(Tone::Accent));
    ui.text(box.x + box.w - pad, at, ui.fit(title, width * 0.48f, Type::Label), Type::Label, ui.tone(Tone::Dim), Align::Right);
    at += lhLabel + ui.px(6);

    const std::string modules = caps.hasAnyOps()
                                    ? fmt("Hab %d  Twr %d  Pad %d  Bcn %d  Sol %d  Sto %d",
                                          caps.habitatCount, caps.watchtowerCount, caps.landingPadCount,
                                          caps.beaconPylonCount, caps.solarArrayCount, caps.storageCount)
                                    : std::string("Place Hab / Tower / Pad / Beacon / Solar");
    ui.text(box.x + pad, at, ui.fit(modules, width - 2 * pad, Type::Small), Type::Small,
            ui.tone(caps.hasAnyOps() ? Tone::Text : Tone::Dim));
    at += lhSmall;

    if (showPower) {
        at += ui.px(5);
        const Tone powerTone = caps.underpowered() ? Tone::Warn : Tone::Accent;
        ui.text(box.x + pad, at, fmt("POWER: %d / %d MW", caps.powerConsumedMw, caps.powerGeneratedMw),
                Type::Small, ui.tone(powerTone));
        const std::string powerStatus =
            caps.underpowered()
                ? fmt("LOW POWER (%d%%)", int(std::llround(caps.powerEfficiency * 100.0)))
                : std::string("100%");
        ui.text(box.x + box.w - pad, at, powerStatus, Type::Small, ui.tone(powerTone), Align::Right);
        at += lhSmall;
    }

    if (showStorage) {
        at += ui.px(5);
        ui.text(box.x + pad, at,
                fmt("STORAGE: %lld cr / %.0f mat", static_cast<long long>(caps.creditStorageCap), caps.materialStorageCap),
                Type::Small, ui.tone(Tone::Dim));
        if (caps.storageCount > 0) {
            ui.text(box.x + box.w - pad, at,
                    fmt("+%d crate%s", caps.storageCount, caps.storageCount == 1 ? "" : "s"),
                    Type::Small, ui.tone(Tone::Text), Align::Right);
        }
        at += lhSmall;
    }

    if (parcel) {
        at += ui.px(5);
        const std::string policyStr = std::string("Policy: ") + parcelAccessPolicyName(policy);
        ui.text(box.x + pad, at, policyStr, Type::Small,
                ui.tone(policy == ParcelAccessPolicy::Private ? Tone::Warn : Tone::Text));
        if (!isVisitor) {
            ui.text(box.x + box.w - pad, at, "Shift+P", Type::Small, ui.tone(Tone::Dim), Align::Right);
        }
        at += lhSmall;
    }

    if (showYield) {
        at += ui.px(6);
        ui.text(box.x + pad, at, fmt("YIELD  +%.0f cr/m", effectiveCreditsPerMin), Type::Small, ui.tone(Tone::Dim));
        const std::string ready = fmt("%lld / %lld cr", static_cast<long long>(yield.credits),
                                      static_cast<long long>(caps.creditStorageCap));
        ui.text(box.x + box.w - pad, at, ready, Type::Small,
                ui.tone(yield.capped ? Tone::Warn : (yield.credits > 0 ? Tone::Accent : Tone::Text)), Align::Right);
        const float fill = caps.creditStorageCap > 0
                               ? float(std::clamp(double(yield.credits) / double(caps.creditStorageCap), 0.0, 1.0))
                               : 0.0f;
        ui.progress({box.x + pad, at + lhSmall + ui.px(2), box.w - 2 * pad, ui.px(3)},
                    fill, yield.capped ? Tone::Warn : Tone::Accent);
        at += lhSmall + ui.px(6);
    }

    if (!bonusLine.empty()) {
        at += ui.px(5);
        ui.text(box.x + pad, at, ui.fit(bonusLine, width - 2 * pad, Type::Small), Type::Small, ui.tone(Tone::Accent));
        at += lhSmall;
    }

    if (canFundAutoLink) {
        at += ui.px(5);
        const std::string linkPrompt = fmt("[Shift+T] Fund Auto-Trade Link (%lld cr -> +40%% yield)",
                                           static_cast<long long>(kAutomatedTradeLinkCost));
        const bool canAfford = !rulesHold() || progress_.here().credits >= kAutomatedTradeLinkCost;
        ui.text(box.x + pad, at, ui.fit(linkPrompt, width - 2 * pad, Type::Small), Type::Small,
                ui.tone(canAfford ? Tone::Accent : Tone::Warn));
        at += lhSmall;
    }

    if (canCollect && onFoot_ && !builder_.building()) {
        at += ui.px(5);
        ui.text(box.x + pad, at, fmt("%s: collect +%lld cr", keyName('F').c_str(), static_cast<long long>(yield.credits)),
                Type::Small, ui.tone(Tone::Accent));
    }

    return box.y + box.h;
}

}  // namespace wx
