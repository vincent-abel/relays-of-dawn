// Courier contracts, credits economy, and settlement market UI.
#include "game/game.h"

namespace wx {

bool Game::atLivingSettlement() const {
    if (!rulesHold() || !inSystem_ || nearPlanet_ < 0 || (!landed_ && !onFoot_) || nearPlanet_ != sitePlanet_) return false;
    if (length(toSiteM(sysKm_)) >= play::kCityFuelRangeM) return false;
    const SettlementState state = planetCivilization(sitePlanet_).state;
    return state == SettlementState::Outpost || state == SettlementState::Metropolis;
}

bool Game::atOwnedOutpostPad() const {
    if (!rulesHold()) return false;
    const ActiveParcel* parcel = nullptr;
    const build::OutpostCapabilities caps = currentOutpostCapabilities(&parcel);
    if (!parcel || !caps.hasLandingPad) return false;
    return parcel->record.ownerId == 0 || parcel->record.ownerId == localOwnerId();
}

void Game::refreshContracts() {
    if (!atLivingSettlement()) return;
    const PlanetKey here{frame_.cell, system_.id, sitePlanet_};
    if (contractsOrigin_ == here && !availableContracts_.empty()) return;
    contractsOrigin_ = here;
    availableContracts_ = generateSettlementContracts(*galaxy_, frame_.cell, system_, sitePlanet_, hubPlanetKey(), 3);
}

void Game::checkContractDelivery() {
    if (!rulesHold() || !activeContract() || !atLivingSettlement()) return;
    const PlanetKey here{frame_.cell, system_.id, sitePlanet_};
    if (!(activeContract()->to == here)) return;
    const ExplorerRankInfo rank = explorerRank();
    const int64_t baseReward = activeContract()->reward;
    const int64_t reward = int64_t(std::llround(double(baseReward) * contractPayoutMultiplier(rank.index)));
    const std::string cargo = activeContract()->cargo;
    progress_.here().credits += reward;
    progress_.here().activeContract.reset();
    const ReputationAward award = awardContractComplete(reputation());
    applyReputationAward(award, "Contract Completed", false);
    synth_->trigger(Sound::GateOpen);
    if (!award.rankedUp) {
        notify(fmt("Delivered %s (+%lld credits, +%d XP)", cargo.c_str(),
                   static_cast<long long>(reward), award.xpDelta));
    }
    triggerMilestone(MilestoneId::GalacticMerchant);
}

void Game::toggleContractUi() {
    contractUi_ = !contractUi_;
    if (contractUi_) {
        if (atLivingSettlement()) refreshContracts();
        if (atTradeMarket()) {
            currentMarket();
            requestOnlineMarket();
        }
        if (atPlayerOutpost() && !atLivingSettlement()) tradeTab_ = true;
        if (mouseLook_) setMouseLook(false);
    }
}

void Game::acceptContract(int index) {
    if (!atLivingSettlement()) {
        notify("Land at a living city to accept contracts");
        return;
    }
    refreshContracts();
    if (index < 0 || index >= int(availableContracts_.size())) return;
    if (activeContract()) {
        notify("Deliver your active contract first");
        return;
    }
    progress_.here().activeContract = availableContracts_[size_t(index)];
    keepProgress();
    synth_->trigger(Sound::Click);
    notify(fmt("Accepted: %s to %s (+%lld cr)", activeContract()->cargo.c_str(), activeContract()->toName.c_str(),
               static_cast<long long>(activeContract()->reward)));
}

void Game::buyMaterials() {
    if (!atLivingSettlement()) {
        notify("Land at a living city to buy supplies");
        return;
    }
    const double cap = maxMaterialsCapacity(upgrades());
    if (hold().materials >= cap - 1e-6) {
        notify("Materials hold is full");
        return;
    }
    if (credits() < kMaterialsPackCost) {
        notify(fmt("Need %lld credits", static_cast<long long>(kMaterialsPackCost)));
        return;
    }
    progress_.here().credits -= kMaterialsPackCost;
    hold().materials = std::min(cap, hold().materials + kMaterialsPackAmount);
    keepProgress();
    synth_->trigger(Sound::Click);
    notify(fmt("Bought %.0f materials (-%lld cr)", kMaterialsPackAmount, static_cast<long long>(kMaterialsPackCost)));
}

void Game::buyCore() {
    if (!atLivingSettlement()) {
        notify("Land at a living city to buy an energy core");
        return;
    }
    if (hold().cores >= play::kCoresHeld) {
        notify("Energy core hold is full");
        return;
    }
    if (credits() < kEnergyCoreCost) {
        notify(fmt("Need %lld credits", static_cast<long long>(kEnergyCoreCost)));
        return;
    }
    progress_.here().credits -= kEnergyCoreCost;
    hold().cores = std::min(play::kCoresHeld, hold().cores + 1);
    keepProgress();
    synth_->trigger(Sound::Click);
    notify(fmt("Bought 1 energy core (-%lld cr)", static_cast<long long>(kEnergyCoreCost)));
}

void Game::buyUpgrade(int which) {
    const bool atPad = atOwnedOutpostPad();
    if (!atLivingSettlement() && !atPad) {
        notify("Land at a living city or your outpost Landing Pad to install upgrades");
        return;
    }
    ShipUpgrades& up = progress_.here().upgrades;
    int* lvl = nullptr;
    int64_t base = 0;
    const char* name = nullptr;
    switch (which) {
        case 0: lvl = &up.fuelEfficiency; base = kFuelUpgradeBaseCost; name = "Fuel efficiency"; break;
        case 1: lvl = &up.cargoCapacity; base = kCargoUpgradeBaseCost; name = "Cargo capacity"; break;
        case 2: lvl = &up.scannerSpeed; base = kScannerUpgradeBaseCost; name = "Scanner speed"; break;
        case 3: lvl = &up.hyperdriveRange; base = kHyperdriveUpgradeBaseCost; name = "Hyperdrive range"; break;
        case 4: lvl = &up.probeStrength; base = kProbeStrengthUpgradeBaseCost; name = "Probe strength"; break;
        case 5: lvl = &up.thrusterOverdrive; base = kThrusterOverdriveBaseCost; name = "Thruster overdrive"; break;
        case 6: lvl = &up.fuelScoop; base = kFuelScoopBaseCost; name = "Solar fuel scoop"; break;
        case 7: lvl = &up.extractorRig; base = kExtractorRigBaseCost; name = "Extractor rig"; break;
        default: return;
    }
    const int64_t cost = effectiveUpgradeCost(*lvl, base, atPad);
    if (cost < 0) {
        notify(std::string(name) + " is already at max level");
        return;
    }
    if (credits() < cost) {
        notify(fmt("Need %lld credits for %s", static_cast<long long>(cost), name));
        return;
    }
    progress_.here().credits -= cost;
    ++(*lvl);
    keepProgress();
    synth_->trigger(Sound::Ping);
    notify(atPad
               ? fmt("%s upgraded to Lv %d/%d (-%lld cr, -15%% outpost pad)", name, *lvl, ShipUpgrades::kMaxLevel, static_cast<long long>(cost))
               : fmt("%s upgraded to Lv %d/%d (-%lld cr)", name, *lvl, ShipUpgrades::kMaxLevel, static_cast<long long>(cost)));
}

void Game::targetActiveContract() {
    if (!activeContract()) return;
    const StarId sid = activeContract()->to.star;
    const std::vector<Star> stars = galaxy_->generateCell(sid.cell);
    if (sid.index >= stars.size()) return;
    Target t;
    t.kind = Target::Kind::Star;
    t.star.id = sid;
    t.star.star = stars[sid.index];
    t.star.pos = Galaxy::starPosition(sid.cell, t.star.star);
    t.star.distance = length(t.star.pos - gal_);
    t.name = galaxy_->starName(sid);
    target_ = t;
    synth_->trigger(Sound::Click);
    notify("Targeted contract destination: " + t.name);
}

bool Game::contractUiKey(int key) {
    if (!contractUi_) return false;
    if (key == GLFW_KEY_ESCAPE || key == settings_.key[int(Action::Contracts)]) {
        contractUi_ = false;
        return true;
    }
    if (tradeTab_) return tradeUiKey(key);
    if (key == GLFW_KEY_TAB) {
        tradeTab_ = true;
        if (atTradeMarket()) {
            currentMarket();
            requestOnlineMarket();
        }
        return true;
    }
    if (key >= GLFW_KEY_1 && key <= GLFW_KEY_3) {
        acceptContract(key - GLFW_KEY_1);
        return true;
    }
    if (key == GLFW_KEY_4) {
        buyMaterials();
        return true;
    }
    if (key == GLFW_KEY_5) {
        buyCore();
        return true;
    }
    if (key >= GLFW_KEY_6 && key <= GLFW_KEY_9) {
        buyUpgrade(key - GLFW_KEY_6);
        return true;
    }
    if (key == GLFW_KEY_0) {
        buyUpgrade(4);
        return true;
    }
    if (key == GLFW_KEY_Q || key == GLFW_KEY_MINUS) {
        buyUpgrade(5);
        return true;
    }
    if (key == GLFW_KEY_W || key == GLFW_KEY_EQUAL) {
        buyUpgrade(6);
        return true;
    }
    if (key == GLFW_KEY_E) {
        buyUpgrade(7);
        return true;
    }
    if (key == GLFW_KEY_T && activeContract()) {
        targetActiveContract();
        return true;
    }
    return false;
}

bool Game::contractUiClick(double x, double y) {
    if (!contractUi_) return false;
    if (tradeTab_) return true;
    const float fx = float(x), fy = float(y);
    for (const ContractUiHit& hit : contractUiHits_) {
        if (fx >= hit.rect.x && fx <= hit.rect.x + hit.rect.w &&
            fy >= hit.rect.y && fy <= hit.rect.y + hit.rect.h) {
            switch (hit.kind) {
                case ContractUiHit::Kind::Contract: acceptContract(hit.index); break;
                case ContractUiHit::Kind::Materials: buyMaterials(); break;
                case ContractUiHit::Kind::Core: buyCore(); break;
                case ContractUiHit::Kind::Upgrade: buyUpgrade(hit.index); break;
            }
            return true;
        }
    }
    return true;
}

void Game::drawContractUi() {
    if (!contractUi_) return;
    if (tradeTab_) {
        drawTradeUi();
        return;
    }
    contractUiHits_.clear();
    TextRenderer& t = *text_;
    ui::Canvas& ui = *ui_;
    using ui::Tone;
    using ui::Type;
    const float W = float(fbW_), H = float(fbH_), cx = std::round(W / 2.0f);
    const float lh = ui.lineHeight(), lhSmall = ui.lineHeight(Type::Small), lhLabel = ui.lineHeight(Type::Label);
    const float w = std::min(W - ui.px(40), ui.px(860));
    const float h = std::min(H - ui.px(40), ui.px(650));
    const ui::Rect inside = ui.window(
        {std::round(cx - w / 2), std::round(std::max(ui.px(20), (H - h) / 2)), w, h},
        "Courier Contracts & Ship Systems",
        "Tab: Trade Market   Click or press key to buy   " + keyName(settings_.key[int(Action::Contracts)]) + " or Esc closes");

    const float mx = float(cursorX_), my = float(cursorY_);
    auto hovered = [&](const ui::Rect& r) {
        return mx >= r.x && mx <= r.x + r.w && my >= r.y && my <= r.y + r.h;
    };

    float y = inside.y;
    const float step = lh + ui.px(6);
    const ShipUpgrades& up = upgrades();
    const ExplorerRankInfo rank = explorerRank();
    const double payoutMult = contractPayoutMultiplier(rank.index);
    const int bonusPct = int(std::lround((payoutMult - 1.0) * 100.0));
    const bool atCity = atLivingSettlement();
    const bool atPad = atOwnedOutpostPad();
    const bool canUpgrade = atCity || atPad;

    ui.text(inside.x, y,
            bonusPct > 0
                ? fmt("Credits: %lld cr   (%s: +%d%% contracts)", static_cast<long long>(credits()), rank.name, bonusPct)
                : fmt("Credits: %lld cr   (%s)", static_cast<long long>(credits()), rank.name),
            Type::Body, ui.tone(Tone::Accent));
    if (atPad) {
        const Rgba gold{0.98f, 0.78f, 0.24f, 1.0f};
        ui.text(inside.x + inside.w, y, "OUTPOST PAD WORKSHOP (-15%)", Type::Label, gold, ui::Align::Right);
    }
    y += step + ui.px(2);

    // Active contract section
    t.rect(inside.x, y, inside.w, 1, ui.tone(Tone::Accent, 0.2f));
    y += ui.px(6);
    if (activeContract()) {
        const Contract& c = *activeContract();
        ui.text(inside.x, y, fmt("Active Contract: %s -> %s", c.cargo.c_str(), c.toName.c_str()), Type::Body, ui.tone(Tone::Text));
        ui.text(inside.x + inside.w, y, fmt("+%lld cr", static_cast<long long>(c.reward)), Type::Body, ui.tone(Tone::Accent), ui::Align::Right);
        y += lh + ui.px(2);
        ui.hints(inside.x, y, fmt("From %s (%.1f ly)   %s: target its star", c.fromName.c_str(), c.distanceLy, keyName('T').c_str()));
        y += lhSmall + ui.px(6);
    } else {
        ui.text(inside.x, y, "Active Contract: None", Type::Body, ui.tone(Tone::Dim));
        y += step;
    }

    // Reserve bottom strip for Ship Telemetry summary (always visible).
    const float telemH = lhLabel + 2.0f * lhSmall + ui.px(22);
    const ui::Rect telemRect{inside.x, inside.y + inside.h - telemH, inside.w, telemH};

    // Available contracts & supplies (when at living city).
    t.rect(inside.x, y, inside.w, 1, ui.tone(Tone::Accent, 0.2f));
    y += ui.px(8);
    if (atCity) {
        ui.text(inside.x, y, "Available Courier Contracts:", Type::Label, ui.tone(Tone::Dim));
        y += lhLabel + ui.px(4);
        if (availableContracts_.empty()) {
            ui.text(inside.x, y, "No courier routes available from this settlement.", Type::Small, ui.tone(Tone::Dim));
            y += lhSmall + ui.px(6);
        } else {
            for (size_t i = 0; i < availableContracts_.size(); ++i) {
                const Contract& c = availableContracts_[i];
                const int64_t boosted = int64_t(std::llround(double(c.reward) * payoutMult));
                const ui::Rect rowRect{inside.x, y - ui.px(2), inside.w, lhSmall + ui.px(6)};
                if (hovered(rowRect)) t.rect(rowRect.x, rowRect.y, rowRect.w, rowRect.h, ui.tone(Tone::Accent, 0.12f));
                ui.text(inside.x + ui.px(4), y, fmt("[%zu] %s  ->  %s (%.1f ly)", i + 1, c.cargo.c_str(), c.toName.c_str(), c.distanceLy),
                        Type::Small, ui.tone(Tone::Text));
                ui.text(inside.x + inside.w - ui.px(4), y, fmt("+%lld cr", static_cast<long long>(boosted)),
                        Type::Small, ui.tone(Tone::Accent), ui::Align::Right);
                contractUiHits_.push_back({rowRect, ContractUiHit::Kind::Contract, int(i)});
                y += lhSmall + ui.px(7);
            }
        }

        // Supplies row (side by side)
        y += ui.px(4);
        const float gap = ui.px(12);
        const float halfW = (inside.w - gap) * 0.5f;
        const float supH = lhSmall + ui.px(8);
        const ui::Rect matRect{inside.x, y, halfW, supH};
        const ui::Rect coreRect{inside.x + halfW + gap, y, halfW, supH};
        t.rect(matRect.x, matRect.y, matRect.w, matRect.h, ui.tone(Tone::Accent, hovered(matRect) ? 0.16f : 0.06f));
        t.rect(coreRect.x, coreRect.y, coreRect.w, coreRect.h, ui.tone(Tone::Accent, hovered(coreRect) ? 0.16f : 0.06f));
        ui.text(matRect.x + ui.px(6), matRect.y + ui.px(4), fmt("[4] Buy %.0f Materials", kMaterialsPackAmount), Type::Small, ui.tone(Tone::Text));
        ui.text(matRect.x + matRect.w - ui.px(6), matRect.y + ui.px(4), fmt("%lld cr", static_cast<long long>(kMaterialsPackCost)),
                Type::Small, ui.tone(credits() >= kMaterialsPackCost ? Tone::Accent : Tone::Dim), ui::Align::Right);
        ui.text(coreRect.x + ui.px(6), coreRect.y + ui.px(4), "[5] Buy 1 Energy Core", Type::Small, ui.tone(Tone::Text));
        ui.text(coreRect.x + coreRect.w - ui.px(6), coreRect.y + ui.px(4), fmt("%lld cr", static_cast<long long>(kEnergyCoreCost)),
                Type::Small, ui.tone(credits() >= kEnergyCoreCost ? Tone::Accent : Tone::Dim), ui::Align::Right);
        contractUiHits_.push_back({matRect, ContractUiHit::Kind::Materials, 0});
        contractUiHits_.push_back({coreRect, ContractUiHit::Kind::Core, 0});
        y += supH + ui.px(10);
    } else if (atPad) {
        ui.text(inside.x, y, "Docked at your Outpost Landing Pad: ship upgrades available with 15% workshop discount.",
                Type::Small, ui.tone(Tone::Accent));
        y += lhSmall + ui.px(10);
    } else {
        ui.text(inside.x, y, "Land at a living city or your outpost Landing Pad to purchase ship upgrades.",
                Type::Small, ui.tone(Tone::Warn));
        y += lhSmall + ui.px(10);
    }

    // Ship Upgrades (2-column x 4-row grid, all 8 systems)
    t.rect(inside.x, y, inside.w, 1, ui.tone(Tone::Accent, 0.2f));
    y += ui.px(8);
    ui.text(inside.x, y, "Ship Systems & Upgrades:", Type::Label, ui.tone(Tone::Dim));
    if (atPad) {
        const Rgba gold{0.98f, 0.78f, 0.24f, 1.0f};
        ui.text(inside.x + inside.w, y, "15% OUTPOST PAD DISCOUNT ACTIVE", Type::Label, gold, ui::Align::Right);
    }
    y += lhLabel + ui.px(6);

    struct UpgradeSpec {
        const char* keyLabel;
        const char* name;
        int lvl;
        const char* bonus;
        int64_t baseCost;
    };
    const UpgradeSpec specs[8] = {
        {"6", "Fuel Efficiency", up.fuelEfficiency, "-15% jump fuel / lv", kFuelUpgradeBaseCost},
        {"7", "Cargo Capacity", up.cargoCapacity, "+50 mat & +60m3 trade / lv", kCargoUpgradeBaseCost},
        {"8", "Scanner Speed", up.scannerSpeed, "-15% scan cooldown / lv", kScannerUpgradeBaseCost},
        {"9", "Hyperdrive Range", up.hyperdriveRange, "+20% range & -12% spool / lv", kHyperdriveUpgradeBaseCost},
        {"0", "Probe Strength", up.probeStrength, "+18% signal lock / lv", kProbeStrengthUpgradeBaseCost},
        {"Q", "Thruster Overdrive", up.thrusterOverdrive, "+12% thrust & boost / lv", kThrusterOverdriveBaseCost},
        {"W", "Solar Fuel Scoop", up.fuelScoop, "Corona scooping (up to 0.28/s)", kFuelScoopBaseCost},
        {"E", "Extractor Rig", up.extractorRig, "+18% gather speed & yield / lv", kExtractorRigBaseCost},
    };

    const float colGap = ui.px(12);
    const float colW = (inside.w - colGap) * 0.5f;
    const float availH = std::max(ui.px(140), telemRect.y - ui.px(10) - y);
    const float rowGap = ui.px(6);
    const float cardH = std::min(ui.px(44), (availH - 3.0f * rowGap) / 4.0f);

    for (int i = 0; i < 8; ++i) {
        const int col = i / 4;
        const int row = i % 4;
        const float cx0 = inside.x + float(col) * (colW + colGap);
        const float cy0 = y + float(row) * (cardH + rowGap);
        const ui::Rect card{cx0, cy0, colW, cardH};
        const UpgradeSpec& sp = specs[i];
        const int64_t cost = effectiveUpgradeCost(sp.lvl, sp.baseCost, atPad);
        const bool isMax = cost < 0;
        const bool affordable = canUpgrade && !isMax && credits() >= cost;
        const bool isHover = canUpgrade && hovered(card);

        t.rect(card.x, card.y, card.w, card.h,
               ui.tone(isHover ? Tone::Accent : Tone::Text, isHover ? 0.16f : 0.05f));
        const float tx = card.x + ui.px(7);
        const float ty = card.y + ui.px(4);
        ui.text(tx, ty, fmt("[%s] %s  Lv %d/%d", sp.keyLabel, sp.name, sp.lvl, ShipUpgrades::kMaxLevel),
                Type::Small, ui.tone(canUpgrade ? Tone::Text : Tone::Dim));
        const std::string price = isMax ? "MAX" : fmt("%lld cr", static_cast<long long>(cost));
        const Tone priceTone = isMax ? Tone::Dim : (affordable ? Tone::Accent : Tone::Dim);
        ui.text(card.x + card.w - ui.px(7), ty, price, Type::Small, ui.tone(priceTone), ui::Align::Right);
        ui.text(tx, ty + lhSmall + ui.px(1), sp.bonus, Type::Label, ui.tone(Tone::Dim));

        if (canUpgrade) {
            contractUiHits_.push_back({card, ContractUiHit::Kind::Upgrade, i});
        }
    }

    // Compact SHIP TELEMETRY summary strip at the bottom of the M Upgrades tab.
    t.rect(telemRect.x, telemRect.y, telemRect.w, telemRect.h, ui.tone(Tone::Accent, 0.08f));
    t.rect(telemRect.x, telemRect.y, telemRect.w, 1, ui.tone(Tone::Accent, 0.35f));
    const float tpad = ui.px(10);
    float ty = telemRect.y + ui.px(6);
    ui.text(telemRect.x + tpad, ty, "SHIP TELEMETRY", Type::Label, ui.tone(Tone::Accent));
    ty += lhLabel + ui.px(4);
    ui.text(telemRect.x + tpad, ty,
            fmt("Fuel Mult: x%.2f    Cargo Cap: %.0f mat    Jump Range: x%.2f    Probe Strength: x%.2f",
                fuelEfficiencyMultiplier(up),
                maxMaterialsCapacity(up),
                hyperdriveRangeMultiplier(up),
                probeStrengthMultiplier(up)),
            Type::Small, ui.tone(Tone::Text));
    ty += lhSmall + ui.px(3);
    ui.text(telemRect.x + tpad, ty,
            fmt("Thrust Mult: x%.2f    Solar Scoop: %.2f/s    Extractor Yield: x%.2f",
                thrusterOverdriveMultiplier(up),
                fuelScoopRate(up),
                extractorYieldMultiplier(up)),
            Type::Small, ui.tone(Tone::Text));
}

}  // namespace wx
