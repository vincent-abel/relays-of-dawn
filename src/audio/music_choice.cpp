#include "audio/music_choice.h"

#include <initializer_list>

#include "game/settings.h"

namespace wx {

namespace {
constexpr double kTownWithinM = 1500.0;   // this near a town, its music is heard
}

// The themes: 0 Dawn over Sol, 1 Frontier Pulse, 2 Basalt Cathedral, 3 Campfire and Stars, 4 Orbital
// Metropolis, 5 Into the Abyss, 6 Hyperdrive Overdrive, 7 Gravity Collapse, 8 Neon Relay Rush,
// 9 Slipstream Fugue, 10 Relay Runner, 11 Mirrorball Orbit. The first rule that applies wins.
int musicFor(const MusicScene& s) {
    auto pick = [&](std::initializer_list<int> suit) { return suit.begin()[s.variety % suit.size()]; };
    if (s.blackHole) return 7;
    if (s.hyperspace) return pick({8, 9, 11});
    if (s.title) return 0;
    if (s.fast) return pick({10, 6, 9});

    const bool town = s.townM < kTownWithinM;
    const bool old = s.state == SettlementState::Ruins || s.era == CivilizationEra::Prehistoric || s.era == CivilizationEra::Medieval;
    if (town && s.state == SettlementState::Metropolis && s.era == CivilizationEra::SciFi) return pick({11, 6, 8});
    if (s.nearWorld && (s.basalt || old)) return pick({2, 3});
    if (town) return pick({4, 1});
    if (s.gateOpen) return 0;
    if (s.grounded) return pick({3, 0});
    if (s.nearWorld) return pick({0, 5});        // orbit and high flight
    if (s.nearStar) return pick({0, 2});
    if (s.inSystem) return pick({0, 1, 5});
    return pick({5, 0});                         // between the stars
}

void MusicDirector::start(int theme, bool passing) {
    current_ = last_ = wanted_ = theme;
    passing_ = passing;
    held_ = settled_ = 0;
}

int MusicDirector::update(const MusicScene& scene, double dt, int radio) {
    if (radio != kRadioAuto) {
        current_ = -1;
        if (radio >= 0) last_ = radio;
        return last_;
    }
    MusicScene s = scene;
    s.variety += uint64_t(turn_);
    const int wanted = musicFor(s);
    const bool urgent = s.blackHole || s.hyperspace, passing = urgent || s.title;
    if (current_ < 0) {
        start(wanted, passing);
        return current_;
    }
    held_ += dt;
    if (wanted != wanted_) {
        wanted_ = wanted;
        settled_ = 0;
    } else
        settled_ += dt;
    if (wanted == current_) {
        passing_ = passing;
        if (held_ >= kMusicMoveOnS) {
            // The next number of the place that gives another theme; a scene with only one keeps it.
            for (int k = 1; k <= 6; ++k) {
                s.variety = scene.variety + uint64_t(turn_ + k);
                if (const int other = musicFor(s); other != current_) {
                    turn_ += k;
                    start(other, passing);
                    break;
                }
            }
        }
    } else if (settled_ >= (urgent ? kMusicUrgentS : passing_ ? kMusicQuietS : kMusicSettleS) && (urgent || passing_ || held_ >= kMusicHoldS)) {
        start(wanted, passing);
    }
    return current_;
}

}  // namespace wx
