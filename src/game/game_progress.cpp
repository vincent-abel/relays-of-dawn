// The loop seen from the game: which rules hold, which ledger says what is lit and taken, and what
// the pilot has gathered (game/progress.h).
#include "game/game.h"

namespace wx {

uint64_t Game::unixNow() const {
    return uint64_t(std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count());
}

// A scripted view shows a place, it does not play: every gate is lit and nothing costs anything.
// --play-rules holds a scene to the rules as well.
bool Game::rulesHold() const { return tour_ == Tour::Off && (opt_.playRules || (opt_.scene.empty() && !opt_.hasJump && !opt_.hasJumpGalaxy)); }

// The universe being played, the pilot's own ledger of it, and the server's when there is one.
void Game::followProgress() {
    const PlanetKey hub = universe_.home().params.isMilkyWay ? kEarthPlanetKey : PlanetKey{};
    progress_.follow(universe_.seed(), hub);
    if (net_.online()) showAccount();      // another universe has another purse
    naming_.clear();
}

WorldLedger& Game::ledger() { return net_.online() ? serverLedger_ : progress_.here().world; }
const WorldLedger& Game::ledger() const { return net_.online() ? serverLedger_ : progress_.here().world; }

bool Game::gateLit(const PlanetKey& gate) const { return !rulesHold() || ledger().lit(gate); }

// Written now and then, and as the game ends; what must not be lost says so at once.
void Game::saveProgress(bool now) {
    if (!now && time_ - progressSavedAt_ < 5.0) return;
    progressSavedAt_ = time_;
    std::string error;
    if (!progress_.save(error, unixNow())) notify("Progress not saved: " + error);
}

void Game::keepProgress() {
    progress_.touch();
    saveProgress(true);
}

// ---- Fuel --------------------------------------------------------------------------------------

Game::JumpPlan Game::planJump() const {
    JumpPlan plan;
    plan.to = target_;
    if (!rulesHold()) return plan;
    const double ly = target_ ? length(targetOffsetLy(*target_)) : hyperdrive_.freeJumpLy();
    const bool inside = target_ && inSystem_ && (target_->kind == Target::Kind::Planet ||
                                                 (target_->kind == Target::Kind::Star && target_->star.id == system_.id));
    const bool galaxy = target_ && target_->kind == Target::Kind::Galaxy;
    const double rangeMult = hyperdriveRangeMultiplier(upgrades());
    const double rankFuelMult = 1.0 - jumpFuelDiscount(explorerRank().index);
    const double fuelMult = fuelEfficiencyMultiplier(upgrades()) * rankFuelMult;
    plan.fuel = jumpFuel(ly / rangeMult, inside) * fuelMult;
    if (plan.fuel <= hold().fuel) return plan;
    // Too far. As long as some star is within reach of the tank the pilot chooses another way; when
    // none is, the emergency coil takes the ship where it was going if that is near, or to the
    // nearest star, so that nobody is ever stranded.
    StarHit nearest;
    const bool found = stars_->nearest(gal_, nearest, inSystem_ ? &system_.id : nullptr);
    if ((found && jumpFuel(nearest.distance / rangeMult, false) * fuelMult <= hold().fuel) || (!found && galaxy)) {
        plan.possible = false;
        return plan;
    }
    plan.coil = true;
    plan.fuel = 0;
    // (The star of this system is no way out: the ship is already at it.)
    const bool near = (inside && target_->kind == Target::Kind::Planet) || (target_ && target_->kind == Target::Kind::Star && !inside && ly <= play::kCoilLy);
    if (near || !found) return plan;
    Target to;
    to.kind = Target::Kind::Star;
    to.star = nearest;
    to.name = galaxy_->starName(nearest.id);
    plan.to = to;
    return plan;
}

std::string Game::planText(const JumpPlan& plan) const {
    if (!rulesHold()) return {};
    if (plan.coil) return "emergency coil";
    if (target_ && target_->kind == Target::Kind::Galaxy) return "out of reach";
    return fmt("fuel %.1f", plan.fuel);
}

const ActiveParcel* Game::refuelOutpostParcel() const {
    if (!rulesHold() || !inSystem_ || hole_.falling() || hyperdrive_.phase() == Drive::Hyper) return nullptr;
    const bool parked = onFoot_ && shipIsHere() && shipArriving_ <= 0;
    if (onFoot_ && !parked) return nullptr;
    const int world = parked ? parked_.planet : nearPlanet_;
    if (world < 0 || world >= int(system_.planets.size()) || world != nearPlanet_) return nullptr;
    if (!parked && !landed_) return nullptr;

    const Planet& p = system_.planets[size_t(world)];
    const dvec3 shipKm = parked ? parked_.posKm : sysKm_;
    const dvec3 relKm = shipKm - p.posKm;
    const ActiveParcel* best = nullptr;
    double bestDist = 1e18;
    for (const ActiveParcel& parcel : builder_.parcels()) {
        if (build::isVisitorOutpost(parcel.record, localOwnerId(), net_.online()) &&
            parcel.record.accessPolicy == uint8_t(ParcelAccessPolicy::Private)) {
            continue;
        }
        const dvec3 localM = build::worldKmToParcel(parcel.frame, relKm);
        const double distM = std::hypot(localM.x, localM.z);
        if (distM <= double(parcel.record.radiusM) + 150.0 && distM < bestDist) {
            const build::OutpostCapabilities caps = build::computeOutpostCapabilities(parcel.structures);
            if (caps.hasLandingPad) {
                bestDist = distM;
                best = &parcel;
            }
        }
    }
    return best;
}

// What fills the tank where the ship is: a living city it stands in, the ice it stands on, or the
// gas of a giant it skims slowly. The ship goes on drinking while its pilot walks about.
Game::Refuel Game::refuelSource() const {
    if (!rulesHold() || !inSystem_ || hole_.falling() || hyperdrive_.phase() == Drive::Hyper) return Refuel::None;
    const bool parked = onFoot_ && shipIsHere() && shipArriving_ <= 0;
    if (onFoot_ && !parked) return Refuel::None;
    const int world = parked ? parked_.planet : nearPlanet_;
    if (world < 0 || world >= int(system_.planets.size())) return Refuel::None;
    const Planet& p = system_.planets[size_t(world)];
    const dvec3 shipKm = parked ? parked_.posKm : sysKm_;
    if (parked || landed_) {
        if (refuelOutpostParcel() != nullptr) return Refuel::OutpostPad;
        if (world == sitePlanet_ && length(toSiteM(shipKm)) < play::kCityFuelRangeM) {
            const SettlementState state = planetCivilization(world).state;
            if (state == SettlementState::Outpost || state == SettlementState::Metropolis) return Refuel::City;
        }
        return p.type == PlanetType::Ice ? Refuel::Ice : Refuel::None;
    }
    const bool giant = !isLandable(p.type), slow = speedKmS_ < play::kGiantSlowRadiiPerS * p.radiusKm;
    return giant && slow && length(shipKm - p.posKm) < play::kGiantRadii * p.radiusKm ? Refuel::Scoop : Refuel::None;
}

void Game::updateFuel(double dt) {
    if (probeBoostSec_ > 0.0) {
        probeBoostSec_ = std::max(0.0, probeBoostSec_ - std::max(0.0, dt));
    }
    refuel_ = Refuel::None;
    solarScoopRate_ = 0.0;
    solarScoopProximity_ = 0.0;
    if (hold().fuel >= play::kTank || !rulesHold()) return;
    refuel_ = refuelSource();
    if (refuel_ == Refuel::None && inSystem_ && !onFoot_ && !landed_ && !hole_.falling() &&
        hyperdrive_.phase() != Drive::Hyper && system_.star.cls != StarClass::BlackHole) {
        const double starDistM = length(sysKm_) * 1000.0;
        const double starRadiusM = system_.star.radius * kSolarRadiusKm * 1000.0;
        const double rate = computeSolarScoopRate(upgrades(), starDistM, starRadiusM);
        if (rate > 0.0) {
            refuel_ = Refuel::SolarScoop;
            solarScoopRate_ = rate;
            solarScoopProximity_ = computeSolarScoopProximity(starDistM, starRadiusM);
        }
    }
    const double before = hold().fuel;
    const ActiveParcel* padParcel = nullptr;
    bool visitorPadRefuel = false;
    switch (refuel_) {
        case Refuel::None: return;
        case Refuel::OutpostPad: {
            padParcel = refuelOutpostParcel();
            const build::OutpostCapabilities padCaps = padParcel ? build::computeOutpostCapabilities(padParcel->structures)
                                                                 : build::capabilitiesFromCounts(1, 0, 0, 1, 0);
            visitorPadRefuel = padParcel && build::isVisitorOutpost(padParcel->record, localOwnerId(), net_.online());
            const bool eligible = visitorPadRefuel
                                      ? build::canVisitorLandingPadRefuel(padParcel->record, padCaps, localOwnerId(),
                                                                          net_.online(), hold().fuel, play::kTank,
                                                                          time_, lastPadRefuelTime_)
                                      : build::canLandingPadRefuel(padCaps, hold().fuel, play::kTank, time_, lastPadRefuelTime_);
            if (!eligible) {
                refuel_ = Refuel::None;
                return;
            }
            hold().fuel = play::kTank;
            lastPadRefuelTime_ = time_;
            break;
        }
        case Refuel::City: hold().fuel = play::kTank; break;
        case Refuel::Scoop: hold().fuel += play::kGiantFuelPerS * dt; break;
        case Refuel::SolarScoop: hold().fuel += solarScoopRate_ * dt; break;
        case Refuel::Ice: hold().fuel += play::kIceFuelPerS * dt; break;
    }
    hold().fuel = std::min(hold().fuel, play::kTank);
    if (hold().fuel == before) return;
    progress_.touch();
    if (hold().fuel >= play::kTank) {
        saveProgress(true);
        if (refuel_ == Refuel::OutpostPad) {
            if (synth_) synth_->trigger(Sound::Ping);
            if (visitorPadRefuel && padParcel) {
                net_.sendVisitorRefuel(currentPlanetKey(), padParcel->record.id, padParcel->record.ownerId);
                const std::string owner = padParcel->record.ownerName.empty() ? std::string("Explorer") : padParcel->record.ownerName;
                notify("Visitor Landing Pad (" + owner + "): Fuel restored (free)");
            } else {
                notify("Outpost Landing Pad: Fuel restored (free)");
            }
        } else if (refuel_ == Refuel::SolarScoop) {
            if (synth_) synth_->trigger(Sound::Ping);
            notify("Solar scoop: fuel tank is full");
        } else {
            notify(refuel_ == Refuel::City ? "The people of the city filled the tank" : "The tank is full");
        }
    }
}

// What the ship holds: three gauges, always in sight while the rules hold.
float Game::drawHold(float x, float y) {
    if (!rulesHold()) return y;
    ui::Canvas& ui = *ui_;
    using ui::Tone;
    using ui::Type;
    const Hold& h = hold();
    struct Row {
        const char* name;
        std::string value;
        double level;
        Tone tone;
    };
    const double maxMat = maxMaterialsCapacity(upgrades());
    const Row rows[] = {
        {"FUEL", fmt("%.0f / %.0f", std::floor(h.fuel + 1e-6), play::kTank), h.fuel / play::kTank, h.fuel < 10.0 ? Tone::Danger : h.fuel < 25.0 ? Tone::Warn : Tone::Accent},
        {"ENERGY CORES", fmt("%d / %d", h.cores, play::kCoresHeld), double(h.cores) / play::kCoresHeld, Tone::Accent},
        {"MATERIALS", fmt("%.0f / %.0f", std::floor(h.materials + 1e-6), maxMat), h.materials / maxMat, Tone::Accent},
    };
    const float pad = ui.px(14), lh = ui.lineHeight(Type::Label), step = lh + ui.px(11);
    const bool hasContract = activeContract().has_value();
    const float rankH = lh + ui.px(11);
    const float extraH = lh + ui.px(8) + rankH + (hasContract ? lh + ui.px(6) : 0.0f);
    const ui::Rect box{x, y, ui.px(250), 2 * ui.px(9) + 3 * step - ui.px(4) + extraH};
    ui.panel(box, 0.55f);
    float at = box.y + ui.px(9);
    for (const Row& row : rows) {
        ui.text(box.x + pad, at, row.name, Type::Label, ui.tone(Tone::Dim));
        ui.text(box.x + box.w - pad, at, row.value, Type::Label, ui.tone(row.tone == Tone::Accent ? Tone::Text : row.tone), ui::Align::Right);
        ui.progress({box.x + pad, at + lh + ui.px(2), box.w - 2 * pad, ui.px(3)}, float(row.level), row.tone);
        at += step;
    }
    ui.text(box.x + pad, at + ui.px(2), "CREDITS", Type::Label, ui.tone(Tone::Dim));
    ui.text(box.x + box.w - pad, at + ui.px(2), fmt("%lld cr", static_cast<long long>(credits())), Type::Label, ui.tone(Tone::Accent), ui::Align::Right);
    at += lh + ui.px(8);
    const ExplorerRankInfo rank = explorerRank();
    ui.text(box.x + pad, at, "RANK", Type::Label, ui.tone(Tone::Dim));
    ui.text(box.x + box.w - pad, at, fmt("%s (%d XP)", rank.name, reputation().xp), Type::Label, ui.tone(Tone::Text), ui::Align::Right);
    ui.progress({box.x + pad, at + lh + ui.px(2), box.w - 2 * pad, ui.px(3)}, rank.progress, Tone::Accent);
    at += lh + ui.px(7);
    if (hasContract) {
        const Contract& c = *activeContract();
        at += ui.px(4);
        ui.text(box.x + pad, at, fmt("CONTRACT: %s", c.toName.c_str()), Type::Label, ui.tone(Tone::Text));
        ui.text(box.x + box.w - pad, at, fmt("+%lld", static_cast<long long>(c.reward)), Type::Label, ui.tone(Tone::Accent), ui::Align::Right);
    }
    return box.y + box.h;
}

void Game::recordEarthClue(const PlanetKey& source, const dvec3& starPos, const std::string& sourceName,
                           double precisionScale) {
    FindEarthQuest& q = findEarth();
    if (!recordClue(q, universe_.seed(), source, starPos, sourceName, precisionScale)) return;
    keepProgress();
    const EarthTriangulation tri = triangulateEarth(q, gal_);
    const std::string bonus = precisionScale < 0.99 ? " [pinpoint bonus]" : std::string();
    if (tri.valid) {
        notify(fmt("Earth clue #%zu recorded (%s)%s  -  %s", q.clues.size(), sourceName.c_str(), bonus.c_str(), tri.sectorHint.c_str()));
    } else {
        notify(fmt("Earth clue #%zu recorded (%s)%s  -  %zu / %zu for triangulation",
                   q.clues.size(), sourceName.c_str(), bonus.c_str(), q.clues.size(), kTriangulationMinClues));
    }
}

void Game::checkFindEarthCompletion() {
    FindEarthQuest& q = findEarth();
    if (!q.active || q.earthFound) return;
    if (!checkEarthFound(q, frame_.cell, inSystem_ ? system_.id : StarId{}, nearPlanet_, inSystem_, gal_, unixNow())) return;
    earn(kFindEarthCreditBonus);
    keepProgress();
    questCompleteBannerTime_ = time_;
    if (synth_) synth_->trigger(Sound::GateOpen);
    notify(fmt("EARTH FOUND! Welcome home (+%lld credits)", static_cast<long long>(kFindEarthCreditBonus)));
}

void Game::applyReputationAward(const ReputationAward& award, const std::string& reason, bool showToast) {
    if (award.creditBounty > 0) {
        earn(award.creditBounty);
    }
    keepProgress();

    if (award.rankedUp) {
        const int contractPct = int(std::lround((contractPayoutMultiplier(award.newRank) - 1.0) * 100.0));
        const int fuelPct = int(std::lround(jumpFuelDiscount(award.newRank) * 100.0));
        const int probePct = int(std::lround((probeSignalBonus(award.newRank) - 1.0) * 100.0));
        reputationBannerHeading_ = fmt("EXPLORER RANK UP  -  %s", award.newRankName);
        reputationBannerSub_ = award.creditBounty > 0
            ? fmt("%s (+%d XP, +%lld cr)  |  Perks: Contracts +%d%%  Fuel -%d%%  Probes +%d%%",
                  reason.c_str(), award.xpDelta, static_cast<long long>(award.creditBounty),
                  contractPct, fuelPct, probePct)
            : fmt("%s (+%d XP)  |  Perks: Contracts +%d%%  Fuel -%d%%  Probes +%d%%",
                  reason.c_str(), award.xpDelta, contractPct, fuelPct, probePct);
        reputationBannerIsRankUp_ = true;
        reputationBannerTime_ = time_;
        if (synth_) synth_->trigger(Sound::GateOpen);
        notify(fmt("RANK UP: %s! (+%d XP%s)", award.newRankName, award.xpDelta,
                   award.creditBounty > 0 ? fmt(", +%lld cr", static_cast<long long>(award.creditBounty)).c_str() : ""));
        return;
    }

    if (award.creditBounty > 0) {
        reputationBannerHeading_ = "REIGNITE THE NETWORK  -  BOUNTY";
        reputationBannerSub_ = fmt("%s  |  +%d XP   +%lld cr",
                                   reason.c_str(), award.xpDelta, static_cast<long long>(award.creditBounty));
        reputationBannerIsRankUp_ = false;
        reputationBannerTime_ = time_;
        if (synth_) synth_->trigger(Sound::Ping);
        if (showToast) {
            notify(fmt("%s: +%d XP, +%lld cr", reason.c_str(), award.xpDelta, static_cast<long long>(award.creditBounty)));
        }
        return;
    }

    if (showToast && award.xpDelta > 0) {
        notify(fmt("%s (+%d XP)", reason.c_str(), award.xpDelta));
    }
}

void Game::triggerMilestone(MilestoneId id) {
    if (!rulesHold()) return;
    const int64_t reward = completeMilestone(milestones(), id);
    if (reward <= 0) return;
    earn(reward);
    claimReward(net::AccountActionKind::ClaimMilestone, uint32_t(id));
    keepProgress();
    if (synth_) synth_->trigger(Sound::Ping);
    const MilestoneSpec& spec = milestoneSpec(id);
    notify(fmt("Milestone: %s (+%lld cr)", spec.title, static_cast<long long>(reward)));
}

float Game::drawMilestoneTracker(float x, float y) {
    if (!rulesHold() || !showMilestones_) return y;
    const MilestoneSpec* next = nextUncompletedMilestone(milestones());
    if (!next) return y;
    ui::Canvas& ui = *ui_;
    using ui::Tone;
    using ui::Type;
    const int done = completedMilestoneCount(milestones());
    const std::string tag = fmt("GOAL %d/%d", done + 1, kMilestoneCount);
    const std::string text = fmt("%s: %s (+%lld cr)", next->title, next->objective,
                                 static_cast<long long>(next->rewardCredits));
    const float pad = ui.px(12), gap = ui.px(10);
    const float lh = ui.lineHeight(Type::Small);
    const float w = std::round(pad + ui.textWidth(tag, Type::Label) + gap + ui.textWidth(text, Type::Small) + pad);
    const float h = std::round(lh + ui.px(14));
    const ui::Rect box{x, y, w, h};
    ui.panel(box, 0.50f);
    const float ty = box.y + ui.px(7);
    ui.text(box.x + pad, ty, tag, Type::Label, ui.tone(Tone::Accent));
    ui.text(box.x + pad + ui.textWidth(tag, Type::Label) + gap, ty, text, Type::Small, ui.tone(Tone::Text, 0.90f));
    return box.y + box.h;
}

void Game::applyCodexAward(const CodexAward& award) {
    if (!award.isNew || !rulesHold()) return;
    earn(award.credits);
    claimReward(net::AccountActionKind::ClaimCodex, uint32_t(award.kind), uint64_t(award.entry));
    const ReputationAward rep = awardCodexDiscovery(reputation(), award.xp);
    keepProgress();
    if (synth_) synth_->trigger(Sound::Ping);
    notify(fmt("Codex Entry: %s (+%lld cr, +%d XP)", award.title.c_str(),
               static_cast<long long>(award.credits), award.xp));
    if (rep.rankedUp) {
        applyReputationAward(rep, "Codex Discovery: " + award.title, false);
    }
}

void Game::recordCodexSystemEntry(double jumpLy) {
    if (!rulesHold() || !inSystem_) return;
    CodexState& cx = codex();
    cx.recordSystemVisit(jumpLy);
    progress_.touch();
    applyCodexAward(cx.recordStarClass(system_.star.cls));
    for (const Planet& p : system_.planets) {
        if (p.rings.present()) {
            applyCodexAward(cx.recordPhenomenon(CodexPhenomenon::RingedGiant));
            break;
        }
    }
    if (system_.wormhole.has_value()) {
        applyCodexAward(cx.recordPhenomenon(CodexPhenomenon::OrbitalWormhole));
    }
}

void Game::recordCodexPlanetSurface(int planetIndex, bool countLanding) {
    if (!rulesHold() || !inSystem_ || planetIndex < 0 || planetIndex >= int(system_.planets.size())) return;
    CodexState& cx = codex();
    if (countLanding) {
        cx.recordPlanetLanding();
        progress_.touch();
    }
    const Planet& p = system_.planets[size_t(planetIndex)];
    applyCodexAward(cx.recordBiome(p.type));
    const CivilizationProfile civ = planetCivilization(planetIndex);
    if (civ.era != CivilizationEra::None) {
        applyCodexAward(cx.recordEra(civ.era));
    }
    if (p.atmosphere && (p.type == PlanetType::Terran || p.type == PlanetType::Ocean || p.type == PlanetType::Ice)) {
        applyCodexAward(cx.recordPhenomenon(CodexPhenomenon::PolarAurora));
    }
    if (p.gate) {
        applyCodexAward(cx.recordPhenomenon(CodexPhenomenon::DawnRelay));
    }
    if (civ.state == SettlementState::Ruins) {
        applyCodexAward(cx.recordPhenomenon(CodexPhenomenon::AncientRuin));
    } else if (civ.state == SettlementState::Metropolis) {
        applyCodexAward(cx.recordPhenomenon(CodexPhenomenon::LivingMetropolis));
    }
}

}  // namespace wx
