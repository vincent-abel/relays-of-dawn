#include "audio/synth.h"

#include <algorithm>
#include <cmath>

#include "core/math.h"

namespace wx {

namespace {

constexpr double kTau = 2.0 * kPi;
constexpr double kChordSeconds = 18.0, kChordFade = 6.5;
// Eight evolving cinematic chords (D Dorian / F Lydian cosmic arc):
// Dm9, Bbmaj9, Fmaj9, C6/9, Gm9, Ebmaj9, Dm11, Asus4
constexpr int kChords[8][5] = {
    {38, 45, 53, 60, 64},  // Dm9
    {34, 41, 50, 57, 60},  // Bbmaj9
    {41, 48, 57, 64, 67},  // Fmaj9
    {36, 43, 52, 57, 62},  // C6/9
    {43, 50, 58, 65, 69},  // Gm9
    {39, 46, 55, 62, 65},  // Ebmaj9
    {38, 45, 55, 60, 64},  // Dm11
    {45, 52, 57, 62, 64},  // Asus4
};
// Expressive upper-register melodic intervals (semitones above root/scale) for felt-piano motifs.
constexpr int kMotifNotes[8] = {62, 64, 65, 69, 72, 74, 76, 81};

double midiHz(int note) { return 440.0 * std::pow(2.0, (note - 69) / 12.0); }
float softClip(float x) { return std::tanh(x); }
// One-pole low-pass: `memory` follows `in`, faster for a higher cutoff.
float lowpass(float& memory, float in, double cutoffHz, double dt) {
    memory += float(1.0 - std::exp(-kTau * cutoffHz * dt)) * (in - memory);
    return memory;
}

}  // namespace

Synth::Synth(uint64_t seed, int sampleRate) : rate_(sampleRate), dt_(1.0 / sampleRate), rng_(hashCombine(seed, 0x534F554Eull)) {
    delayL_.assign(size_t(sampleRate * 0.47), 0.0f);
    delayR_.assign(size_t(sampleRate * 0.61), 0.0f);
    // Mutually prime lengths, so that the combs do not ring on one note.
    early_.data.assign(size_t(sampleRate * 0.0213), 0.0f);
    const double combs[4] = {0.0297, 0.0371, 0.0411, 0.0437}, passes[2] = {0.0050, 0.0017};
    for (int i = 0; i < 4; ++i) combs_[i].data.assign(size_t(sampleRate * combs[i]), 0.0f);
    for (int i = 0; i < 2; ++i) passes_[i].data.assign(size_t(sampleRate * passes[i]), 0.0f);
}

// One sample of the echo of what was sent to it; adds it to both sides, a little differently to each.
float Synth::echoes(float in, float& left, float& right) {
    auto tap = [](Line& l) -> float& { return l.data[l.at % l.data.size()]; };
    float& first = tap(early_);
    const float reflected = first;
    first = in;
    ++early_.at;
    float c[4];
    for (int i = 0; i < 4; ++i) {
        float& slot = tap(combs_[i]);
        c[i] = slot;
        // Each pass round loses some of its high notes, as sound does on plaster and stone.
        combs_[i].memory = lowpass(combs_[i].memory, c[i], 3200.0, dt_);
        slot = in + combs_[i].memory * 0.72f;
        ++combs_[i].at;
    }
    float wet = (c[0] + c[1] + c[2] + c[3]) * 0.25f;
    for (Line& p : passes_) {
        float& slot = tap(p);
        const float held = slot, out = held - 0.6f * wet;
        slot = wet + 0.6f * out;
        ++p.at;
        wet = out;
    }
    const float spread = (c[0] - c[3]) * 0.15f;
    left += reflected * 0.35f + wet + spread;
    right += reflected * 0.30f + wet - spread;
    return wet;
}

void Synth::setState(const AudioState& state) {
    std::lock_guard<std::mutex> lock(mutex_);
    target_ = state;
}

Synth::Voice Synth::voice(Sound sound, float pan, float pitch, float level, float dull) {
    Voice v{};
    v.sound = sound;
    v.pan = pan;
    v.pitch = pitch;
    v.level = level;
    v.dull = dull;
    return v;
}

void Synth::trigger(Sound sound, float level) { trigger(sound, level, 1.0f); }

void Synth::trigger(Sound sound, float level, float pitch) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (voices_.size() >= 32) return;
    const float pan = float(rng_.range(-0.3, 0.3));
    Voice v = voice(sound, pan, float(rng_.range(0.92, 1.08)) * pitch, level, 0.0f);
    v.bubbles.random = uint32_t(rng_.range(1.0, 4.0e9));
    for (float& x : v.vary) x = v.bubbles.chance() * 2.0f - 1.0f;
    voices_.push_back(v);
}

void Synth::trigger(Sound sound, float pitch, const HeardAt& at) {
    if (at.level <= 1e-4f) return;
    std::lock_guard<std::mutex> lock(mutex_);
    if (voices_.size() >= 32) return;
    Voice v = voice(sound, std::clamp(at.pan, -1.0f, 1.0f), float(rng_.range(0.92, 1.08)) * pitch, at.level, std::clamp(at.dull, 0.0f, 1.0f));
    v.lag = float(std::clamp(double(at.delay), -kEarsDelayS, kEarsDelayS) * rate_);
    v.echo = std::clamp(at.echo, 0.0f, 1.0f);
    v.bubbles.random = uint32_t(rng_.range(1.0, 4.0e9));
    for (float& x : v.vary) x = v.bubbles.chance() * 2.0f - 1.0f;
    voices_.push_back(v);
}

HeardAt heardAt(double right, double up, double ahead, double refM, double rangeM) {
    HeardAt h;
    const double d = std::sqrt(right * right + up * up + ahead * ahead);
    if (d >= rangeM) {
        h.level = 0.0f;
        h.dull = 1.0f;
        return h;
    }
    // Both ears hear it, the nearer more: never wholly on one side; and the far one a little later.
    h.pan = d > 1e-6 ? float(0.8 * right / std::max(d, 0.5)) : 0.0f;
    h.delay = d > 1e-6 ? float(kEarsDelayS * std::clamp(right / std::max(d, 0.5), -1.0, 1.0)) : 0.0f;
    const double fade = 1.0 - std::clamp((d - 0.7 * rangeM) / (0.3 * rangeM), 0.0, 1.0);
    h.level = float(refM / std::max(d, refM) * fade * fade * (3.0 - 2.0 * fade));
    const double far = std::clamp((d - refM) / std::max(rangeM - refM, 1e-6), 0.0, 1.0);
    const double behind = d > 1e-6 ? std::max(0.0, -ahead / d) : 0.0;
    h.dull = float(std::min(1.0, 0.75 * far + 0.3 * behind));
    return h;
}

float Synth::Bubbles::chance() {
    random = random * 1664525u + 1013904223u;
    return float(random >> 8) / 16777216.0f;
}

void Synth::Bubbles::pour(double perSecond, double small, double large, float level, double dt) {
    if (double(chance()) >= perSecond * dt) return;
    for (Bubble& b : all) {
        if (b.level > 1e-4f) continue;
        // A bubble in water: its note goes as one over its radius, and the smaller it is the sooner it
        // dies; as it nears the surface the note rises (Minnaert; van den Doel's sounds of liquids).
        const double mm = small * std::pow(large / small, std::pow(double(chance()), 1.5)), m = mm / 1000.0;
        const double dies = 0.13 / m + 0.0072 * std::pow(m, -1.5);
        b.turns = 0;
        b.hz = 3.26 / m;
        b.risePerS = dies * (0.04 + 0.16 * chance());
        b.level = level * float(0.25 + 0.75 * std::pow(double(chance()), 2.0)) * float(std::sqrt(mm / 3.0));
        b.keep = float(std::exp(-dies * dt));
        return;
    }
}

float Synth::Bubbles::sound(double dt) {
    float sum = 0;
    for (Bubble& b : all) {
        if (b.level <= 1e-4f) continue;
        sum += b.level * float(std::sin(kTau * b.turns) * smoothstep(0.0, 1.2, b.turns));      // it swells over its first turn, or it would click
        b.turns += b.hz * dt;
        b.hz *= 1.0 + b.risePerS * dt;
        b.level *= b.keep;
    }
    return sum;
}

float Synth::noise() {
    noiseState_ = noiseState_ * 1664525u + 1013904223u;
    return float(noiseState_ >> 8) * (2.0f / 16777216.0f) - 1.0f;
}

// One sample of a short effect; clears `alive` when it has finished.
float Synth::oneShot(Voice& v, bool& alive) {
    const double t = v.time;
    v.time += dt_;
    auto sine = [&](double hz) { return float(std::sin(kTau * hz * v.pitch * t)); };
    auto decay = [&](double seconds) { return float(std::exp(-t / seconds)); };
    // Noise between two pitches, the rush of every sound of water: it falls off above like that of
    // torn water, and is ragged, as no sheet of water breaks evenly.
    auto water = [&](double top, double bottom) {
        const float body = lowpass(v.low[3], lowpass(v.low[0], noise(), top * v.pitch, dt_), top * 1.8 * v.pitch, dt_);
        const float ragged = std::fabs(lowpass(v.low[2], noise(), 22.0, dt_)) * 42.0f;
        return (body - lowpass(v.low[1], body, bottom, dt_)) * (0.45f + std::min(ragged, 1.6f));
    };
    auto hump = [&](double at, double wide) { return float(std::exp(-std::pow((t - at) / wide, 2.0))); };
    alive = true;
    switch (v.sound) {
        case Sound::Click: {
            // Crisp holographic glass tap: warm damped transient with subtle airy shimmer.
            alive = t < 0.085;
            const float env = float(saturate(t * 900.0)) * decay(0.014);
            const float glass = float(std::sin(kTau * 920.0 * v.pitch * t) * 0.55 +
                                      std::sin(kTau * 1840.0 * v.pitch * t + 0.5) * 0.30) * env;
            const float tap = lowpass(v.low[0], noise(), 2800.0, dt_) * decay(0.006);
            return (glass * 0.22f + tap * 0.14f);
        }
        case Sound::Target: {
            // Clean crystalline two-note telemetry lock.
            alive = t < 0.28;
            const float a = float(saturate(t * 450.0)) * decay(0.065) *
                            float(std::sin(kTau * 740.0 * v.pitch * t) + 0.35 * std::sin(kTau * 1480.0 * v.pitch * t));
            const double u = std::max(t - 0.065, 0.0);
            const float b = t > 0.065 ? float(saturate(u * 450.0) * std::exp(-u / 0.095) *
                                              (std::sin(kTau * 1108.7 * v.pitch * u) + 0.30 * std::sin(kTau * 2217.5 * v.pitch * u)))
                                      : 0.0f;
            return (a * 0.14f + b * 0.16f);
        }
        case Sound::JumpStart: {
            alive = t < 1.4;
            float sweep = float(std::sin(kTau * (90.0 * t + 420.0 * t * t)));    // rising whine
            const float air = lowpass(v.low[0], noise(), 600.0 + 2400.0 * saturate(t / 1.2), dt_);
            return (sweep * 0.20f + air * 0.16f * float(saturate(t / 1.2))) * float(saturate(t * 6.0)) * float(saturate((1.4 - t) * 4.0));
        }
        case Sound::JumpEnd: {
            alive = t < 1.6;
            const float air = lowpass(v.low[0], noise(), 950.0, dt_);
            return float(std::sin(kTau * (70.0 * t - 14.0 * t * t))) * decay(0.45) * 0.55f + air * decay(0.14) * 0.24f;
        }
        case Sound::Land: {
            // Heavy hydraulic touchdown: pitch-swept sub thud + filtered pneumatic compression.
            alive = t < 0.65;
            const float thud = float(std::sin(kTau * (78.0 * t - 26.0 * t * t))) * decay(0.13) * 0.56f;
            const float grit = lowpass(v.low[0], noise(), 650.0, dt_) * decay(0.055) * 0.34f;
            const float hiss = (lowpass(v.low[1], noise(), 2400.0, dt_) - lowpass(v.low[2], noise(), 800.0, dt_)) *
                               hump(0.12, 0.09) * 0.14f;
            return thud + grit + hiss;
        }
        case Sound::Step: {
            // Realistic two-stage Foley footstep: heel impact + toe roll & granular earth/stone grit.
            alive = t < 0.16;
            const double p = double(v.pitch) * (1.0 + 0.06 * v.vary[0]);
            const double toeAt = 0.058 + 0.014 * v.vary[1];
            const float heelEnv = float(saturate(t * 320.0)) * float(std::exp(-t / (0.018 + 0.004 * v.vary[2])));
            const float toeEnv = hump(toeAt, 0.022 + 0.005 * v.vary[3]);
            // Pitch-swept boot sole thump (115 Hz -> 48 Hz, low-passed so it never beeps).
            const float sole = float(std::sin(kTau * (115.0 * t - 340.0 * t * t) * p)) *
                               float(saturate(t * 280.0)) * float(std::exp(-t / 0.026));
            // Band-passed earth/gravel/stone crunch with micro-grain modulation.
            const float raw = noise();
            const float lp1 = lowpass(v.low[0], raw, (1450.0 + 550.0 * v.vary[2]) * p, dt_);
            const float grit = lp1 - lowpass(v.low[1], lp1, 290.0, dt_);
            const float grain = 0.55f + 0.45f * std::fabs(lowpass(v.low[2], noise(), 95.0, dt_)) * 8.0f;
            const float heelGrit = grit * heelEnv * std::min(grain, 1.55f);
            const float lpToe = lowpass(v.low[3], raw, (2350.0 + 450.0 * v.vary[0]) * p, dt_);
            const float toeScuff = (lpToe - lp1 * 0.45f) * toeEnv;
            return sole * 0.13f + heelGrit * 0.24f + toeScuff * 0.11f;
        }
        case Sound::Board: {
            alive = t < 0.7;
            const float air = lowpass(v.low[0], noise(), 1100.0, dt_);
            return float(std::sin(kTau * (145.0 * t - 35.0 * t * t))) * decay(0.09) * 0.28f + air * decay(0.24) * 0.14f;
        }
        case Sound::GateLock: {
            // Relays of Dawn glyph lock: warm cathedral bronze & quartz harmonic chime + resonant basalt sub-thump.
            alive = t < 1.9;
            const double p = double(v.pitch) * (1.0 + 0.015 * v.vary[0]);
            const float atk = float(saturate(t * 110.0));
            // Warm basalt sub-impulse (110 Hz -> 62 Hz).
            const float sub = float(std::sin(kTau * (108.0 * t - 28.0 * t * t))) *
                              float(saturate(t * 180.0)) * float(std::exp(-t / 0.20)) * 0.20f;
            // Warm bronze-and-quartz fifth/ninth chordal chime (D4, A4, E5, A5) with gentle harmonic shimmer.
            const double vib = 0.0025 * std::sin(kTau * 3.8 * t);
            const double f0 = 293.66 * p * (1.0 + vib);
            const float chime = float(
                std::sin(kTau * f0 * t) * 0.42 * std::exp(-t / 0.72) +
                std::sin(kTau * f0 * 1.5 * t + 0.3) * 0.34 * std::exp(-t / 0.58) +
                std::sin(kTau * f0 * 2.25 * t + 1.0) * 0.22 * std::exp(-t / 0.42) +
                std::sin(kTau * f0 * 3.0 * t + 1.8) * 0.13 * std::exp(-t / 0.28)
            ) * atk * 0.18f;
            // Soft filtered air-spark transient (no harsh unfiltered click).
            const float spark = lowpass(v.low[0], noise(), 2400.0, dt_) * float(std::exp(-t / 0.028)) * 0.09f;
            return sub + chime + spark;
        }
        case Sound::GateOpen: {
            // Relays of Dawn portal ignition: deep basalt sub-swell, silky harmonic light-curtain rush,
            // and soaring cathedral major-9th brass/glass bloom.
            alive = t < 4.5;
            const float subEnv = float(saturate(t / 0.55)) * float(std::exp(-std::max(t - 0.9, 0.0) / 1.35));
            const float sub = float(std::sin(kTau * (42.0 * t + 18.0 * t * saturate(t / 1.1))) * 0.65 +
                                    std::sin(kTau * (84.0 * t + 36.0 * t * saturate(t / 1.1))) * 0.35) * subEnv * 0.24f;
            // Silky band-passed light-curtain rush sweeping smoothly upward.
            const double cut = 320.0 + 2100.0 * saturate(t / 0.85) * std::exp(-std::max(t - 1.1, 0.0) / 1.8);
            const float lp = lowpass(v.low[0], noise(), cut, dt_);
            const float curtain = (lp - lowpass(v.low[1], lp, 180.0, dt_)) * hump(0.80, 0.52) * 0.24f;
            // Soaring Dadd9 cathedral harmonic bloom (D3, A3, E4, F#4, A4, D5).
            const float chordEnv = float(saturate((t - 0.28) / 0.65)) * float(std::exp(-std::max(t - 1.35, 0.0) / 1.45));
            const float chorus = float(0.82 + 0.18 * std::sin(kTau * 1.9 * t));
            const float chord = float(
                std::sin(kTau * 146.83 * t) * 0.34 +
                std::sin(kTau * 220.00 * t + 0.4) * 0.30 +
                std::sin(kTau * 329.63 * t + 0.9) * 0.24 +
                std::sin(kTau * 369.99 * t + 1.5) * 0.18 +
                std::sin(kTau * 440.00 * t + 2.1) * 0.16 +
                std::sin(kTau * 587.33 * t + 0.6) * 0.11
            ) * chordEnv * chorus * 0.20f;
            return sub + curtain + chord;
        }
        case Sound::GateClose: {
            // Graceful descending cathedral resonance + warm air-collapse whoosh.
            alive = t < 1.8;
            const float env = float(saturate(t * 10.0)) * float(std::exp(-t / 0.55));
            const float tone = float(std::sin(kTau * (440.0 * t - 95.0 * t * t)) * 0.48 +
                                     std::sin(kTau * (293.66 * t - 62.0 * t * t) + 0.6) * 0.38 +
                                     std::sin(kTau * (146.83 * t - 30.0 * t * t)) * 0.26) * env * 0.16f;
            const float lp = lowpass(v.low[0], noise(), 1200.0 * std::exp(-t / 0.7), dt_);
            const float hush = (lp - lowpass(v.low[1], lp, 140.0, dt_)) * hump(0.45, 0.30) * 0.16f;
            return tone + hush;
        }
        case Sound::Ping: {
            // Deep-space sonar harmonic ping + shimmering filtered echo.
            alive = t < 1.8;
            const float atk = float(saturate(t * 260.0));
            const float note = (sine(1174.66) * 0.72f + sine(2349.32) * 0.28f) * atk * decay(0.24) * 0.18f;
            const double back = std::max(t - 0.52, 0.0);
            const float echo = t > 0.52 ? float((std::sin(kTau * 1174.66 * back) * 0.75 + std::sin(kTau * 1760.0 * back) * 0.25) *
                                                saturate(back * 160.0) * std::exp(-back / 0.34)) * 0.075f
                                        : 0.0f;
            return note + echo;
        }
        case Sound::GateFail: {
            // Muted basalt dissonance (damped low bronze thud, not an irritating buzz).
            alive = t < 0.75;
            const float env = float(saturate(t * 60.0)) * float(std::exp(-t / 0.24));
            const float a = float(std::sin(kTau * 138.59 * t) * 0.55 + std::sin(kTau * 146.83 * t + 0.4) * 0.45);
            const float b = t > 0.22 ? float(std::sin(kTau * 110.0 * (t - 0.22)) * std::exp(-(t - 0.22) / 0.22)) * 0.6f : 0.0f;
            return (a * env + b) * 0.20f;
        }
        case Sound::GateTravel: {
            // Immersive filtered light-tunnel whoosh + warm harmonic Doppler sweep.
            alive = t < 1.9;
            const double cut = 260.0 + 2600.0 * hump(0.65, 0.45);
            const float lp = lowpass(v.low[0], noise(), cut, dt_);
            const float rush = (lp - lowpass(v.low[1], lp, 120.0, dt_)) * hump(0.65, 0.45) * 0.36f;
            const float sweep = float(std::sin(kTau * (110.0 * t + 190.0 * t * t)) * 0.60 +
                                      std::sin(kTau * (165.0 * t + 285.0 * t * t) + 0.7) * 0.40) * hump(0.75, 0.48) * 0.18f;
            return rush + sweep;
        }
        case Sound::Capture:
            alive = t < 5.5;
            return float(std::sin(kTau * (48.0 * t - 2.5 * t * t))) * float(saturate(t * 2.0)) * float(saturate((5.5 - t) * 0.6)) * 0.4f *
                   (0.7f + 0.3f * float(std::sin(kTau * 6.0 * t)));
        case Sound::Wade: {
            // A leg drawn through shallow water: it parts with a slosh, runs off and closes again over
            // the air it dragged in.
            alive = t < 0.95;
            const double later = 0.34 + 0.07 * v.vary[0];
            const float push = hump(0.10 + 0.02 * v.vary[1], 0.065 + 0.018 * v.vary[2]), close = hump(later, 0.12 + 0.03 * v.vary[1]) * (0.8f + 0.35f * v.vary[3]);
            v.bubbles.pour(40.0 * push + 85.0 * close, 1.1, 5.5, 0.13f, dt_);
            return water(800.0 + 1500.0 * push + 300.0 * close, 240.0) * (push * 0.46f + close * 0.27f) + v.bubbles.sound(dt_) * 0.60f;
        }
        case Sound::Stroke: {
            // A hand that enters the water, pulls through it, and the bubbles it dragged down.
            alive = t < 1.2;
            const double pullAt = 0.31 + 0.06 * v.vary[0];
            const float entry = decay(0.045 + 0.015 * v.vary[1]) * float(saturate(t * 120.0)), pull = hump(pullAt, 0.16 + 0.035 * v.vary[2]) * (0.85f + 0.3f * v.vary[3]);
            v.bubbles.pour(70.0 * hump(0.07, 0.05) + 75.0 * hump(pullAt + 0.06, 0.15) + 14.0 * hump(0.70, 0.18), 1.2, 6.5, 0.13f, dt_);
            return water(650.0 + 2000.0 * entry + 350.0 * pull, 170.0) * (entry * 0.50f + pull * 0.46f) + v.bubbles.sound(dt_) * 0.70f;
        }
        case Sound::Splash: {
            // A body falls in: the crash of the water thrown up, the hollow that closes with the gulp of
            // a few large bubbles, and the drops that rain back.
            alive = t < 2.6;
            const double closes = 0.20 + 0.05 * v.vary[0];
            const float crash = decay(0.15 + 0.03 * v.vary[1]) * float(saturate(t * 140.0)), back = hump(0.46 + 0.08 * v.vary[2], 0.22);
            const float rain = float(saturate((t - 0.3) * 4.0) * std::exp(-std::max(t - 0.5, 0.0) / 0.42));
            v.bubbles.pour(55.0 * hump(closes, 0.07) + 10.0 * back, 6.0, 15.0, 0.16f, dt_);
            v.bubbles.pour(90.0 * crash + 60.0 * back + 130.0 * rain, 1.0, 4.5, 0.11f, dt_);
            return water(800.0 + 3400.0 * crash + 900.0 * rain, 110.0) * (crash * 0.95f + back * 0.48f + rain * 0.13f) + v.bubbles.sound(dt_) * 0.75f;
        }
        case Sound::Drip: {
            // Out of the water: it streams off him, then drips.
            alive = t < 2.0;
            const float stream = decay(0.34 + 0.08 * v.vary[0]) * float(saturate(t * 12.0));
            v.bubbles.pour(95.0 * stream + (t < 1.75 ? 7.0 : 0.0), 1.05, 2.9, 0.11f, dt_);
            return water(1700.0, 420.0) * stream * 0.50f + v.bubbles.sound(dt_) * 0.60f;
        }
        case Sound::FolkOomri: {
            // A low warbling coo that rises, and the breath behind it.
            alive = t < 0.8;
            const double f = 190.0 * v.pitch, phase = kTau * (f * t + 0.55 * f * t * t) + 0.7 * std::sin(kTau * (7.5 + v.vary[0]) * t);
            const float env = float(saturate(t * 25.0)) * decay(0.20 + 0.05 * v.vary[1]);
            const float voice = float(std::sin(phase) + 0.30 * std::sin(2.0 * phase) + 0.12 * std::sin(3.0 * phase));
            const float breath = lowpass(v.low[0], noise(), 900.0, dt_);
            return (voice * 0.16f + breath * 0.5f) * env;
        }
        case Sound::FolkVessik: {
            // Two strokes on a crystal: clear partials that are not a chord, ringing out.
            alive = t < 1.3;
            const double f = 880.0 * v.pitch * (1.0 + 0.03 * v.vary[0]);
            auto struck = [&](double at, double hz, float level) {
                if (t < at) return 0.0f;
                const double u = t - at;
                return level * float(std::sin(kTau * hz * u) * std::exp(-u / 0.45) + 0.45 * std::sin(kTau * hz * 2.76 * u) * std::exp(-u / 0.22) +
                                     0.20 * std::sin(kTau * hz * 5.40 * u) * std::exp(-u / 0.10)) * float(saturate(u * 400.0));
            };
            return (struck(0.0, f, 1.0f) + struck(0.09 + 0.02 * v.vary[1], f * 1.5, 0.6f)) * 0.07f;
        }
        case Sound::FolkTaluun: {
            // A breathy hum that swells and sinks, two voices beating against each other.
            alive = t < 1.2;
            const double f = 250.0 * v.pitch;
            const float swell = hump(0.34 + 0.05 * v.vary[0], 0.20);
            const double glide = f * t - 18.0 * t * t;
            const float hum = float(std::sin(kTau * glide) + 0.8 * std::sin(kTau * (glide + 3.1 * t)) + 0.25 * std::sin(kTau * 2.0 * glide));
            const float airIn = lowpass(v.low[0], noise(), 1300.0, dt_);
            const float air = airIn - lowpass(v.low[1], airIn, 380.0, dt_);
            return (hum * 0.06f + air * 0.35f) * swell;
        }
        case Sound::Warning:
            alive = t < 0.5;
            return sine(660) * ((t < 0.14 || (t > 0.24 && t < 0.38)) ? 0.20f : 0.0f);
    }
    alive = false;
    return 0.0f;
}

// One stereo sample of the music: 8-chord lush cosmic pad with slow filter movement,
// warm sub-bass pedal, and expressive felt-piano / celesta melodic motifs in stereo shimmer delay.
void Synth::music(float& left, float& right) {
    const double position = time_ / kChordSeconds;
    const int index = int(position);
    const double within = (position - index) * kChordSeconds;
    const double fade = saturate((within - (kChordSeconds - kChordFade)) / kChordFade);
    float padL = 0, padR = 0;
    for (int layer = 0; layer < 2; ++layer) {
        const int* chord = kChords[(index + layer) % 8];
        const double level = layer == 0 ? std::cos(fade * kPi / 2) : std::sin(fade * kPi / 2);
        if (level < 1e-4) continue;
        // Deep warm sub-bass root pedal (one octave below lowest chord note).
        const double subHz = midiHz(chord[0] - 12);
        const double sub = std::sin(kTau * subHz * time_) * 0.42 * level;
        padL += float(sub * 0.5);
        padR += float(sub * 0.5);
        for (int n = 0; n < 5; ++n) {
            const double hz = midiHz(chord[n]);
            const double breathe = 0.62 + 0.38 * std::sin(kTau * (0.029 + 0.013 * n) * time_ + n * 1.7);
            // Warm analog-style harmonic blend (fundamental + gentle 2nd & 3rd harmonics, detuned stereo pair).
            const double pA = kTau * hz * time_;
            const double pB = kTau * hz * 1.0038 * time_ + 0.9 + n * 0.4;
            const double voiceA = std::sin(pA) + 0.24 * std::sin(2.0 * pA) + 0.08 * std::sin(3.0 * pA);
            const double voiceB = std::sin(pB) + 0.24 * std::sin(2.0 * pB) + 0.08 * std::sin(3.0 * pB);
            const double w = breathe * level / (1.0 + n * 0.38);
            const double pan = 0.5 + 0.36 * std::sin(n * 2.3 + 0.4);
            padL += float((voiceA * (1.0 - pan) + voiceB * pan * 0.35) * w * 0.44);
            padR += float((voiceB * pan + voiceA * (1.0 - pan) * 0.35) * w * 0.44);
        }
    }
    // Slow breathing low-pass filter sweep across the analog pad (480 Hz .. 1550 Hz).
    const double padCut = 880.0 + 520.0 * std::sin(kTau * 0.023 * time_) + 150.0 * std::sin(kTau * 0.061 * time_ + 1.1);
    padL = lowpass(filter_[15], padL, padCut, dt_);
    padR = lowpass(filter_[16], padR, padCut, dt_);

    // Expressive felt-piano / celesta melodic phrases (3-4 note arpeggios locked to current chord harmony).
    if (time_ >= nextBell_) {
        const int* activeChord = kChords[index % 8];
        if (motifLeft_ <= 0) {
            motifLeft_ = rng_.rangeInt(2, 4);
            motifStep_ = rng_.rangeInt(0, 4);
        }
        int midi = activeChord[motifStep_ % 5] + 12;
        if (rng_.range(0.0, 1.0) < 0.35) midi = kMotifNotes[rng_.rangeInt(0, 7)];
        const double pan = 0.22 + 0.56 * ((motifStep_ % 4) / 3.0) + rng_.range(-0.08, 0.08);
        const float vel = float(rng_.range(0.65, 1.0));
        bells_.push_back({midiHz(midi), 0.0, std::clamp(pan, 0.15, 0.85), rng_.range(2.2, 3.6), vel});
        motifStep_ += rng_.rangeInt(1, 2);
        --motifLeft_;
        nextBell_ = time_ + (motifLeft_ > 0 ? rng_.range(0.55, 1.15) : rng_.range(3.2, 6.8));
    }
    float bellL = 0, bellR = 0;
    for (Bell& bell : bells_) {
        const double t = bell.time;
        // Soft felt-hammer attack (12 ms) + warm piano/celesta harmonic decay.
        const double atk = saturate(t * 95.0);
        const double env1 = std::exp(-t / bell.dur) * atk;
        const double env2 = std::exp(-t / (bell.dur * 0.38)) * atk;
        const double env3 = std::exp(-t / 0.18) * atk;
        const double tone = (std::sin(kTau * bell.freq * t) * env1 +
                             0.28 * std::sin(kTau * bell.freq * 2.0 * t + 0.2) * env2 +
                             0.10 * std::sin(kTau * bell.freq * 3.0 * t + 0.7) * env3) *
                            bell.vel;
        bellL += float(tone * (1.0 - bell.pan));
        bellR += float(tone * bell.pan);
        bell.time += dt_;
    }
    std::erase_if(bells_, [](const Bell& b) { return b.time > 9.0; });

    // Lush stereo ping-pong delay with warm high-frequency damping.
    const float echoL = delayL_[delayPos_ % delayL_.size()], echoR = delayR_[delayPos_ % delayR_.size()];
    const float dampL = lowpass(filter_[17], echoL, 1900.0, dt_);
    const float dampR = lowpass(filter_[18], echoR, 1900.0, dt_);
    const float dryL = padL * 0.105f + bellL * 0.058f;
    const float dryR = padR * 0.105f + bellR * 0.058f;
    delayL_[delayPos_ % delayL_.size()] = dryL * 0.58f + dampR * 0.56f;
    delayR_[delayPos_ % delayR_.size()] = dryR * 0.58f + dampL * 0.56f;
    ++delayPos_;
    left = lowpass(filter_[8], dryL + dampL * 0.78f, 2800.0, dt_);
    right = lowpass(filter_[9], dryR + dampR * 0.78f, 2800.0, dt_);
}

void Synth::render(float* out, int frames) {
    std::vector<Voice> voices;
    AudioState target;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        voices.swap(voices_);
        target = target_;
    }
    const float ease = float(1.0 - std::exp(-dt_ / 0.08));     // continuous sounds follow the game smoothly
    for (int i = 0; i < frames; ++i) {
        state_.thrust += (target.thrust - state_.thrust) * ease;
        state_.charge += (target.charge - state_.charge) * ease;
        state_.tunnel += (target.tunnel - state_.tunnel) * ease;
        state_.wind += (target.wind - state_.wind) * ease;
        state_.danger += (target.danger - state_.danger) * ease;
        state_.gate += (target.gate - state_.gate) * ease;
        state_.gateTurn += (target.gateTurn - state_.gateTurn) * ease;
        state_.water += (target.water - state_.water) * ease;
        state_.under += (target.under - state_.under) * ease;
        state_.music += (target.music - state_.music) * ease;
        state_.effects += (target.effects - state_.effects) * ease;
        state_.master += (target.master - state_.master) * ease;

        float left = 0, right = 0;
        music(left, right);
        left *= state_.music;
        right *= state_.music;

        const float white = noise();
        // Engines: a low drone that rises with the thrust, and the hiss of the exhaust.
        phase_[0] += dt_ * (46.0 + 30.0 * state_.thrust);
        const float drone = float(2.0 * (phase_[0] - std::floor(phase_[0])) - 1.0);
        float engine = lowpass(filter_[0], drone, 180.0 + 500.0 * state_.thrust, dt_) * 0.30f + lowpass(filter_[1], white, 900.0, dt_) * 0.18f;
        engine *= state_.thrust * state_.thrust;

        // Hyperdrive: a rising tone while it charges, then the wash of the tunnel.
        phase_[1] += dt_ * (70.0 + 520.0 * state_.charge * state_.charge);
        float hyper = float(std::sin(kTau * phase_[1])) * state_.charge * 0.16f;
        const float wash = lowpass(filter_[2], white, 500.0 + 350.0 * std::sin(kTau * 0.21 * time_), dt_);
        phase_[2] += dt_ * 311.0; phase_[3] += dt_ * 466.5; phase_[4] += dt_ * 622.0;
        const float shimmer = float(std::sin(kTau * phase_[2]) + std::sin(kTau * phase_[3] + 1.0) + std::sin(kTau * phase_[4] + 2.0)) *
                              float(0.5 + 0.5 * std::sin(kTau * 0.4 * time_));
        hyper += (wash * 0.9f + shimmer * 0.035f) * state_.tunnel * 0.5f;

        // Air, black hole and gate.
        const float wind = lowpass(filter_[3], white, 700.0 + 900.0 * state_.wind, dt_) * state_.wind * 0.45f;
        phase_[5] += dt_ * 33.0;
        const float rumble = float(std::sin(kTau * phase_[5])) * float(0.7 + 0.3 * std::sin(kTau * 3.1 * time_)) * state_.danger * 0.35f;
        // Open Relays of Dawn portal idle hum: warm cathedral harmonic chord + silky airy curtain shimmer.
        phase_[6] += dt_ * 73.42; phase_[7] += dt_ * 110.0; phase_[8] += dt_ * 164.81;
        const float gateShimmerLp = lowpass(filter_[4], white, 780.0 + 320.0 * std::sin(kTau * 0.37 * time_), dt_);
        const float gateAir = gateShimmerLp - lowpass(filter_[5], gateShimmerLp, 220.0, dt_);
        const float gate = (float(std::sin(kTau * phase_[6]) * 0.50 + std::sin(kTau * phase_[7] + 0.5) * 0.36 +
                                  std::sin(kTau * phase_[8] + 1.2) * 0.22) *
                            float(0.78 + 0.22 * std::sin(kTau * 0.9 * time_)) * 0.11f +
                            gateAir * 0.18f) * state_.gate;

        // Dialing energy alignment: deep warm basalt harmonic resonance swelling cleanly (zero stone-grinding static).
        phase_[10] += dt_ * (55.0 + 18.4 * state_.gateTurn);
        phase_[11] += dt_ * (110.0 + 36.8 * state_.gateTurn);
        phase_[12] += dt_ * (220.0 + 73.6 * state_.gateTurn);
        const float dialAir = lowpass(filter_[10], white, 520.0 + 480.0 * state_.gateTurn, dt_);
        const float dialBreath = dialAir - lowpass(filter_[11], dialAir, 140.0, dt_);
        const float grind = (float(std::sin(kTau * phase_[10]) * 0.45 + std::sin(kTau * phase_[11] + 0.4) * 0.32 +
                                   std::sin(kTau * phase_[12] + 1.1) * 0.16) *
                             float(0.75 + 0.25 * std::sin(kTau * 2.6 * time_)) * 0.14f +
                             dialBreath * 0.14f) * state_.gateTurn;

        // Water lapping round the body, in slow uneven waves; under it, a dull roar and a few bubbles.
        const float swell = float(0.52 + 0.22 * std::sin(kTau * 0.43 * time_) + 0.14 * std::sin(kTau * 0.31 * time_ + 1.3) + 0.12 * std::sin(kTau * 0.713 * time_ + 2.2));
        const float lap = lowpass(filter_[12], white, 380.0 + 620.0 * swell, dt_);
        if (state_.under > 1e-4f) deepBubbles_.pour(16.0 * swell, 4.0, 14.0, 0.07f, dt_);
        const float deep = lowpass(filter_[13], white, 130.0, dt_) * 0.95f + deepBubbles_.sound(dt_);
        if (state_.water > 1e-3f) lapBubbles_.pour(26.0 * swell * swell * state_.water, 1.3, 6.0, 0.035f, dt_);
        const float lapping = (lap - lowpass(filter_[14], lap, 150.0, dt_)) * swell * swell * state_.water * 0.50f + lapBubbles_.sound(dt_);

        const float centre = (engine + hyper + wind + rumble + gate + grind + lapping) * state_.effects;
        left += centre;
        right += centre;

        float sent = 0;
        for (size_t v = 0; v < voices.size();) {
            Voice& voice = voices[v];
            bool alive = false;
            float s = oneShot(voice, alive) * voice.level;
            if (voice.dull > 0.0f) {
                // The far and the behind lose their high notes: from about 12 kHz to a few hundred hertz.
                const double cut = 12000.0 * std::pow(0.04, double(voice.dull));
                s = lowpass(voice.air[1], lowpass(voice.air[0], s, cut, dt_), cut, dt_);
            }
            float sL = s, sR = s;
            if (voice.lag != 0.0f) {
                // The far ear hears what the near one heard `lag` samples ago (between two samples).
                constexpr uint32_t kPast = Voice::kPast;
                voice.past[voice.at % kPast] = s;
                const float back = std::fabs(voice.lag);
                const uint32_t whole = uint32_t(back);
                const float part = back - float(whole);
                auto ago = [&](uint32_t n) { return n <= voice.at && n < kPast ? voice.past[(voice.at - n) % kPast] : 0.0f; };
                const float late = ago(whole) * (1.0f - part) + ago(whole + 1) * part;
                ++voice.at;
                (voice.lag > 0.0f ? sL : sR) = late;
            }
            left += sL * (0.5f - 0.5f * voice.pan) * 2.0f * state_.effects;
            right += sR * (0.5f + 0.5f * voice.pan) * 2.0f * state_.effects;
            sent += s * voice.echo;
            if (alive) ++v;
            else voices.erase(voices.begin() + long(v));
        }
        // The walls send back what was called among them.
        echoes(sent * state_.effects, left, right);
        // Only the low notes of it all come through the water over the ears.
        const float dullL = lowpass(muffle_[1], lowpass(muffle_[0], left, 420.0, dt_), 420.0, dt_), dullR = lowpass(muffle_[3], lowpass(muffle_[2], right, 420.0, dt_), 420.0, dt_);
        if (state_.under > 1e-4f) {
            left += (dullL - left) * state_.under + deep * state_.under * state_.effects;
            right += (dullR - right) * state_.under + deep * state_.under * state_.effects;
        }
        left *= state_.master;
        right *= state_.master;
        out[i * 2] = softClip(left * 0.9f);
        out[i * 2 + 1] = softClip(right * 0.9f);
        time_ += dt_;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    voices_.insert(voices_.end(), voices.begin(), voices.end());
}

}  // namespace wx
