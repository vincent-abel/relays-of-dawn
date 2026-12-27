// Courier contracts, credits economy, and settlement market UI.
#include "game/game.h"

namespace wx {

bool Game::atLivingSettlement() const {
    if (!rulesHold() || !inSystem_ || nearPlanet_ < 0 || (!landed_ && !onFoot_) || nearPlanet_ != sitePlanet_) return false;
    if (length(toSiteM(sysKm_)) >= play::kCityFuelRangeM) return false;
    const SettlementState state = planetCivilization(sitePlanet_).state;
    return state == SettlementState::Outpost || state == SettlementState::Metropolis;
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
    if (!atLivingSettlement()) {
        notify("Land at a living city to install upgrades");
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
        default: return;
    }
    const int64_t cost = upgradeCost(*lvl, base);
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
    notify(fmt("%s upgraded to Lv %d/%d (-%lld cr)", name, *lvl, ShipUpgrades::kMaxLevel, static_cast<long long>(cost)));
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
    if (key == GLFW_KEY_T && activeContract()) {
        targetActiveContract();
        return true;
    }
    return false;
}

void Game::drawContractUi() {
    if (!contractUi_) return;
    if (tradeTab_) {
        drawTradeUi();
        return;
    }
    TextRenderer& t = *text_;
    ui::Canvas& ui = *ui_;
    using ui::Tone;
    using ui::Type;
    const float W = float(fbW_), H = float(fbH_), cx = std::round(W / 2.0f);
    const float lh = ui.lineHeight(), lhSmall = ui.lineHeight(Type::Small);
    const float w = std::min(W - ui.px(40), ui.px(740));
    const float h = ui.px(540);
    const ui::Rect inside = ui.window(
        {std::round(cx - w / 2), std::round(std::max(ui.px(40), (H - h) / 2)), w, h},
        "Courier Contracts",
        "Tab: Trade Market   " + keyName(settings_.key[int(Action::Contracts)]) + " or Esc closes");

    float y = inside.y;
    const float step = lh + ui.px(8);
    const ShipUpgrades& up = upgrades();
    const ExplorerRankInfo rank = explorerRank();
    const double payoutMult = contractPayoutMultiplier(rank.index);
    const int bonusPct = int(std::lround((payoutMult - 1.0) * 100.0));
    ui.text(inside.x, y,
            bonusPct > 0
                ? fmt("Credits: %lld cr   (%s: +%d%% contracts)", static_cast<long long>(credits()), rank.name, bonusPct)
                : fmt("Credits: %lld cr   (%s)", static_cast<long long>(credits()), rank.name),
            Type::Body, ui.tone(Tone::Accent));
    ui.text(inside.x + inside.w, y,
            fmt("Fuel %d/%d  Cargo %d/%d  Scan %d/%d  Drive %d/%d  Probe %d/%d",
                up.fuelEfficiency, ShipUpgrades::kMaxLevel,
                up.cargoCapacity, ShipUpgrades::kMaxLevel,
                up.scannerSpeed, ShipUpgrades::kMaxLevel,
                up.hyperdriveRange, ShipUpgrades::kMaxLevel,
                up.probeStrength, ShipUpgrades::kMaxLevel),
            Type::Small, ui.tone(Tone::Dim), ui::Align::Right);
    y += step + ui.px(4);

    // Active contract section
    t.rect(inside.x, y, inside.w, 1, ui.tone(Tone::Accent, 0.2f));
    y += ui.px(8);
    if (activeContract()) {
        const Contract& c = *activeContract();
        ui.text(inside.x, y, fmt("Active Contract: %s -> %s", c.cargo.c_str(), c.toName.c_str()), Type::Body, ui.tone(Tone::Text));
        ui.text(inside.x + inside.w, y, fmt("+%lld cr", static_cast<long long>(c.reward)), Type::Body, ui.tone(Tone::Accent), ui::Align::Right);
        y += lh + ui.px(4);
        ui.hints(inside.x, y, fmt("From %s (%.1f ly)   %s: target its star", c.fromName.c_str(), c.distanceLy, keyName('T').c_str()));
        y += lhSmall + ui.px(10);
    } else {
        ui.text(inside.x, y, "Active Contract: None", Type::Body, ui.tone(Tone::Dim));
        y += step + ui.px(4);
    }

    // Available contracts & market
    t.rect(inside.x, y, inside.w, 1, ui.tone(Tone::Accent, 0.2f));
    y += ui.px(10);
    const bool atCity = atLivingSettlement();
    if (!atCity) {
        ui.text(inside.x, y, "Land at a living city (Outpost or Metropolis) to accept contracts or trade.", Type::Body, ui.tone(Tone::Warn));
        return;
    }

    ui.text(inside.x, y, "Available Courier Contracts:", Type::Label, ui.tone(Tone::Dim));
    y += lh + ui.px(4);
    if (availableContracts_.empty()) {
        ui.text(inside.x, y, "No courier routes available from this settlement.", Type::Body, ui.tone(Tone::Dim));
        y += step;
    } else {
        for (size_t i = 0; i < availableContracts_.size(); ++i) {
            const Contract& c = availableContracts_[i];
            const int64_t boosted = int64_t(std::llround(double(c.reward) * payoutMult));
            ui.text(inside.x, y, fmt("[%zu] %s  ->  %s (%.1f ly)", i + 1, c.cargo.c_str(), c.toName.c_str(), c.distanceLy),
                    Type::Body, ui.tone(Tone::Text));
            ui.text(inside.x + inside.w, y, fmt("+%lld cr", static_cast<long long>(boosted)),
                    Type::Body, ui.tone(Tone::Accent), ui::Align::Right);
            y += step;
        }
    }

    y += ui.px(8);
    t.rect(inside.x, y, inside.w, 1, ui.tone(Tone::Accent, 0.2f));
    y += ui.px(10);
    ui.text(inside.x, y, "Settlement Market & Ship Upgrades:", Type::Label, ui.tone(Tone::Dim));
    y += lh + ui.px(4);

    auto marketRow = [&](int keyNum, const std::string& label, int64_t cost) {
        ui.text(inside.x, y, fmt("[%d] %s", keyNum, label.c_str()), Type::Body, ui.tone(Tone::Text));
        const std::string price = cost < 0 ? "MAX" : fmt("%lld cr", static_cast<long long>(cost));
        const Tone tone = (cost < 0 || credits() < cost) ? Tone::Dim : Tone::Accent;
        ui.text(inside.x + inside.w, y, price, Type::Body, ui.tone(tone), ui::Align::Right);
        y += step;
    };
    marketRow(4, fmt("Buy %.0f Materials", kMaterialsPackAmount), kMaterialsPackCost);
    marketRow(5, "Buy 1 Energy Core", kEnergyCoreCost);
    auto upgradeRow = [&](int keyNum, const char* name, int lvl, const char* bonus, int64_t baseCost) {
        const std::string lbl = lvl >= ShipUpgrades::kMaxLevel
            ? fmt("%s Lv %d/%d (%s)", name, lvl, ShipUpgrades::kMaxLevel, bonus)
            : fmt("%s Lv %d/%d (%s)", name, lvl + 1, ShipUpgrades::kMaxLevel, bonus);
        marketRow(keyNum, lbl, upgradeCost(lvl, baseCost));
    };
    upgradeRow(6, "Fuel Efficiency", up.fuelEfficiency, "-15% jump fuel/lv", kFuelUpgradeBaseCost);
    upgradeRow(7, "Cargo Capacity", up.cargoCapacity, "+50 materials & +60m3 trade/lv", kCargoUpgradeBaseCost);
    upgradeRow(8, "Scanner Speed", up.scannerSpeed, "-15% scan time/lv", kScannerUpgradeBaseCost);
    upgradeRow(9, "Hyperdrive Range", up.hyperdriveRange, "+20% range & -12% spool/lv", kHyperdriveUpgradeBaseCost);
    upgradeRow(0, "Probe Strength", up.probeStrength, "+18% signal lock/lv", kProbeStrengthUpgradeBaseCost);
}

}  // namespace wx
