// Which piece of music suits what the player is doing (musicFor), and when to change to it
// (MusicDirector). No graphics and no Game: the game fills a MusicScene every frame.
#pragma once
#include <cstdint>

#include "planet/civilization.h"

namespace wx {

constexpr double kNoTownM = 1e30;

// The few facts of the moment that the music follows.
struct MusicScene {
    bool title = false;           // the title menu, before a world is loaded
    bool hyperspace = false;
    bool blackHole = false;       // in the pull of a black hole, or falling into it
    bool inSystem = false;        // round a star, not between the stars
    bool nearStar = false;
    bool nearWorld = false;       // at a planet: in orbit, in its air or on its ground
    bool grounded = false;        // on foot, or landed
    bool fast = false;            // fast flight close to the ground
    bool gateOpen = false;        // an open gate near by
    bool basalt = false;          // a world of bare rock or lava
    double townM = kNoTownM;      // metres to the edge of the nearest town (0 or less: in it)
    CivilizationEra era = CivilizationEra::None;      // of that town, or of the world when none is near
    SettlementState state = SettlementState::Wild;
    uint64_t variety = 0;         // a stable number of the place: picks among the pieces that suit it
};

// The theme (0..kMusicThemes-1, see audio/synth.h) for a scene. The same scene always gives the same one.
int musicFor(const MusicScene& scene);

constexpr double kMusicHoldS = 25.0;       // a theme plays at least this long before an ordinary change
constexpr double kMusicSettleS = 4.0;      // and the scene must have asked for the new one this long
constexpr double kMusicUrgentS = 0.5;      // hyperspace and black holes do not wait
constexpr double kMusicQuietS = 8.0;       // and the music comes back from them after this long
constexpr double kMusicMoveOnS = 360.0;    // with no change for this long, another that suits takes over

// Turns the theme each frame wants into the one that plays, so that the music does not flicker when a
// border is crossed back and forth, nor loop one theme for an hour. Its clock is the `dt` it is given.
class MusicDirector {
public:
    // The theme to play now. `radio`: the player's choice (game/settings.h), automatic, a theme held,
    // or off (the music is silent then: what played is kept). Back to automatic, the theme of the scene
    // is taken at once.
    int update(const MusicScene& scene, double dt, int radio);
    // The theme chosen by itself that plays; -1 while the radio is not automatic, or before the first.
    int automatic() const { return current_; }

private:
    void start(int theme, bool passing);

    int current_ = -1, last_ = 0, wanted_ = -1;
    int turn_ = 0;                        // added to the variety each time the music moves on
    bool passing_ = false;                // the theme is that of a passing scene: left without the hold
    double held_ = 0, settled_ = 0;       // seconds the theme has played, and the scene has wanted another
};

}  // namespace wx
