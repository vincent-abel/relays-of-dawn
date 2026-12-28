// The pilot's account on a server (server/world_store.h): what he asks of it, and what it answers.
#include "game/game.h"

namespace wx {

using net::AccountActionKind;

void Game::earn(int64_t credits) {
    if (!net_.online()) progress_.here().credits += credits;
}

void Game::claimReward(AccountActionKind kind, uint32_t a, uint64_t b) {
    if (!net_.online()) return;
    net::AccountActionMsg m;
    m.kind = kind;
    m.planet = {frame_.cell, inSystem_ ? system_.id : StarId{}, inSystem_ ? nearPlanet_ : -1};
    m.a = a;
    m.b = b;
    net_.accountAction(m);
}

bool Game::askAccount(AccountActionKind kind, uint32_t a, uint64_t b) {
    if (net_.accountPending(kind)) return false;
    sendMinedOre();      // it may take the ore just mined
    claimReward(kind, a, b);
    return true;
}

void Game::sendMinedOre() {
    if (minedOre_.units > 0) net_.accountAction(minedOre_);
    minedOre_ = {};
    minedSentAt_ = time_;
}

void Game::updateAccount() {
    if (net_.online()) {
        if (minedOre_.units > 0 && (time_ - minedSentAt_ > 1.0 || !gathering_.mining())) sendMinedOre();
        // Found from afar, Earth is paid for once he is in its system.
        if (earthToClaim_ && findEarth().earthFound && inSystem_ && frame_.cell == kEarthPlanetKey.galaxy && system_.id == kEarthPlanetKey.star && time_ - earthAskedAt_ > 2.0) {
            earthAskedAt_ = time_;
            claimReward(AccountActionKind::ClaimEarth);
        }
        return;
    }
    if (!account_ && !progress_.accountOpen()) return;
    // Away from the server he has his own purse again.
    account_.reset();
    minedOre_ = {};
    deliveryAskedAt_ = -1e9;
    deliveryRefused_ = false;
    earthToClaim_ = false;
    progress_.closeAccount();
    keepProgress();
    if (inSystem_) refreshSystemNpcTraffic();
}

void Game::onWalletSync(const net::WalletSyncMsg& wallet) {
    account_ = wallet;
    showAccount();
    keepProgress();
}

void Game::showAccount() {
    if (!account_) return;
    const net::WalletSyncMsg& w = *account_;
    if (!progress_.accountOpen()) earthToClaim_ = true;
    progress_.openAccount();
    UniverseProgress& u = progress_.here();
    u.credits = w.credits;
    u.upgrades = w.upgrades;
    u.rareResources.counts = w.rare;
    u.activeContract = w.contract;
    // What he digs goes on filling the hold while the server is told of it.
    u.hold.materials = w.materials + minedOre_.units;
    u.hold.cores = std::min<int>(w.cores, play::kCoresHeld);
    TradeCargo& cargo = u.trade.cargo;
    for (size_t i = 0; i < cargo.units.size() && i < w.cargo.size(); ++i) {
        const int before = cargo.units[i], now = w.cargo[i];
        cargo.units[i] = now;
        if (now == 0) cargo.costBasis[i] = 0;
        else if (before == 0) cargo.costBasis[i] = int64_t(now) * commoditySpec(Commodity(i)).basePrice;   // bought another day: at the usual price
        else if (now < before) cargo.costBasis[i] = cargo.costBasis[i] * int64_t(now) / int64_t(before);
    }
    const size_t links = u.automatedLinks.size();
    u.automatedLinks = {w.tradeLinks.begin(), w.tradeLinks.end()};
    if (u.automatedLinks.size() != links && inSystem_) refreshSystemNpcTraffic();
}

// Told before the account it leaves: what is shown is still what he had when he asked.
void Game::onAccountAnswered(const net::AccountActionMsg& action, bool accepted, const std::string& why) {
    if (!accepted) {
        switch (action.kind) {
            case AccountActionKind::MineDeposit:
            case AccountActionKind::ClaimMilestone:
            case AccountActionKind::ClaimCodex:
            case AccountActionKind::ClaimLore:
            case AccountActionKind::ClaimWormhole:
                return;      // most often it was paid on an earlier day
            case AccountActionKind::ClaimEarth:
                if (why.find("already") != std::string::npos) earthToClaim_ = false;
                return;
            case AccountActionKind::DeliverContract:
                if (deliveryRefused_) return;                // it is asked again and again
                deliveryRefused_ = true;
                break;
            default: break;
        }
        notify("Refused by the server: " + why);
        return;
    }
    switch (action.kind) {
        case AccountActionKind::BuyMaterials:
            synth_->trigger(Sound::Click);
            notify(fmt("Bought %.0f materials (-%lld cr)", kMaterialsPackAmount, static_cast<long long>(kMaterialsPackCost)));
            break;
        case AccountActionKind::BuyCore:
            synth_->trigger(Sound::Click);
            notify(fmt("Bought 1 energy core (-%lld cr)", static_cast<long long>(kEnergyCoreCost)));
            break;
        case AccountActionKind::BuyUpgrade: {
            const int which = int(action.a);
            const int* level = upgradeSlot(progress_.here().upgrades, which);
            if (!level) break;
            const bool atPad = action.b == 1;
            upgradeInstalled(which, *level + 1, effectiveUpgradeCost(*level, upgradeBaseCost(which), atPad), atPad);
            break;
        }
        case AccountActionKind::AcceptContract:
            for (const Contract& c : availableContracts_) {
                if (c.id != action.b) continue;
                deliveryRefused_ = false;
                synth_->trigger(Sound::Click);
                notify(fmt("Accepted: %s to %s (+%lld cr)", c.cargo.c_str(), c.toName.c_str(), static_cast<long long>(c.reward)));
                break;
            }
            break;
        case AccountActionKind::DeliverContract:
            deliveryRefused_ = false;
            contractDelivered();
            break;
        case AccountActionKind::FundTradeLink:
            if (synth_) synth_->trigger(Sound::Ping);
            notify("Auto-Trade Link established! (+40% outpost credit yield, shuttle dispatched)");
            break;
        case AccountActionKind::Craft: {
            const BlueprintId id = BlueprintId(action.a);
            const double left = hold().materials - blueprintSpec(id).materialsCost;
            blueprintCrafted(id, clampd(maxMaterialsCapacity(upgrades()) - left, 0.0, blueprintSpec(id).rewardMaterials));
            break;
        }
        case AccountActionKind::ClaimEarth: earthToClaim_ = false; break;
        case AccountActionKind::MineDeposit: {
            // He may have dug there another day, which only the server knows.
            double left = action.units;
            if (minedOre_.a == action.a && minedOre_.planet == action.planet) left -= minedOre_.units / std::max(1.0, extractorYieldMultiplier(upgrades()));
            NodeNote& note = progress_.here().notes[action.planet][action.a];
            if (note.left > left) note.left = std::max(0.0, left);
            break;
        }
        default: break;
    }
}

}  // namespace wx
