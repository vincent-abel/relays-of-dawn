// The synthesiser must stay within range, stay finite, be audible and be repeatable.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <utility>
#include <vector>

#include "audio/synth.h"

using namespace wx;

namespace wx {
// Looks into the music, to hear the far end of a piece without playing all that comes before it.
struct SynthProbe {
    static void seek(Synth& s, double seconds) { s.seekMusic(seconds); }
    static int theme(const Synth& s) { return s.music_[s.current_].theme; }
    static int pass(const Synth& s) { return s.music_[s.current_].pass; }
    static double length(int theme) { return Synth::loopSeconds(theme); }
};
}  // namespace wx

static int failures = 0;
#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);          \
            ++failures;                                                          \
        }                                                                        \
    } while (0)

struct Level {
    double peak = 0, rms = 0;
    bool finite = true;
};

static Level measure(const std::vector<float>& buf) {
    Level l;
    double sum = 0;
    for (float s : buf) {
        if (!std::isfinite(s)) l.finite = false;
        l.peak = std::fmax(l.peak, std::fabs(double(s)));
        sum += double(s) * s;
    }
    l.rms = std::sqrt(sum / double(buf.size()));
    return l;
}

static std::vector<float> renderSeconds(Synth& synth, double seconds) {
    std::vector<float> out(size_t(seconds * synth.sampleRate()) * 2);
    for (size_t done = 0; done < out.size(); done += 960) synth.render(out.data() + done, int(std::min<size_t>(480, (out.size() - done) / 2)));
    return out;
}

// The largest step from one sample to the next, on either side.
static double largestJump(const std::vector<float>& buf) {
    double most = 0;
    for (size_t i = 2; i < buf.size(); ++i) most = std::fmax(most, std::fabs(double(buf[i]) - buf[i - 2]));
    return most;
}

// The rms of the quietest quarter of a second.
static double quietest(const std::vector<float>& buf, int rate) {
    const size_t window = size_t(rate / 4) * 2;
    double least = 1e9;
    for (size_t at = 0; at + window <= buf.size(); at += window)
        least = std::fmin(least, measure(std::vector<float>(buf.begin() + long(at), buf.begin() + long(at + window))).rms);
    return least;
}

static void append(std::vector<float>& to, const std::vector<float>& more) { to.insert(to.end(), more.begin(), more.end()); }

static void testMusic() {
    constexpr int kRate = 8000;        // enough to judge the music by, and quick
    // Every piece: in range, and as loud as the others of its family, all along its loop. Its largest
    // jump from one sample to the next is what changes and loops are judged by.
    double own[kMusicThemes];
    for (int theme = 0; theme < kMusicThemes; ++theme) {
        Synth s(42, kRate);
        s.setMusicTheme(theme);
        std::vector<float> all = renderSeconds(s, 2.0);
        for (int part = 1; part < 6; ++part) {
            SynthProbe::seek(s, SynthProbe::length(theme) * part / 6.0);
            append(all, renderSeconds(s, 2.0));
        }
        const Level l = measure(all);
        const double db = 20.0 * std::log10(l.rms), wanted = theme < 6 ? -29.0 : -25.0;
        std::printf("theme %2d %-22s %.1f dB, peak %.3f, loop %.0f s\n", theme, musicThemeName(theme), db, l.peak, SynthProbe::length(theme));
        CHECK(l.finite && l.peak < 0.6 && std::fabs(db - wanted) < 2.5);
        own[theme] = largestJump(all);
    }

    // Round the loop point: no click, no gap.
    for (int theme = 0; theme < kMusicThemes; ++theme) {
        Synth s(42, kRate);
        s.setMusicTheme(theme);
        renderSeconds(s, 0.1);
        SynthProbe::seek(s, SynthProbe::length(theme) - 2.0);
        renderSeconds(s, 0.5);       // the echoes fill
        const auto round = renderSeconds(s, 3.0);
        CHECK(SynthProbe::pass(s) == 1 && SynthProbe::theme(s) == theme);
        CHECK(measure(round).finite && measure(round).peak < 0.6);
        CHECK(largestJump(round) < 1.25 * own[theme] && quietest(round, kRate) > 0.008);
    }

    // A change of piece: no click and no silence, and the new one starts from its own beginning.
    for (const auto& [from, to] : {std::pair{0, 6}, std::pair{7, 2}, std::pair{3, 4}, std::pair{9, 11}, std::pair{10, 1}, std::pair{5, 8}}) {
        Synth s(42, kRate), fresh(42, kRate);
        s.setMusicTheme(from);
        fresh.setMusicTheme(to);
        renderSeconds(s, 2.5);
        s.setMusicTheme(to);
        const auto change = renderSeconds(s, 5.0), alone = renderSeconds(fresh, 5.0);
        CHECK(largestJump(change) < 1.25 * std::max(own[from], own[to]) && quietest(change, kRate) > 0.008);
        CHECK(measure(change).finite && measure(change).peak < 0.6);
        CHECK(std::equal(change.begin() + long(3.1 * kRate) * 2, change.end(), alone.begin() + long(3.1 * kRate) * 2));
    }

    // Changes of mind during a fade: the last one asked for is reached, without a click.
    {
        Synth s(42, kRate);
        s.setMusicTheme(6);
        std::vector<float> all = renderSeconds(s, 2.0);
        for (int theme : {9, 6, 11, 0, 8}) {
            s.setMusicTheme(theme);
            append(all, renderSeconds(s, 0.7));
        }
        append(all, renderSeconds(s, 6.0));
        CHECK(SynthProbe::theme(s) == 8);
        CHECK(largestJump(all) < 1.25 * std::max({own[0], own[6], own[8], own[9], own[11]}) && quietest(all, kRate) > 0.008);
    }

    // Asking at every frame is the same as asking once; same seed, same sound.
    {
        auto script = [](bool everyFrame) {
            Synth s(11, kRate);
            std::vector<float> all;
            for (int theme : {kMusicCycle, 7, 3, kMusicCycle}) {
                s.setMusicTheme(theme);
                for (int frame = 0; frame < 80; ++frame) {
                    if (everyFrame) s.setMusicTheme(theme);
                    append(all, renderSeconds(s, 0.02));
                }
            }
            return all;
        };
        const auto once = script(false);
        CHECK(once == script(true));
        CHECK(once == script(false));
    }

    // The cycle goes through the calm pieces, one after the other, and comes back to them.
    {
        Synth s(42, kRate);
        renderSeconds(s, 0.1);
        for (int step = 0; step < 7; ++step) {
            CHECK(SynthProbe::theme(s) == step % 6);
            SynthProbe::seek(s, SynthProbe::length(step % 6) - 3.5);
            const auto change = renderSeconds(s, 4.5);
            CHECK(quietest(change, kRate) > 0.008);
            renderSeconds(s, 3.0);
        }
        s.setMusicTheme(9);
        renderSeconds(s, 3.5);
        CHECK(SynthProbe::theme(s) == 9);
        s.setMusicTheme(kMusicCycle);
        renderSeconds(s, 3.5);
        CHECK(SynthProbe::theme(s) == 1);
    }
}

int main() {
    testMusic();

    // Music alone: soft, never silent.
    Synth music(42);
    Level m = measure(renderSeconds(music, 30.0));
    std::printf("music: peak %.3f rms %.4f\n", m.peak, m.rms);
    CHECK(m.finite && m.peak < 0.6 && m.rms > 0.01 && m.rms < 0.15);

    // Same seed, same sound.
    Synth a(7), b(7), c(8);
    auto ra = renderSeconds(a, 12.0), rb = renderSeconds(b, 12.0), rc = renderSeconds(c, 12.0);
    CHECK(ra == rb);
    CHECK(ra != rc);

    // Everything at once stays inside the range.
    Synth loud(42);
    AudioState s;
    s.thrust = s.charge = s.tunnel = s.wind = s.danger = s.gate = s.gateTurn = s.water = 1.0f;
    loud.setState(s);
    for (Sound sound : {Sound::Click, Sound::Target, Sound::JumpStart, Sound::JumpEnd, Sound::Land, Sound::Step, Sound::Board, Sound::GateLock,
                        Sound::GateOpen, Sound::GateClose, Sound::GateFail, Sound::GateTravel, Sound::Capture, Sound::Warning, Sound::Ping,
                        Sound::Wade, Sound::Stroke, Sound::Splash, Sound::Drip, Sound::FolkOomri, Sound::FolkVessik, Sound::FolkTaluun})
        loud.trigger(sound);
    Level l = measure(renderSeconds(loud, 8.0));
    std::printf("everything: peak %.3f rms %.4f\n", l.peak, l.rms);
    CHECK(l.finite && l.peak <= 1.0 && l.rms > m.rms);

    // Each effect makes a sound and ends.
    for (Sound sound : {Sound::Click, Sound::Target, Sound::JumpStart, Sound::JumpEnd, Sound::Land, Sound::Step, Sound::Board, Sound::GateLock,
                        Sound::GateOpen, Sound::GateClose, Sound::GateFail, Sound::GateTravel, Sound::Capture, Sound::Warning, Sound::Ping,
                        Sound::Wade, Sound::Stroke, Sound::Splash, Sound::Drip, Sound::FolkOomri, Sound::FolkVessik, Sound::FolkTaluun}) {
        Synth quiet(1);
        AudioState off;
        off.music = 0;
        quiet.setState(off);
        renderSeconds(quiet, 1.0);            // let the music fade out
        Level before = measure(renderSeconds(quiet, 0.5));
        quiet.trigger(sound);
        Level during = measure(renderSeconds(quiet, 1.0));
        renderSeconds(quiet, 6.0);
        Level after = measure(renderSeconds(quiet, 0.5));
        CHECK(during.peak > before.peak + 0.02);
        CHECK(after.peak < 0.01);
    }
    // The calls of the folk of another people stay soft, startled or not.
    for (Sound sound : {Sound::FolkOomri, Sound::FolkVessik, Sound::FolkTaluun})
        for (float pitch : {1.0f, 1.35f}) {
            Synth quiet(3);
            AudioState off;
            off.music = 0;
            quiet.setState(off);
            renderSeconds(quiet, 1.0);
            quiet.trigger(sound, 1.0f, pitch);
            const Level call = measure(renderSeconds(quiet, 1.5));
            CHECK(call.finite && call.peak > 0.03 && call.peak < 0.35);
        }
    // A call is heard from where it is: on its side, fainter and duller further off or behind, and not
    // at all beyond its reach.
    {
        const HeardAt right = heardAt(6, 0, 2, 4, 45), left = heardAt(-6, 0, 2, 4, 45), ahead = heardAt(0, 0, 3, 4, 45);
        CHECK(right.pan > 0.5f && left.pan < -0.5f && std::fabs(ahead.pan) < 0.01f);
        CHECK(std::fabs(right.pan) <= 1.0f && ahead.level > 0.99f);
        const HeardAt near = heardAt(0, 0, 8, 4, 45), far = heardAt(0, 0, 30, 4, 45), behind = heardAt(0, 0, -8, 4, 45), gone = heardAt(0, 0, 46, 4, 45);
        CHECK(far.level < 0.5f * near.level && far.level > 0.0f && gone.level == 0.0f);
        CHECK(far.dull > near.dull && behind.dull > near.dull && near.dull < 0.3f);
        // Panned, it is louder in that ear; dulled, its high notes are gone.
        auto ears = [](float pan, float dull) {
            Synth quiet(5);
            AudioState off;
            off.music = 0;
            quiet.setState(off);
            renderSeconds(quiet, 0.5);
            HeardAt at;
            at.pan = pan;
            at.dull = dull;
            quiet.trigger(Sound::FolkVessik, 1.0f, at);
            return renderSeconds(quiet, 1.2);
        };
        const std::vector<float> panned = ears(0.8f, 0.0f), dulled = ears(0.0f, 0.9f), clear = ears(0.0f, 0.0f);
        double l = 0, r = 0;
        for (size_t i = 0; i + 1 < panned.size(); i += 2) l += double(panned[i]) * panned[i], r += double(panned[i + 1]) * panned[i + 1];
        std::printf("folk call: right/left energy %.1f\n", r / std::max(l, 1e-12));
        CHECK(r > 4.0 * l);
        CHECK(measure(dulled).finite && measure(dulled).rms < 0.5 * measure(clear).rms);
    }
    // The far ear hears a call a little later than the near one, never by more than a head's width; and
    // among walls it rings on after it has ended, without them it does not.
    {
        const HeardAt right = heardAt(6, 0, 2, 4, 45), left = heardAt(-6, 0, 2, 4, 45), ahead = heardAt(0, 0, 3, 4, 45);
        CHECK(right.delay > 0.0004f && right.delay <= float(kEarsDelayS) && left.delay < -0.0004f && std::fabs(ahead.delay) < 1e-6f && right.echo == 0.0f);
        auto call = [](float delay, float echo) {
            Synth quiet(5);
            AudioState off;
            off.music = 0;
            quiet.setState(off);
            renderSeconds(quiet, 0.5);
            HeardAt at;
            at.pan = 0.3f;
            at.delay = delay;
            at.echo = echo;
            quiet.trigger(Sound::FolkVessik, 1.0f, at);
            return renderSeconds(quiet, 2.2);
        };
        // The lag of the left ear behind the right, in samples, where the two agree best.
        auto lagOf = [](const std::vector<float>& buf) {
            int best = 0;
            double most = -1e30;
            for (int lag = -48; lag <= 48; ++lag) {
                double sum = 0;
                for (size_t i = 100; i < 9600; ++i) sum += double(buf[(i + size_t(lag + 48)) * 2]) * buf[(i + 48) * 2 + 1];
                if (sum > most) most = sum, best = lag;
            }
            return best;
        };
        const std::vector<float> late = call(0.0006f, 0.0f), even = call(0.0f, 0.0f), echoed = call(0.0f, 0.5f);
        const int lag = lagOf(late);
        std::printf("folk call: left ear %d samples behind the right (%d without delay)\n", lag, lagOf(even));
        CHECK(std::abs(lag - 29) <= 1 && lagOf(even) == 0);
        // After the call has died away (1.3 s): the tail of the echo, and nothing without it.
        auto tail = [](const std::vector<float>& buf) {
            double e = 0;
            for (size_t i = size_t(1.32 * 48000) * 2; i < size_t(1.6 * 48000) * 2; ++i) e += double(buf[i]) * buf[i];
            return e;
        };
        std::printf("folk call: tail energy %.2e with walls, %.2e without\n", tail(echoed), tail(even));
        CHECK(measure(echoed).finite && measure(echoed).peak < 0.5);
        CHECK(tail(echoed) > 1e-4 && tail(even) < 1e-9);
    }
    // Water laps round who stands in it; with the ears under it the high notes are gone.
    AudioState wet;
    wet.music = 0;
    wet.water = 1;
    auto lapping = [&](float under) {
        Synth sea(1);
        AudioState s1 = wet;
        s1.under = under;
        sea.setState(s1);
        renderSeconds(sea, 2.0);
        sea.trigger(Sound::Splash);
        return renderSeconds(sea, 2.0);
    };
    auto sharpness = [](const std::vector<float>& buf) {       // how much of the sound changes from one sample to the next
        double change = 0, all = 0;
        for (size_t i = 2; i < buf.size(); ++i) change += std::pow(double(buf[i]) - buf[i - 2], 2), all += double(buf[i]) * buf[i];
        return change / all;
    };
    const auto over = lapping(0), under = lapping(1);
    std::printf("splash: rms %.4f over the water, %.4f under it; sharpness %.5f and %.5f\n", measure(over).rms, measure(under).rms, sharpness(over), sharpness(under));
    CHECK(measure(over).finite && measure(under).finite && measure(over).peak <= 1.0 && measure(under).rms > 0.003);
    CHECK(sharpness(under) < 0.2 * sharpness(over));
    // A fainter beat is a fainter sound.
    auto stroke = [&](float level) {
        Synth quiet(1);
        AudioState off;
        off.music = 0;
        quiet.setState(off);
        renderSeconds(quiet, 1.0);
        quiet.trigger(Sound::Stroke, level);
        return measure(renderSeconds(quiet, 1.0)).rms;
    };
    CHECK(stroke(0.3f) < 0.6 * stroke(1.0f));

    // No two beats are alike, none rings on one note, and none drowns the other sounds of the game.
    auto beats = [&](Sound sound, int count, double seconds) {
        Synth quiet(1);
        AudioState off;
        off.music = 0;
        quiet.setState(off);
        renderSeconds(quiet, 1.0);
        std::vector<std::vector<float>> all;
        for (int i = 0; i < count; ++i) {
            quiet.trigger(sound);
            all.push_back(renderSeconds(quiet, seconds));
        }
        return all;
    };
    auto shape = [](const std::vector<float>& buf) {       // its loudness every 20 ms
        std::vector<double> levels;
        for (size_t at = 0; at + 1920 <= buf.size(); at += 1920) {
            double sum = 0;
            for (size_t i = at; i < at + 1920; ++i) sum += double(buf[i]) * buf[i];
            levels.push_back(std::sqrt(sum / 1920));
        }
        return levels;
    };
    auto tonality = [](const std::vector<float>& buf) {    // the largest part of the sound that one steady note makes up
        double all = 0, most = 0;
        for (size_t i = 0; i < buf.size(); i += 2) all += double(buf[i]) * buf[i];
        for (double hz = 100.0; hz < 4000.0; hz *= 1.02) {
            double s = 0, c = 0;
            for (size_t i = 0; i < buf.size(); i += 2) {
                const double a = 2.0 * 3.14159265358979 * hz * double(i / 2) / 48000.0;
                s += buf[i] * std::sin(a), c += buf[i] * std::cos(a);
            }
            most = std::fmax(most, (s * s + c * c) * 2.0 / double(buf.size() / 2));
        }
        return most / all;
    };
    const double landing = measure(beats(Sound::Land, 1, 0.6)[0]).rms;
    for (Sound sound : {Sound::Wade, Sound::Stroke, Sound::Splash, Sound::Drip}) {
        const auto takes = beats(sound, 4, 2.8);
        double alike = 0, note = 0, peak = 0;
        for (size_t i = 0; i < takes.size(); ++i) {
            note = std::fmax(note, tonality(takes[i]));
            peak = std::fmax(peak, measure(takes[i]).peak);
            const auto a = shape(takes[i]), b = shape(takes[(i + 1) % takes.size()]);
            double ab = 0, aa = 0, bb = 0;
            for (size_t k = 0; k < a.size(); ++k) ab += a[k] * b[k], aa += a[k] * a[k], bb += b[k] * b[k];
            alike = std::fmax(alike, ab / std::sqrt(aa * bb));
        }
        std::printf("water sound %d: likeness of two takes %.3f, part of one note %.3f, peak %.2f\n", int(sound), alike, note, peak);
        CHECK(alike < 0.985 && note < 0.10 && peak < 0.95);
        CHECK(measure(beats(sound, 1, 0.6)[0]).rms < landing * (sound == Sound::Splash ? 1.3 : 0.7));
    }

    if (failures) {
        std::printf("%d check(s) failed\n", failures);
        return 1;
    }
    std::printf("all audio tests passed\n");
    return 0;
}
