// The music must suit what the player does, and change without flickering or looping for ever.
#include <algorithm>
#include <cstdio>
#include <initializer_list>
#include <vector>

#include "audio/music_choice.h"
#include "audio/synth.h"
#include "game/settings.h"

using namespace wx;

static int failures = 0;
#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);          \
            ++failures;                                                          \
        }                                                                        \
    } while (0)

namespace {

constexpr double kDt = 0.1;

bool oneOf(int theme, std::initializer_list<int> family) { return std::find(family.begin(), family.end(), theme) != family.end(); }

// Every theme the scene gives, over the numbers a place can have, is of the family.
bool gives(MusicScene s, std::initializer_list<int> family) {
    for (uint64_t v = 0; v < 12; ++v) {
        s.variety = v;
        if (!oneOf(musicFor(s), family)) return false;
    }
    return true;
}

MusicScene orbit() {
    MusicScene s;
    s.inSystem = s.nearWorld = true;
    return s;
}

MusicScene metropolis() {
    MusicScene s = orbit();
    s.townM = 0;
    s.era = CivilizationEra::SciFi;
    s.state = SettlementState::Metropolis;
    return s;
}

MusicScene hyperspace() {
    MusicScene s;
    s.hyperspace = true;
    return s;
}

// Runs the director on one scene for so long; the theme at the end.
int run(MusicDirector& d, const MusicScene& s, double seconds, int radio = kRadioAuto) {
    int theme = d.update(s, kDt, radio);
    for (int i = 1; i < int(seconds / kDt + 0.5); ++i) theme = d.update(s, kDt, radio);
    return theme;
}

void testScenes() {
    MusicScene s;
    s.title = true;
    CHECK(gives(s, {0}));
    CHECK(gives(MusicScene{}, {0, 5}));                 // between the stars
    s = MusicScene{};
    s.inSystem = true;
    CHECK(gives(s, {0, 1, 5}));
    s.nearStar = true;
    CHECK(gives(s, {0, 2}));
    CHECK(gives(orbit(), {0, 5}));
    CHECK(gives(metropolis(), {6, 8, 11}));
    CHECK(gives(hyperspace(), {8, 9, 11}));
    s = orbit();
    s.fast = true;
    CHECK(gives(s, {6, 9, 10}));
    s = orbit();
    s.basalt = true;
    CHECK(gives(s, {2, 3}));
    s = orbit();
    s.era = CivilizationEra::Medieval;
    s.townM = 0;
    CHECK(gives(s, {2, 3}));
    s.era = CivilizationEra::Industrial;
    s.state = SettlementState::Outpost;
    CHECK(gives(s, {4, 1}));
    s = orbit();
    s.grounded = true;
    CHECK(gives(s, {0, 3}));
    s = metropolis();
    s.blackHole = true;
    CHECK(gives(s, {7}));
    // A far town is not heard.
    s = metropolis();
    s.townM = 50000;
    CHECK(gives(s, {0, 5}));
}

void testAllInRange() {
    for (int bits = 0; bits < 512; ++bits)
        for (int era = 0; era <= int(CivilizationEra::SciFi); ++era)
            for (int state = 0; state <= int(SettlementState::Metropolis); ++state)
                for (double townM : {0.0, kNoTownM}) {
                    MusicScene s;
                    bool* flags[] = {&s.title, &s.hyperspace, &s.blackHole, &s.inSystem, &s.nearStar, &s.nearWorld, &s.grounded, &s.fast, &s.basalt};
                    for (int i = 0; i < 9; ++i) *flags[i] = (bits >> i) & 1;
                    s.era = CivilizationEra(era);
                    s.state = SettlementState(state);
                    s.townM = townM;
                    for (uint64_t v : {uint64_t(0), uint64_t(1), uint64_t(2), ~uint64_t(0)}) {
                        s.variety = v;
                        const int theme = musicFor(s);
                        CHECK(theme >= 0 && theme < kMusicThemes);
                    }
                }
}

void testDirector() {
    MusicDirector d;
    CHECK(d.automatic() == -1);
    const int first = d.update(orbit(), kDt, kRadioAuto);
    CHECK(first == musicFor(orbit()) && d.automatic() == first);

    // A scene that alternates every second changes nothing, however long it goes on.
    bool moved = false;
    for (int i = 0; i < 1200; ++i) moved = moved || d.update((i / 10) % 2 ? metropolis() : orbit(), kDt, kRadioAuto) != first;
    CHECK(!moved);

    // An ordinary change waits for the hold, then for the scene to stay.
    MusicDirector e;
    run(e, orbit(), 1);
    CHECK(run(e, metropolis(), kMusicHoldS - 3) == first);
    CHECK(run(e, metropolis(), 4) == musicFor(metropolis()));
    CHECK(run(e, orbit(), 2 * kMusicHoldS + 5) == first);      // back, and held again long enough
    CHECK(run(e, metropolis(), kMusicSettleS - 1) == first);
    CHECK(run(e, metropolis(), 2) == musicFor(metropolis()));

    // Hyperspace comes in at once, and leaving it returns quietly.
    MusicDirector h;
    run(h, orbit(), 2);
    CHECK(run(h, hyperspace(), 1) == musicFor(hyperspace()));
    CHECK(run(h, orbit(), kMusicQuietS - 1) == musicFor(hyperspace()));
    CHECK(run(h, orbit(), 2) == first);

    // With nothing changing it moves on to another theme that suits, and again later.
    MusicDirector m;
    CHECK(run(m, orbit(), kMusicMoveOnS - 5) == first);
    const int second = run(m, orbit(), 10);
    CHECK(second != first && oneOf(second, {0, 5}));
    CHECK(run(m, orbit(), 60) == second);
    CHECK(run(m, orbit(), kMusicMoveOnS) == first);
    // A scene with a single theme keeps it.
    MusicScene hole;
    hole.blackHole = true;
    MusicDirector k;
    CHECK(run(k, hole, 2 * kMusicMoveOnS) == 7);

    // The radio: a held theme at once, off keeps what played, automatic takes the scene's at once.
    MusicDirector r;
    run(r, orbit(), 2);
    CHECK(r.update(orbit(), kDt, 7) == 7 && r.automatic() == -1);
    CHECK(r.update(orbit(), kDt, kRadioOff) == 7);
    CHECK(r.update(metropolis(), kDt, kRadioAuto) == musicFor(metropolis()));

    // The same scenes and the same clock give the same music.
    auto film = [] {
        MusicDirector f;
        std::vector<int> themes;
        for (int i = 0; i < 9000; ++i) themes.push_back(f.update((i / 700) % 3 == 0 ? orbit() : (i / 700) % 3 == 1 ? metropolis() : hyperspace(), 1.0 / 30, kRadioAuto));
        return themes;
    };
    CHECK(film() == film());
}

}  // namespace

int main() {
    testScenes();
    testAllInRange();
    testDirector();
    if (failures == 0) std::printf("music: all checks passed\n");
    return failures == 0 ? 0 : 1;
}
