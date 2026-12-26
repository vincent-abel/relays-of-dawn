#include "audio/synth.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>

#include "core/math.h"

namespace wx {

namespace {

constexpr double kTau = 2.0 * kPi;
constexpr double kFadeSeconds = 3.0;      // one piece hands over to the next
constexpr int kLoopChords = 8;            // calm pieces loop after one round of their chords
constexpr int kLoopBars = 96;             // electronic ones after three rounds (a chord lasts 4 bars)
constexpr double kBpm[6] = {136.0, 142.0, 148.0, 124.0, 123.0, 120.0};   // themes 6..11

struct MusicTheme {
    double chordSec;
    double chordFade;
    double baseCut;      // warm pad lowpass center Hz
    double cutRange;     // breathing filter sweep Hz
    double detune;       // stereo chorus detune ratio
    double motifGapMin;  // seconds between melodic phrases
    double motifGapMax;
    double arpStepMin;
    double arpStepMax;
    double bellDur;      // felt-piano / celesta decay
    float h2, h3;        // analog pad harmonic warmth
    int chords[8][5];    // 8 evolving 5-note chords (MIDI)
    int scale[8];        // upper-register melodic motif notes (MIDI)
};

constexpr MusicTheme kThemes[kMusicThemes] = {
    // 0: Dawn Over Sol (D Dorian / F Lydian — warm, hopeful cosmic sunrise)
    {16.5, 6.0, 900.0, 520.0, 1.0038, 3.0, 6.2, 0.55, 1.05, 2.8, 0.24f, 0.08f,
     {{38, 45, 53, 60, 64}, {34, 41, 50, 57, 60}, {41, 48, 57, 64, 67}, {36, 43, 52, 57, 62},
      {43, 50, 58, 65, 69}, {39, 46, 55, 62, 65}, {38, 45, 55, 60, 64}, {45, 52, 57, 62, 64}},
     {62, 64, 65, 69, 72, 74, 76, 81}},

    // 1: Frontier Pulse (A Minor / F Lydian — nostalgic, sweeping frontier wonder)
    {18.0, 6.8, 820.0, 480.0, 1.0042, 3.4, 6.8, 0.62, 1.18, 3.1, 0.28f, 0.10f,
     {{33, 40, 48, 55, 59}, {29, 36, 45, 52, 55}, {36, 43, 52, 59, 62}, {31, 38, 47, 52, 57},
      {38, 45, 53, 60, 64}, {29, 36, 45, 53, 57}, {33, 40, 48, 57, 60}, {40, 47, 52, 57, 59}},
     {60, 64, 67, 69, 71, 72, 76, 79}},

    // 2: Basalt Cathedral (C Minor / Eb Major — deep, monumental, sacred ancient portals)
    {20.0, 7.5, 680.0, 420.0, 1.0032, 4.0, 7.8, 0.72, 1.35, 3.5, 0.20f, 0.06f,
     {{36, 43, 51, 58, 62}, {32, 39, 48, 55, 58}, {39, 46, 55, 62, 65}, {34, 41, 50, 55, 60},
      {41, 48, 56, 63, 67}, {32, 39, 46, 55, 58}, {36, 43, 53, 58, 62}, {43, 50, 55, 60, 62}},
     {60, 62, 63, 67, 70, 72, 74, 79}},

    // 3: Campfire and Stars (G Dorian — shimmering, weightless deep-space meditation)
    {19.0, 7.2, 1050.0, 560.0, 1.0046, 2.8, 5.8, 0.48, 0.95, 3.3, 0.22f, 0.09f,
     {{43, 50, 58, 65, 69}, {39, 46, 55, 62, 65}, {41, 48, 57, 62, 67}, {36, 43, 52, 58, 62},
      {45, 52, 60, 67, 71}, {39, 46, 53, 62, 65}, {43, 50, 60, 65, 69}, {38, 45, 53, 57, 62}},
     {65, 67, 69, 70, 74, 77, 79, 82}},

    // 4: Orbital Metropolis (E Minor / C Lydian — expansive, bright explorer's pulse)
    {15.5, 5.5, 960.0, 540.0, 1.0036, 2.6, 5.4, 0.46, 0.88, 2.5, 0.26f, 0.11f,
     {{40, 47, 55, 62, 66}, {36, 43, 52, 59, 62}, {43, 50, 59, 66, 69}, {38, 45, 54, 59, 64},
      {45, 52, 60, 67, 71}, {36, 43, 50, 59, 62}, {40, 47, 57, 62, 66}, {47, 54, 59, 64, 66}},
     {64, 66, 67, 71, 74, 76, 78, 83}},

    // 5: Into the Abyss (F# Minor / A Major — luminous, triumphant cosmic horizon)
    {17.5, 6.4, 920.0, 510.0, 1.0040, 3.1, 6.0, 0.52, 1.00, 3.0, 0.25f, 0.09f,
     {{42, 49, 57, 64, 68}, {38, 45, 54, 61, 64}, {45, 52, 61, 68, 71}, {40, 47, 56, 61, 66},
      {47, 54, 62, 69, 73}, {38, 45, 52, 61, 64}, {42, 49, 59, 64, 68}, {49, 56, 61, 66, 68}},
     {66, 68, 69, 73, 76, 78, 80, 85}},

    // 6: Hyperdrive Overdrive (136 BPM Melodic Dark Techno — F Minor)
    {7.0588, 1.2, 1200.0, 750.0, 1.0055, 1.6, 3.2, 0.22, 0.44, 0.45, 0.35f, 0.16f,
     {{29, 36, 44, 51, 56}, {29, 36, 44, 53, 56}, {25, 32, 41, 48, 53}, {27, 34, 43, 51, 55},
      {29, 36, 44, 51, 56}, {32, 39, 48, 55, 58}, {25, 32, 41, 49, 53}, {24, 31, 40, 48, 52}},
     {53, 56, 58, 60, 63, 65, 68, 72}},

    // 7: Gravity Collapse (142 BPM Half-Time Sci-Fi Dubstep — D Minor)
    {6.7606, 1.0, 950.0, 800.0, 1.0060, 1.8, 3.6, 0.21, 0.42, 0.55, 0.38f, 0.18f,
     {{26, 33, 41, 48, 53}, {26, 33, 41, 50, 53}, {22, 29, 38, 45, 50}, {24, 31, 40, 48, 52},
      {26, 33, 41, 48, 53}, {29, 36, 45, 52, 57}, {22, 29, 38, 46, 50}, {21, 28, 37, 45, 49}},
     {50, 53, 55, 57, 60, 62, 65, 69}},

    // 8: Neon Relay Rush (148 BPM Industrial Cyber-Techno — E Minor)
    {6.4865, 0.9, 1350.0, 850.0, 1.0065, 1.4, 2.8, 0.20, 0.40, 0.40, 0.36f, 0.18f,
     {{28, 35, 43, 50, 55}, {28, 35, 43, 52, 55}, {24, 31, 40, 47, 52}, {26, 33, 42, 50, 54},
      {28, 35, 43, 50, 55}, {31, 38, 47, 54, 59}, {24, 31, 40, 48, 52}, {23, 30, 39, 47, 51}},
     {52, 55, 57, 59, 62, 64, 67, 71}},

    // 9: Slipstream Fugue (124 BPM French house with a running counterpoint, B minor / D major)
    {7.7419, 0.8, 1500.0, 900.0, 1.0045, 1.8, 3.4, 0.24, 0.48, 0.35, 0.32f, 0.14f,
     {{35, 42, 50, 57, 62}, {28, 35, 43, 50, 55}, {33, 40, 49, 55, 61}, {38, 45, 54, 61, 66},
      {31, 38, 47, 54, 59}, {28, 35, 43, 52, 55}, {30, 37, 46, 54, 61}, {30, 37, 46, 52, 58}},
     {59, 62, 66, 69, 71, 74, 78, 81}},

    // 10: Relay Runner (123 BPM French electro-funk with a vowel synth, F# minor)
    {7.8049, 0.8, 1400.0, 850.0, 1.0048, 1.5, 3.0, 0.24, 0.49, 0.38, 0.34f, 0.15f,
     {{30, 37, 45, 52, 57}, {38, 45, 54, 57, 61}, {35, 42, 50, 57, 62}, {28, 35, 44, 50, 56},
      {37, 44, 52, 59, 64}, {30, 37, 45, 54, 61}, {38, 45, 54, 61, 66}, {28, 35, 44, 52, 59}},
     {54, 57, 59, 61, 64, 66, 69, 73}},

    // 11: Mirrorball Orbit (120 BPM French touch disco, D minor / F major)
    {8.0, 1.0, 1300.0, 950.0, 1.0042, 1.6, 3.2, 0.25, 0.50, 0.42, 0.30f, 0.12f,
     {{38, 45, 53, 60, 64}, {31, 38, 46, 53, 57}, {36, 43, 52, 58, 62}, {29, 36, 45, 52, 57},
      {34, 41, 50, 57, 62}, {31, 38, 46, 50, 58}, {33, 40, 49, 55, 62}, {33, 40, 49, 55, 61}},
     {62, 65, 67, 69, 72, 74, 77, 81}},
};

// The level of each piece: the calm ones near -29 dB rms, the electronic ones near -25 dB.
constexpr float kGain[kMusicThemes] = {1.15f, 1.91f, 1.70f, 1.19f, 1.12f, 1.58f, 0.86f, 0.47f, 0.83f, 0.63f, 0.63f, 0.65f};

// Looked up, since the music asks for several notes at every sample.
double midiHz(int note) {
    static const auto table = [] {
        std::array<double, 128> t{};
        for (int i = 0; i < 128; ++i) t[size_t(i)] = 440.0 * std::pow(2.0, (i - 69) / 12.0);
        return t;
    }();
    return table[size_t(std::clamp(note, 0, 127))];
}
float softClip(float x) { return std::tanh(x); }
// One-pole low-pass: `memory` follows `in`, faster for a higher cutoff.
float lowpass(float& memory, float in, double cutoffHz, double dt) {
    memory += float(1.0 - std::exp(-kTau * cutoffHz * dt)) * (in - memory);
    return memory;
}
// The same with the coefficient worked out beforehand, where the cutoff does not move.
float onePole(double cutoffHz, double dt) { return float(1.0 - std::exp(-kTau * cutoffHz * dt)); }
float follow(float& memory, float in, float k) {
    memory += k * (in - memory);
    return memory;
}
// How much the kick pushes the rest down, `since` seconds after it: down within 4 ms (a jump would
// click), then back up.
double duck(double since, double floor, double recover) {
    if (since < 0.004) return 1.0 - (1.0 - floor) * since / 0.004;
    return floor + (1.0 - floor) * saturate((since - 0.004) / recover);
}
// A struck or plucked note lasts until it is past hearing, `most` seconds at the longest, and is faded
// out over the last part of that so that it is never cut while it sounds.
double noteLife(double dur, double most) { return std::min(most, 9.0 * dur + 0.4); }
double noteTail(double time, double life) { return saturate((life - time) / std::min(0.6, 0.25 * life)); }
// Turns made after `t` seconds by a note of `hz` with a vibrato of `depth` at `rate` hertz.
double vibrato(double hz, double depth, double rate, double phase, double t) {
    return hz * t - hz * depth / (kTau * rate) * std::cos(kTau * rate * t + phase);
}

}  // namespace

const char* musicThemeName(int theme) {
    static constexpr const char* kNames[kMusicThemes] = {
        "Dawn over Sol", "Frontier Pulse", "Basalt Cathedral", "Campfire and Stars", "Orbital Metropolis", "Into the Abyss",
        "Hyperdrive Overdrive", "Gravity Collapse", "Neon Relay Rush", "Slipstream Fugue", "Relay Runner", "Mirrorball Orbit"};
    return theme >= 0 && theme < kMusicThemes ? kNames[theme] : "";
}

Synth::Synth(uint64_t seed, int sampleRate) : rate_(sampleRate), dt_(1.0 / sampleRate), rng_(hashCombine(seed, 0x534F554Eull)) {
    seed_ = seed;
    for (Music& m : music_) {
        m.delayL.assign(size_t(sampleRate * 0.47), 0.0f);
        m.delayR.assign(size_t(sampleRate * 0.61), 0.0f);
        m.bells.reserve(32);
    }
    // The filters of the music whose cutoff does not move.
    brightDamp_ = onePole(2800.0, dt_), brightOut_ = onePole(6800.0, dt_), warmDamp_ = onePole(2100.0, dt_), warmOut_ = onePole(3400.0, dt_);
    kickLp_ = onePole(3200.0, dt_), rollLp_ = onePole(5600.0, dt_), rollHp_ = onePole(500.0, dt_), hatLp_ = onePole(5800.0, dt_);
    snareLp_ = onePole(4400.0, dt_), dubSnareLp_ = onePole(5400.0, dt_), snareHp_ = onePole(450.0, dt_), subHp_ = onePole(125.0, dt_);
    airLp_ = onePole(900.0, dt_), airHp_ = onePole(340.0, dt_), fullEase_ = onePole(16.0, dt_);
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

void Synth::setMusicTheme(int theme) {
    wanted_.store(theme >= 0 && theme < kMusicThemes ? theme : kMusicCycle, std::memory_order_relaxed);
}

double Synth::loopSeconds(int theme) {
    return theme >= 6 ? kLoopBars * 240.0 / kBpm[theme - 6] : kLoopChords * kThemes[theme].chordSec;
}

// Puts a piece back at its beginning, with nothing left over of what it played before.
void Synth::startMusic(Music& m, int theme) {
    m.theme = theme;
    m.time = 0;
    m.nextBell = 1.2;
    m.nextArp = 0;
    m.motifLeft = m.motifStep = m.arpStep = m.pass = 0;
    m.bells.clear();
    m.rng = Rng(hashCombine(hashCombine(seed_, 0x4D555349ull), uint64_t(theme)));
    m.noise = 0x2545F491u + uint32_t(theme);
    std::fill(m.delayL.begin(), m.delayL.end(), 0.0f);
    std::fill(m.delayR.begin(), m.delayR.end(), 0.0f);
    m.delayPos = 0;
    std::fill(std::begin(m.filter), std::end(m.filter), 0.0f);
    std::fill(std::begin(m.osc), std::end(m.osc), 0.0);
    m.full = 0;
}

void Synth::seekMusic(double seconds) {
    Music& m = music_[current_];
    const double step = m.theme >= 6 ? 15.0 / kBpm[m.theme - 6] : m.theme == 1 ? 30.0 / 108.0 : m.theme == 3 ? 30.0 / 88.0 : m.theme == 4 ? 30.0 / 96.0 : 0.0;
    const double length = loopSeconds(m.theme);
    m.time = seconds;
    m.pass = int(seconds / length);
    m.nextArp = step > 0 ? std::ceil(seconds / step) * step : seconds;
    m.arpStep = step > 0 ? int((m.nextArp - m.pass * length) / step + 0.5) : 0;
    m.nextBell = seconds + 0.2;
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

void Synth::step(StepSurface surface, float level, float pitch) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (voices_.size() >= 32) return;
    leftFoot_ = !leftFoot_;
    // Each foot falls on its own side and has a tone of its own; neither falls twice alike.
    const float pan = (leftFoot_ ? -0.12f : 0.12f) + float(rng_.range(-0.04, 0.04));
    Voice v = voice(Sound::Step, pan, float(rng_.range(0.95, 1.05)) * (leftFoot_ ? 0.97f : 1.03f) * pitch, level, 0.0f);
    v.surface = surface;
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

// One sample of a footstep. Dry Foley for every ground: noise shaped into a heel and then a toe, and
// sparse grains; only the hard grounds that ring (metal, wood) have notes, and short ones. The gain of
// each ground brings it to the loudness of the others.
float Synth::footstep(Voice& v, bool& alive) {
    const double t = v.time - dt_;       // oneShot has already moved the time on
    static constexpr float kGain[kStepSurfaces] = {1.0f, 0.81f, 0.525f, 0.108f, 0.537f, 0.452f, 0.248f};
    const float gain = kGain[int(v.surface)];
    const double p = double(v.pitch) * (1.0 + 0.05 * v.vary[0]);
    auto hump = [&](double at, double wide) { return float(std::exp(-std::pow((t - at) / wide, 2.0))); };
    // A contact that comes up in `attack` seconds and dies away over `length`, from the moment `at`.
    auto hit = [&](double at, double attack, double length) {
        const double u = t - at;
        return u > 0 ? float(saturate(u / attack) * std::exp(-u / length)) : 0.0f;
    };
    // Noise between two pitches, on a pair of filter memories of the voice.
    auto band = [&](float in, float* memory, double bottom, double top) {
        const float body = lowpass(memory[0], in, top * p, dt_);
        return body - lowpass(memory[1], body, bottom * p, dt_);
    };
    // Single small things that crack under the sole, `share` of the samples holding one.
    auto grains = [&](float share) {
        return v.bubbles.chance() < share ? (v.bubbles.chance() * 2.0f - 1.0f) * (0.45f + 0.55f * v.bubbles.chance()) : 0.0f;
    };
    // A two-pole resonator: rings at `hz` for about `seconds` after what is put into it.
    auto ring = [&](int which, float in, double hz, double seconds) {
        float* y = v.ring + 2 * which;
        const double r = std::exp(-dt_ / seconds), w = kTau * hz * p * dt_;
        const float out = float(2.0 * r * std::cos(w)) * y[0] - float(r * r) * y[1] + in * float(std::sin(w));
        y[1] = y[0];
        y[0] = out;
        return out;
    };
    const double toeAt = 0.088 + 0.014 * v.vary[2];
    switch (v.surface) {
        case StepSurface::Earth: {
            // Natural dry Foley footstep on earth/gravel/stone:
            // Zero sine waves (no synth-drum tone) and zero continuous white-noise hiss.
            // Uses (1) heavily low-passed noise for non-tonal heel weight, (2) dry mid-low
            // damped earth thud, and (3) sparse discrete granular pebble/dirt micro-cracks
            // across heel strike (0..48ms) and toe push-off (65..145ms).
            alive = t < 0.17;
            const double heelLen = 0.022 + 0.005 * v.vary[1];
            const float heelAtk = float(saturate(t / 0.007));
            const float heelEnv = heelAtk * float(std::exp(-t / heelLen));
            const float toeEnv = hump(toeAt, 0.024 + 0.005 * v.vary[3]);

            const float n1 = noise();
            // 1) Non-tonal low-end boot weight (< 120 Hz filtered noise, warm & weighty).
            const float weight = lowpass(v.low[0], n1, 115.0 * p, dt_) * heelEnv * 1.35f;
            // 2) Dry damped ground-body thud (160..520 Hz band-passed noise).
            const float midLp = lowpass(v.low[1], n1, 520.0 * p, dt_);
            const float body = (midLp - weight * 0.45f) * (heelEnv * 0.65f + toeEnv * 0.30f);

            // 3) Sparse discrete granular earth/gravel crunch (stochastic micro-impulses,
            //    not steady hiss) band-passed to 750..3200 Hz.
            const float u = v.bubbles.chance();
            const float grainProb = (heelEnv * 0.14f + toeEnv * 0.11f);
            const float crack = u < grainProb ? (v.bubbles.chance() * 2.0f - 1.0f) * (0.45f + 0.55f * v.bubbles.chance()) : 0.0f;
            const float gritLp = lowpass(v.low[2], crack, (2600.0 + 500.0 * v.vary[0]) * p, dt_);
            const float grit = gritLp - lowpass(v.low[3], gritLp, 720.0, dt_);

            return (weight * 0.55f + body * 0.24f + grit * 0.62f) * gain;
        }
        case StepSurface::Grass: {
            // The heel is muffled by the turf; the blades brush the sole and, longer, the toe.
            alive = t < 0.24;
            const float n = noise();
            const float heel = hit(0.0, 0.014, 0.028);
            const float weight = lowpass(v.low[0], n, 110.0 * p, dt_) * heel * 1.1f;
            const float brush = hump(0.045 + 0.008 * v.vary[1], 0.030) * 0.7f + hump(toeAt + 0.025, 0.042 + 0.008 * v.vary[3]);
            const float flutter = std::fabs(lowpass(v.low[1], noise(), 45.0, dt_)) * 30.0f;
            const float blades = band(n * 0.35f + grains(0.10f) * 1.3f, v.low + 2, 1100.0, 3600.0);
            // Twice more through the top, or the hiss of the noise would stand out of the turf.
            const float soft = lowpass(v.ring[1], lowpass(v.ring[0], blades, 2400.0 * p, dt_), 2400.0 * p, dt_);
            return (weight + soft * brush * (0.35f + std::min(flutter, 1.3f)) * 0.75f) * gain;
        }
        case StepSurface::Sand: {
            // A dull give, and the fine grains that run away from under the sole: nothing hard.
            alive = t < 0.26;
            const float n = noise();
            const float give = hit(0.0, 0.025, 0.040);
            const float weight = band(n, v.low, 60.0, 280.0) * give * 0.9f;
            const float slide = hump(0.060 + 0.010 * v.vary[1], 0.038) + hump(toeAt + 0.040, 0.048 + 0.008 * v.vary[3]) * 0.8f;
            const float fine = band(grains(0.45f), v.low + 2, 500.0, 2000.0);
            const float soft = lowpass(v.ring[1], lowpass(v.ring[0], fine, 1800.0 * p, dt_), 1800.0 * p, dt_);
            return (weight + soft * slide * 1.1f) * gain;
        }
        case StepSurface::Snow: {
            // The snow creaks as it packs: the grains stick and give way in quick squeaks.
            alive = t < 0.27;
            const float press = hump(0.050 + 0.008 * v.vary[1], 0.032) + hump(toeAt + 0.045, 0.040 + 0.006 * v.vary[3]) * 0.75f;
            const float slips = grains(0.004f + 0.012f * press) * press;
            const float creak = ring(0, slips, 950.0 + 120.0 * v.vary[3] + 1400.0 * t, 0.0035) + ring(1, slips, 1650.0 + 150.0 * v.vary[1], 0.0022) * 0.6f;
            const float crumbs = band(grains(0.10f), v.low, 350.0, 1700.0);
            const float weight = lowpass(v.low[2], noise(), 130.0 * p, dt_) * hit(0.0, 0.018, 0.030);
            return (creak * 0.9f + crumbs * press * 0.8f + weight * 0.7f) * gain;
        }
        case StepSurface::Stone: {
            // A crisp heel, a short body, a little grit; then the toe, softer.
            alive = t < 0.19;
            const float n = noise();
            const double toe = toeAt + 0.012;
            const float click = hit(0.0, 0.0008, 0.0050 + 0.001 * v.vary[1]) + hit(toe, 0.001, 0.0040) * 0.55f;
            const float body = hit(0.0, 0.002, 0.018 + 0.003 * v.vary[3]) + hit(toe, 0.003, 0.014) * 0.5f;
            const float scuff = hump(0.018, 0.014) + hump(toe + 0.012, 0.016) * 0.8f;
            return (lowpass(v.ring[2], band(n, v.low, 1100.0, 4200.0), 5000.0 * p, dt_) * click * 1.25f + band(n, v.low + 2, 180.0, 800.0) * body * 0.75f +
                    band(grains(0.04f), v.ring, 1500.0, 4200.0) * scuff * 0.7f) * gain;
        }
        case StepSurface::Metal: {
            // A firm sole on a plate: the plate answers in a few low modes that do not make a chord, and
            // that its fixings damp at once, so that two hundred steps of it do not ring in the ears.
            alive = t < 0.30;
            const float n = noise();
            const double toe = toeAt + 0.010;
            const float contact = hit(0.0, 0.0006, 0.006) + hit(toe, 0.001, 0.005) * 0.6f;
            const float sole = lowpass(v.low[2], band(n, v.low, 700.0, 4000.0), 5000.0 * p, dt_) * contact;
            // What sets the plate going is the blow itself, the same from step to step but in weight.
            const float blow = contact * (0.85f + 0.15f * n);
            const double f = 310.0 * (1.0 + 0.07 * v.vary[1]);
            const float modes = ring(0, blow, f, 0.040) + ring(1, blow, f * (1.58 + 0.03 * v.vary[3]), 0.030) * 0.9f +
                                ring(2, blow, f * 2.31, 0.022) * 0.8f + ring(3, blow, f * (3.83 + 0.08 * v.vary[2]), 0.016) * 0.7f;
            return (sole * 1.6f + modes * 0.0032f) * gain;
        }
        case StepSurface::Wood: {
            // A short hollow knock of the board over its hollow, under the tap of the sole.
            alive = t < 0.24;
            const float n = noise();
            const double toe = toeAt + 0.014;
            const float contact = hit(0.0, 0.0012, 0.004) + hit(toe, 0.0015, 0.004) * 0.55f;
            const float tap = band(n, v.low, 150.0, 2200.0) * contact;
            const float blow = contact * (0.85f + 0.15f * n);
            const float knock = ring(0, blow, 195.0 * (1.0 + 0.08 * v.vary[1]), 0.026) + ring(1, blow, 455.0 * (1.0 + 0.06 * v.vary[3]), 0.018) * 0.8f +
                                ring(2, blow, 1120.0, 0.007) * 0.5f;
            return (tap * 0.45f + knock * 0.012f) * gain;
        }
    }
    alive = false;
    return 0.0f;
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
        case Sound::Step: return footstep(v, alive);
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

// One stereo sample of the music. It follows what the game asks for: a change of piece is an
// equal-power crossfade, the new one from its beginning.
void Synth::music(float& left, float& right) {
    const int wanted = wanted_.load(std::memory_order_relaxed);
    if (!musicStarted_) {
        startMusic(music_[current_], wanted >= 0 ? wanted : cycleTheme_);
        musicStarted_ = true;
    }
    const Music& now = music_[current_];
    if (now.theme < 6) cycleTheme_ = now.theme;
    int next = wanted;
    if (wanted < 0) {
        // The cycle moves on as a calm piece comes to the end of its loop.
        const double length = loopSeconds(now.theme);
        next = cycleTheme_;
        if (now.theme < 6 && fade_ >= 1.0 && std::fmod(now.time, length) >= length - kFadeSeconds) next = (now.theme + 1) % 6;
    }
    if (next != now.theme) {
        if (fade_ >= 1.0) {
            current_ ^= 1;
            startMusic(music_[current_], next);
            fade_ = 0;
        } else if (next == music_[current_ ^ 1].theme) {
            // Asked back for the one that is leaving: the fade turns round where it stands. Any other
            // request waits for this fade to end.
            current_ ^= 1;
            fade_ = 1.0 - fade_;
        }
    }
    playMusic(music_[current_], left, right);
    if (fade_ >= 1.0) return;
    float oldL = 0, oldR = 0;
    playMusic(music_[current_ ^ 1], oldL, oldR);
    const float in = float(std::sin(fade_ * kPi / 2)), out = float(std::cos(fade_ * kPi / 2));
    left = left * in + oldL * out;
    right = right * in + oldR * out;
    fade_ += dt_ / kFadeSeconds;
}

// One stereo sample of one piece. Twelve of them, each with its own instruments, rhythm and mood:
//   0: Dawn over Sol         (cathedral pipe organ and felt piano, a majestic sunrise)
//   1: Frontier Pulse        (108 BPM driving analog bass arpeggio and bright lead)
//   2: Basalt Cathedral      (bowed cello drone, bronze bowls and breathy flute, dark ancient mystery)
//   3: Campfire and Stars    (3/4 plucked harp and guitar with electric piano tremolo, warmth)
//   4: Orbital Metropolis    (synth brass swells and glass marimba pulse, a science-fiction city)
//   5: Into the Abyss        (formant choir, deep sub pulse and high strings, mysterious deep space)
//   6: Hyperdrive Overdrive  (melodic dark techno)
//   7: Gravity Collapse      (half-time dubstep)
//   8: Neon Relay Rush       (industrial techno)
//   9..11: Slipstream Fugue, Relay Runner, Mirrorball Orbit (French house and disco)
void Synth::playMusic(Music& m, float& left, float& right) {
    const int themeIdx = m.theme;
    const MusicTheme& th = kThemes[themeIdx];
    const double now = m.time;       // the clock of this piece: every phase comes from it
    m.time += dt_;
    const double length = loopSeconds(themeIdx);
    const int pass = int(now / length);
    // A new time round the loop: the patterns are counted from the top again (48 holds each of their lengths).
    if (pass != m.pass) m.pass = pass, m.arpStep %= 48;
    const double themeTime = now - pass * length;       // where it is in its loop
    const double arcPhase = std::clamp(themeTime / length, 0.0, 1.0);
    const double arc = 0.72 + 0.36 * std::sin(kPi * arcPhase);
    auto noise = [&m] {
        m.noise = m.noise * 1664525u + 1013904223u;
        return float(m.noise >> 8) * (2.0f / 16777216.0f) - 1.0f;
    };
    // Turns an oscillator on by one sample; its phase carries over when its note changes.
    auto turn = [this](double& phase, double hz) {
        phase += hz * dt_;
        phase -= std::floor(phase);
        return phase;
    };
    float* f = m.filter;

    // High-energy electronic themes (6..8 techno and dubstep, 9..11 French house)
    if (themeIdx >= 6) {
        const double bpm = kBpm[themeIdx - 6];
        const double beatSec = 60.0 / bpm;
        const double barSec = beatSec * 4.0;
        const double stepSec = beatSec * 0.25;   // 16th note
        // Everything is counted from the bar, so that beats, sections and chords change on one sample.
        const int bars = int(now / barSec);
        const double barPos = now - bars * barSec;
        const double beatPos = std::fmod(barPos, beatSec);
        const int barIdx = bars % kLoopBars;
        const int* activeChord = th.chords[(bars / 4) % 8];
        // Arrangement by bar; the last four bars thin out into the intro that follows them.
        const bool isIntro = (barIdx < 6) || (barIdx >= kLoopBars - 4);
        const bool fastDub = themeIdx == 7 && ((barIdx >= 36 && barIdx < 72) || (barIdx >= 78 && !isIntro));
        const bool dubBuild = (themeIdx == 7 && barIdx >= 32 && barIdx < 36);
        const bool house = (themeIdx >= 9);
        // House sections (the groove changes every 8 to 16 bars):
        //   bars 0..5: intro, 6..21: main groove, 22..29: half-time funk bridge,
        //   30..31: snare fill, 32..53: double-hat syncopated drop,
        //   54..59: half-time break, 60..61: fill, 62..91: climax, 92..95: back to the intro
        const bool houseHalf = house && ((barIdx >= 22 && barIdx < 30) || (barIdx >= 54 && barIdx < 60));
        const bool houseFill = house && ((barIdx >= 30 && barIdx < 32) || (barIdx >= 60 && barIdx < 62));
        const bool houseClimax = house && !isIntro && ((barIdx >= 32 && barIdx < 54) || (barIdx >= 62));
        const bool isBreak = (themeIdx == 7) ? (barIdx >= 72 && barIdx < 78)
                             : house         ? false
                                             : ((barIdx >= 32 && barIdx < 40) || (barIdx >= 72 && barIdx < 78));
        const bool dropFull = !isIntro && !isBreak && !dubBuild && !houseHalf && !houseFill;
        const bool halfTime = (themeIdx == 7 && !fastDub) || houseHalf;
        // Sidechain ducking curve (classic house and techno pumping)
        const double scCurve = halfTime ? duck(std::fmod(barPos, beatSec * 2.0), 0.0, 0.14)     // half-time duck
                                        : duck(beatPos, 0.28, beatSec * 0.42);                 // 4-on-the-floor pump

        // 1) Drums (kick, snare or clap, crisp hi-hat). Each hit is faded out before its end or the
        // next one, so that none is cut while it still sounds.
        float drum = 0.0f;
        const float wn = noise();
        if (dubBuild || houseFill) {
            // Accelerating snare roll into the next groove.
            const double rollDiv = dubBuild ? ((barIdx < 34) ? 2.0 : (barIdx == 34 ? 4.0 : 8.0))
                                            : ((barIdx % 2 == 0) ? 2.0 : 4.0);
            const double rt = std::fmod(barPos, beatSec / rollDiv);
            const double len = std::min(0.09, beatSec / rollDiv);
            const float buildGain = dubBuild ? float(0.45 + 0.55 * saturate((barIdx - 32 + barPos / barSec) / 4.0)) : 0.85f;
            if (rt < len) {
                const float snTone = float(std::sin(kTau * 215.0 * rt) * std::exp(-rt / 0.028));
                const float snLp = follow(f[5], wn, rollLp_);
                const float snNoise = (snLp - follow(f[6], snLp, rollHp_)) * float(std::exp(-rt / 0.045));
                drum += (snTone * 0.14f + snNoise * 0.28f) * buildGain * float(saturate((len - rt) / 0.008));
            }
        } else if (!isBreak) {
            // Kick: where it falls in the bar, in beats (syncopated in the climax and the half-time parts)
            static constexpr double kFour[] = {0, 1, 2, 3}, kGhost[] = {0, 1, 2, 3, 3.75}, kHalf[] = {0, 2.5},
                                    kFast[] = {0, 1.25, 2, 3.25, 3.5};
            const double* hits = kFour;
            int count = 4;
            double window = 0.20;
            if (fastDub) hits = kFast, count = 5, window = 0.18;
            else if (themeIdx == 7 || houseHalf) hits = kHalf, count = 2, window = 0.21;
            else if (houseClimax) hits = kGhost, count = 5, window = 0.18;
            const double beats = barPos / beatSec;
            int hit = count - 1;
            while (hit > 0 && beats < hits[hit]) --hit;
            const double kt = (beats - hits[hit]) * beatSec;
            const double len = std::min(window, ((hit + 1 < count ? hits[hit + 1] : 4.0) - hits[hit]) * beatSec);
            if (kt < len) {
                const double fSweep = (themeIdx >= 9) ? (145.0 * kt - 360.0 * kt * kt) : (165.0 * kt - 440.0 * kt * kt);
                const float kBody = float(std::sin(kTau * std::max(fSweep, 38.0 * kt)) * std::exp(-kt / 0.068) * saturate(kt * 800.0));
                const float kClick = follow(f[4], wn, kickLp_) * float(std::exp(-kt / 0.005)) * 0.30f;
                drum += (kBody * 0.32f + kClick * 0.20f) * float(saturate((len - kt) / 0.012));
            }
            // Snare / Clap
            const double snAt1 = halfTime ? (beatSec * 2.0) : beatSec;
            const double snAt2 = halfTime ? 999.0 : (beatSec * 3.0);
            for (double snAt : {snAt1, snAt2}) {
                if ((dropFull || houseHalf) && barPos >= snAt && barPos < snAt + 0.26) {
                    const double st = barPos - snAt;
                    const float snTone = float(std::sin(kTau * (themeIdx == 7 ? 195.0 : 210.0) * st) * std::exp(-st / 0.040));
                    const float snLp = follow(f[5], wn, themeIdx == 7 ? dubSnareLp_ : snareLp_);
                    const float snNoise = (snLp - follow(f[6], snLp, snareHp_)) * float(std::exp(-st / (themeIdx == 7 ? 0.095 : 0.075)));
                    drum += (snTone * 0.16f + snNoise * (themeIdx == 7 ? 0.34f : 0.22f)) * float(saturate((0.26 - st) / 0.03));
                }
            }
            // Crisp hi-hat (16th-note disco drive in the house climax and the fast dubstep, offbeat open hat otherwise)
            const bool rapidHat = fastDub || houseClimax;
            const double hatPeriod = rapidHat ? (beatSec * 0.25) : beatSec;
            const double hatT = std::fmod(barPos + beatSec * 0.5, hatPeriod);
            if (!isIntro && !houseHalf && hatT < 0.08) {
                const float hh = (wn - follow(f[7], wn, hatLp_)) * float(std::exp(-hatT / (rapidHat ? 0.018 : 0.032))) * (rapidHat ? 0.14f : 0.13f);
                drum += hh * float(saturate((0.08 - hatT) / 0.008));
            }
        }

        // 2) Bass / Wobble / Funk Slap-Bass
        float bassL = 0.0f, bassR = 0.0f;
        const double rootHz = midiHz(activeChord[0]);
        const int step8th = int(barPos / (beatSec * 0.5)) % 8;
        const int step16 = int(barPos / stepSec) % 16;
        m.full += fullEase_ * ((dropFull ? 1.0f : 0.0f) - m.full);
        if (themeIdx == 7) {
            // 142 BPM dubstep LFO wobble Reese sub-bass (clean unclipped sub and high-passed mid growl)
            const double wobRates[4] = {bpm / 60.0 * (fastDub ? 2.0 : 1.0),
                                        bpm / 60.0 * (fastDub ? 4.0 : 2.0),
                                        bpm / 60.0 * (fastDub ? 6.0 : 3.0),
                                        bpm / 60.0 * (fastDub ? 3.0 : 1.5)};
            const double wobHz = wobRates[(barIdx + int(barPos / beatSec)) % 4];
            const double lfo = 0.5 + 0.5 * std::sin(kTau * turn(m.osc[0], wobHz));
            const double b1 = 2.0 * turn(m.osc[1], rootHz * 2.0) - 1.0;
            const double b2 = 2.0 * turn(m.osc[2], rootHz * 2.012) - 1.0;
            const double sub = turn(m.osc[3], rootHz);
            const double fmGrowl = std::sin(kTau * 2.0 * sub + 2.4 * lfo * std::sin(kTau * 4.0 * sub));
            const float rawMid = float((b1 + b2) * 0.28 + fmGrowl * 0.30 * (0.2 + 0.8 * m.full));
            const float midLp = lowpass(f[8], rawMid, 160.0 + 1650.0 * lfo * lfo, dt_);
            const float midHp = midLp - follow(f[9], midLp, subHp_);   // keep the sub band clean
            const float cleanSub = float(std::sin(kTau * sub)) * 0.19f;
            const float outB = (std::tanh(midHp * 1.15f) * 0.16f + cleanSub) * (0.45f + 0.55f * m.full) * float(scCurve);
            bassL = outB; bassR = outB;
        } else if (themeIdx == 6 || themeIdx == 8) {
            // Rolling 16th-note acid and industrial techno bassline
            const double st = std::fmod(barPos, stepSec);
            const int oct = (step16 % 4 == 2 || step16 == 15) ? 12 : 0;
            const double bHz = midiHz(activeChord[step16 % 4 == 3 ? 1 : 0] + oct);
            const double phase = turn(m.osc[0], bHz);
            const double saw = 2.0 * phase - 1.0;
            const double sq = (phase < 0.5) ? 1.0 : -1.0;
            const double acidCut = 220.0 + (1650.0 + 900.0 * std::sin(kTau * 0.08 * now)) * std::exp(-st / 0.055);
            const double env = std::exp(-st / 0.11) * saturate(st / 0.002) * saturate((stepSec - st) / 0.004);
            const float bSig = lowpass(f[8], float(saw * 0.65 + sq * 0.35), acidCut, dt_) * float(env);
            const float outB = std::tanh(bSig * 1.6f) * 0.22f * float(scCurve);
            bassL = outB; bassR = outB;
        } else {
            // 9, 10, 11: funky house slap bass and disco filter strings
            const double st = std::fmod(barPos, beatSec * 0.5);
            static constexpr int funk[3][8] = {{0, 12, 0, 7, 0, 12, 10, 7}, {0, 0, 12, 10, 0, 7, 0, 12}, {0, 12, 7, 12, 0, 12, 10, 12}};
            const double bHz = midiHz(activeChord[0] + funk[themeIdx - 9][step8th]);
            const double env = std::exp(-st / 0.16) * saturate(st * 450.0) * saturate((beatSec * 0.5 - st) / 0.004);
            const double p = kTau * turn(m.osc[0], bHz);
            const double slap = std::sin(p) * 0.70 +
                                std::sin(2.0 * p) * 0.38 * std::exp(-st / 0.05) +
                                std::sin(3.0 * p) * 0.18 * std::exp(-st / 0.03);
            const float outB = float(slap * env) * 0.24f * float(scCurve);
            bassL = outB; bassR = outB;

            // Sidechained sweeping disco-filter chord stabs
            const double sweep = 360.0 + 2100.0 * std::pow(0.5 + 0.5 * std::sin(kTau * (1.0 / (barSec * 4.0)) * now), 1.6);
            float strL = 0, strR = 0;
            for (int n = 1; n < 5; ++n) {
                const double hz = midiHz(activeChord[n] + 12);
                const double s1 = 2.0 * turn(m.osc[n], hz) - 1.0;
                const double s2 = 2.0 * turn(m.osc[n + 4], hz * 1.005) - 1.0;
                strL += float(s1 * 0.12); strR += float(s2 * 0.12);
            }
            const float k = onePole(sweep, dt_);
            bassL += follow(f[10], strL, k) * float(scCurve) * 0.42f;
            bassR += follow(f[11], strR, k) * float(scCurve) * 0.42f;
        }

        // 3) Lead hook (running 16ths, vowel riff, disco arpeggio, techno stabs)
        if (now >= m.nextArp) {
            const int step = m.arpStep % 16;
            if (themeIdx == 9) {
                // A church bell in the intro, then a line that climbs through the chord, answering itself
                // a third higher every other bar.
                if (isIntro) {
                    if (step == 0) m.bells.push_back({midiHz(activeChord[0] + 24), 0.0, 0.5, 2.8, 0.95f, 2});
                } else {
                    static constexpr int ladder[16] = {0, 3, 2, -1, 5, 4, -1, 6, 3, 1, 4, -1, 7, -1, 5, 2};
                    if (ladder[step] >= 0) {
                        const int rung = ladder[step] + ((m.arpStep / 16) % 2 == 1 ? 2 : 0);
                        const int midi = activeChord[1 + rung % 4] + 12 * (1 + rung / 4);
                        m.bells.push_back({midiHz(midi), 0.0, 0.35 + 0.30 * ((m.arpStep % 5) / 4.0), 0.13, 0.92f, 4});
                    }
                }
            } else if (themeIdx == 10) {
                // Syncopated vowel-formant riff
                static constexpr int degree[16] = {0, 2, -1, -1, 4, -1, 3, 2, -1, 5, -1, -1, 4, 6, 3, -1};
                if (degree[step] >= 0) {
                    const int midi = th.scale[(degree[step] + (barIdx / 2) % 3) % 8] + (step == 0 ? 12 : 0);
                    m.bells.push_back({midiHz(midi), 0.0, 0.30 + 0.40 * ((m.arpStep % 3) / 2.0), 0.16, 0.95f, 6});
                }
            } else if (themeIdx == 11) {
                // Sparkling plucked disco arpeggio in dotted eighths over the chord
                static constexpr int mask[16] = {1, 0, 0, 1, 0, 0, 1, 0, 1, 0, 1, 0, 0, 1, 0, 0};
                if (mask[step]) {
                    static constexpr int contour[7] = {2, 4, 1, 3, 4, 2, 3};
                    const int midi = activeChord[contour[(m.arpStep / 3) % 7]] + 12;
                    m.bells.push_back({midiHz(midi), 0.0, 0.28 + 0.44 * ((m.arpStep % 7) / 6.0), 0.28, 0.88f, 1});
                }
            } else if (themeIdx == 6 || themeIdx == 8) {
                // Dark and industrial techno synth stabs and rave arpeggios
                if (dropFull && (m.arpStep % 4 == 0 || m.arpStep % 16 == 6 || m.arpStep % 16 == 14)) {
                    const int midi = th.scale[(m.arpStep / 2 + barIdx) % 8] + 12;
                    m.bells.push_back({midiHz(midi), 0.0, 0.25 + 0.50 * ((m.arpStep % 3) / 2.0), 0.22, 0.85f, 4});
                }
            } else {
                // Dubstep: eerie high metallic chimes in the half-time parts, rapid synth stabs in the fast ones
                if (fastDub && (m.arpStep % 2 == 0 || m.arpStep % 8 == 3)) {
                    const int midi = th.scale[(barIdx * 2 + m.arpStep) % 8] + (m.arpStep % 4 == 0 ? 12 : 0);
                    m.bells.push_back({midiHz(midi), 0.0, 0.25 + 0.50 * ((m.arpStep % 4) / 3.0), 0.16, 0.85f, 4});
                } else if (!fastDub && m.arpStep % 8 == 0) {
                    const int midi = th.scale[(barIdx + m.arpStep / 8) % 8] + 12;
                    m.bells.push_back({midiHz(midi), 0.0, 0.22 + 0.56 * ((m.arpStep / 8) % 2), 0.75, 0.72f, 2});
                }
            }
            ++m.arpStep;
            m.nextArp += stepSec;
        }

        float leadL = 0.0f, leadR = 0.0f;
        for (Bell& b : m.bells) {
            const double t = b.time;
            double tone = 0.0;
            if (b.kind == 6) {
                // Vowel-formant riff: a buzzing tone shaped as by a mouth that opens and closes
                const double atk = saturate(t * 360.0);
                const double env = std::exp(-t / b.dur) * atk;
                const double f = b.freq;
                const double vowel = 0.5 + 0.5 * std::sin(kTau * 6.0 * t + b.pan * 4.0);
                tone = (std::sin(kTau * f * t) * 0.45 +
                        std::sin(kTau * f * 2.0 * t) * (0.45 + 0.25 * vowel) +
                        std::sin(kTau * f * 3.0 * t) * (0.35 - 0.15 * vowel) +
                        std::sin(kTau * f * 5.0 * t) * 0.22 * vowel) * env * 0.90;
            } else if (b.kind == 4) {
                // Bright electric guitar or acid synth note
                const double atk = saturate(t * 500.0);
                const double env = std::exp(-t / b.dur) * atk;
                const double fEnv = std::exp(-t / (b.dur * 0.55));
                tone = std::tanh((std::sin(kTau * b.freq * t) * 0.8 +
                                  std::sin(kTau * b.freq * 2.0 * t) * 0.65 * fEnv +
                                  std::sin(kTau * b.freq * 3.0 * t) * 0.45 * fEnv +
                                  std::sin(kTau * b.freq * 4.0 * t) * 0.25 * fEnv * fEnv) * 1.35) * env * 0.75;
            } else if (b.kind == 2) {
                // Church bell / metallic dubstep chime
                const double atk = saturate(t * 200.0);
                tone = (std::sin(kTau * b.freq * 0.5 * t) * std::exp(-t / (b.dur * 1.2)) * 0.6 +
                        std::sin(kTau * b.freq * t) * std::exp(-t / b.dur) * 0.5 +
                        std::sin(kTau * b.freq * 2.756 * t) * std::exp(-t / (b.dur * 0.4)) * 0.3) * atk * 0.8;
            } else {
                // Funky plucked string
                const double atk = saturate(t * 420.0);
                tone = (std::sin(kTau * b.freq * t) * std::exp(-t / b.dur) +
                        0.45 * std::sin(kTau * b.freq * 2.0 * t) * std::exp(-t / (b.dur * 0.35)) +
                        0.22 * std::sin(kTau * b.freq * 3.0 * t) * std::exp(-t / 0.10)) * atk * 0.85;
            }
            tone *= b.vel * noteTail(b.time, noteLife(b.dur, 4.0));
            leadL += float(tone * (1.0 - b.pan));
            leadR += float(tone * b.pan);
            b.time += dt_;
        }
        std::erase_if(m.bells, [](const Bell& b) { return b.time > noteLife(b.dur, 4.0); });
        if (m.bells.size() > 28) m.bells.erase(m.bells.begin());

        const float echoL = m.delayL[m.delayPos % m.delayL.size()], echoR = m.delayR[m.delayPos % m.delayR.size()];
        const float dampL = follow(f[0], echoL, brightDamp_);
        const float dampR = follow(f[1], echoR, brightDamp_);
        m.delayL[m.delayPos % m.delayL.size()] = leadL * 0.14f + dampR * 0.42f;
        m.delayR[m.delayPos % m.delayR.size()] = leadR * 0.14f + dampL * 0.42f;
        ++m.delayPos;
        left = follow(f[2], drum + bassL + leadL * 0.18f + dampL * 0.40f, brightOut_) * kGain[themeIdx];
        right = follow(f[3], drum + bassR + leadR * 0.18f + dampR * 0.40f, brightOut_) * kGain[themeIdx];
        return;
    }

    const double position = now / th.chordSec;
    const int index = int(position);
    const double within = (position - index) * th.chordSec;
    const double fade = saturate((within - (th.chordSec - th.chordFade)) / th.chordFade);
    const int* activeChord = th.chords[index % 8];

    float bedL = 0, bedR = 0;
    for (int layer = 0; layer < 2; ++layer) {
        const int* chord = th.chords[(index + layer) % 8];
        const double level = (layer == 0 ? std::cos(fade * kPi / 2) : std::sin(fade * kPi / 2)) * arc;
        if (level < 1e-4) continue;
        const double subHz = midiHz(chord[0] - 12);

        if (themeIdx == 0) {
            // 0: Cathedral Pipe Organ (rich drawbar harmonics: 16', 8', 4', 2-2/3', 2')
            const double sub = std::sin(kTau * subHz * now) * 0.45 * level;
            bedL += float(sub * 0.5); bedR += float(sub * 0.5);
            for (int n = 0; n < 5; ++n) {
                const double hz = midiHz(chord[n]);
                const double pA = kTau * hz * now, pB = kTau * hz * 1.0022 * now + n * 0.7;
                const double org = (std::sin(pA) * 0.50 + std::sin(2.0 * pA) * 0.30 +
                                    std::sin(3.0 * pA) * 0.16 + std::sin(4.0 * pA) * 0.10 +
                                    std::sin(pB) * 0.35) * (0.72 + 0.28 * std::sin(kTau * 0.04 * now + n));
                const double w = level / (1.0 + n * 0.40);
                const double pan = 0.5 + 0.34 * std::sin(n * 2.1);
                bedL += float(org * (1.0 - pan) * w * 0.36);
                bedR += float(org * pan * w * 0.36);
            }
        } else if (themeIdx == 1) {
            // 1: Frontier Pulse — Warm sleek poly-pad underneath a driving 108 BPM bass arp
            const double pulse = 0.75 + 0.25 * std::sin(kTau * (108.0 / 60.0) * now);
            for (int n = 1; n < 5; ++n) {
                const double hz = midiHz(chord[n]);
                const double sawA = 2.0 * (hz * now - std::floor(hz * now)) - 1.0;
                const double sawB = 2.0 * (hz * 1.005 * now - std::floor(hz * 1.005 * now)) - 1.0;
                const double w = level * pulse / (1.4 + n * 0.45);
                const double pan = 0.5 + 0.38 * std::sin(n * 1.9);
                bedL += float((sawA * (1.0 - pan) + sawB * pan * 0.3) * w * 0.24);
                bedR += float((sawB * pan + sawA * (1.0 - pan) * 0.3) * w * 0.24);
            }
        } else if (themeIdx == 2) {
            // 2: Basalt Cathedral — Deep bowed Cello/Contrabass drone (rich saw vibrato + breathy air)
            const double turns1 = vibrato(midiHz(chord[0]), 0.0045, 4.6, 0.0, now);
            const double turns2 = vibrato(midiHz(chord[1]), 0.0038, 4.1, 1.2, now);
            const double bow = 0.70 + 0.30 * std::sin(kTau * 0.09 * now);
            const double saw1 = 2.0 * (turns1 - std::floor(turns1)) - 1.0;
            const double saw2 = 2.0 * (turns2 - std::floor(turns2)) - 1.0;
            const double sub = std::sin(kTau * subHz * now) * 0.50;
            bedL += float((saw1 * 0.55 + saw2 * 0.30 + sub) * bow * level * 0.42);
            bedR += float((saw1 * 0.45 + saw2 * 0.40 + sub) * bow * level * 0.42);
        } else if (themeIdx == 3) {
            // 3: Campfire and Stars — warm electric piano chords with gentle 3.8 Hz stereo tremolo
            const double tremL = 0.72 + 0.28 * std::sin(kTau * 3.8 * now);
            const double tremR = 0.72 - 0.28 * std::sin(kTau * 3.8 * now);
            for (int n = 0; n < 5; ++n) {
                const double hz = midiHz(chord[n] + (n == 0 ? 12 : 0));
                const double keys = std::sin(kTau * hz * now) * 0.78 + std::sin(kTau * hz * 2.0 * now) * 0.14;
                const double w = level / (1.2 + n * 0.35);
                bedL += float(keys * tremL * w * 0.26);
                bedR += float(keys * tremR * w * 0.26);
            }
        } else if (themeIdx == 4) {
            // 4: Orbital Metropolis — synth brass swells (lush detuned saw chorus and swell)
            const double swell = 0.45 + 0.55 * std::pow(0.5 + 0.5 * std::sin(kTau * (1.0 / th.chordSec) * within - kPi * 0.5), 1.4);
            const double sub = std::sin(kTau * subHz * now) * 0.48 * level;
            bedL += float(sub * 0.5); bedR += float(sub * 0.5);
            for (int n = 0; n < 5; ++n) {
                const double turns = vibrato(midiHz(chord[n]), 0.003, 5.2, n, now);
                const double s1 = 2.0 * (turns - std::floor(turns)) - 1.0;
                const double s2 = 2.0 * (turns * 1.0065 - std::floor(turns * 1.0065)) - 1.0;
                const double w = level * swell / (1.1 + n * 0.35);
                const double pan = 0.5 + 0.36 * std::sin(n * 2.4);
                bedL += float((s1 * (1.0 - pan) + s2 * pan * 0.4) * w * 0.30);
                bedR += float((s2 * pan + s1 * (1.0 - pan) * 0.4) * w * 0.30);
            }
        } else {
            // 5: Into the Abyss — Ethereal Formant Cosmic Choir + High Violin Harmonics
            const double sub = std::sin(kTau * subHz * now) * 0.52 * level * (0.7 + 0.3 * std::sin(kTau * 0.35 * now));
            bedL += float(sub * 0.5); bedR += float(sub * 0.5);
            for (int n = 0; n < 5; ++n) {
                const double hz = midiHz(chord[n] + (n >= 3 ? 12 : 0));
                const double p = kTau * vibrato(hz, 0.0055, 4.8 + 0.4 * n, n, now);
                // Odd-rich choir/string timbre
                const double vox = std::sin(p) * 0.55 + std::sin(2.0 * p) * 0.25 + std::sin(3.0 * p) * 0.22 + std::sin(5.0 * p) * 0.10;
                const double w = level / (1.1 + n * 0.32);
                const double pan = 0.5 + 0.40 * std::sin(n * 2.5 + 0.6);
                bedL += float(vox * (1.0 - pan) * w * 0.34);
                bedR += float(vox * pan * w * 0.34);
            }
        }
    }

    // Theme-specific bed filtering (formant/cello/brass/organ/pad character)
    double bedCut = th.baseCut + th.cutRange * std::sin(kTau * 0.025 * now + themeIdx);
    if (themeIdx == 2) bedCut = 520.0 + 260.0 * std::sin(kTau * 0.07 * now);           // Warm dark cello body
    if (themeIdx == 4) bedCut = 620.0 + 1150.0 * std::pow(0.5 + 0.5 * std::sin(kTau * (1.0 / th.chordSec) * within - kPi * 0.5), 1.6);  // the brass filter blooms
    if (themeIdx == 5) bedCut = 780.0 + 340.0 * std::sin(kTau * 0.04 * now);           // Choir vowel warmth
    const float bedK = onePole(bedCut, dt_);
    bedL = follow(f[12], bedL, bedK);
    bedR = follow(f[13], bedR, bedK);
    if (themeIdx == 2) {
        // Add whispery cavern air-flute breath on Basalt Cathedral
        const float high = follow(f[4], noise(), airLp_);
        const float air = high - follow(f[5], noise(), airHp_);
        const float windSw = float(0.5 + 0.5 * std::sin(kTau * 0.08 * now)) * 0.035f;
        bedL += air * windSw; bedR += air * windSw * 0.85f;
    }

    // Rhythmic accompaniment layer (makes Themes 1, 3, 4, 5 rhythmically distinct!)
    float rhythmL = 0, rhythmR = 0;
    if (themeIdx == 1) {
        // 108 BPM 8th-note driving analog bass arpeggiator + soft heartbeat kick
        constexpr double stepSec = 60.0 / 108.0 / 2.0;   // 8th note (~0.2778s)
        if (now >= m.nextArp) {
            const int arpPattern[8] = {0, 1, 2, 1, 0, 2, 3, 1};
            const int midi = activeChord[arpPattern[m.arpStep % 8]];
            const float accent = (m.arpStep % 4 == 0) ? 1.0f : 0.68f;
            m.bells.push_back({midiHz(midi), 0.0, 0.5 + 0.18 * std::sin(m.arpStep * 1.1), 0.24, accent * 0.85f, 4});
            ++m.arpStep;
            m.nextArp += stepSec;
        }
        // Soft sub-kick pulse on every beat (quarter note)
        const double beatT = std::fmod(now, 60.0 / 108.0);
        if (beatT < 0.14) {
            const float kick = float(std::sin(kTau * (85.0 * beatT - 220.0 * beatT * beatT)) * std::exp(-beatT / 0.045) * saturate(beatT * 400.0) * saturate((0.14 - beatT) / 0.02)) * 0.09f * float(arc);
            rhythmL += kick; rhythmR += kick;
        }
    } else if (themeIdx == 3) {
        // 3/4 acoustic harp / guitar waltz fingerpicking (~88 BPM)
        constexpr double stepSec = 60.0 / 88.0 / 2.0;
        if (now >= m.nextArp) {
            const int waltz[6] = {0, 2, 3, 4, 3, 2};
            const int midi = activeChord[waltz[m.arpStep % 6]] + 12;
            const float accent = (m.arpStep % 6 == 0) ? 0.95f : 0.65f;
            m.bells.push_back({midiHz(midi), 0.0, 0.35 + 0.30 * ((m.arpStep % 6) / 5.0), 1.45, accent * 0.78f, 1});
            ++m.arpStep;
            m.nextArp += stepSec;
        }
    } else if (themeIdx == 4) {
        // Sleek glass-marimba syncopated sci-fi city pulse (~96 BPM)
        constexpr double stepSec = 60.0 / 96.0 / 2.0;
        if (now >= m.nextArp) {
            if (m.arpStep % 4 != 3) {   // syncopated groove
                const int pat[6] = {2, 4, 3, 1, 4, 2};
                const int midi = activeChord[pat[m.arpStep % 6]] + 12;
                m.bells.push_back({midiHz(midi), 0.0, 0.25 + 0.50 * ((m.arpStep % 3) / 2.0), 0.55, 0.72f, 3});
            }
            ++m.arpStep;
            m.nextArp += stepSec;
        }
    } else if (themeIdx == 5) {
        // Deep-space hypnotic sonar heartbeat every 2.4s
        const double pulseT = std::fmod(now, 2.4);
        if (pulseT < 0.35) {
            const float thump = float(std::sin(kTau * 44.0 * pulseT) * std::exp(-pulseT / 0.11) * saturate(pulseT * 120.0) * saturate((0.35 - pulseT) / 0.05)) * 0.11f;
            rhythmL += thump; rhythmR += thump;
        }
    }

    // Lead / Melodic voice triggering (distinct instrument `kind` per theme!)
    if (now >= m.nextBell) {
        if (m.motifLeft <= 0) {
            m.motifLeft = (themeIdx == 2 || themeIdx == 5) ? m.rng.rangeInt(1, 3) : m.rng.rangeInt(2, 5);
            m.motifStep = m.rng.rangeInt(0, 4);
        }
        int midi = activeChord[m.motifStep % 5] + 12;
        if (m.rng.range(0.0, 1.0) < 0.48) midi = th.scale[m.rng.rangeInt(0, 7)];
        const double pan = 0.22 + 0.56 * ((m.motifStep % 4) / 3.0) + m.rng.range(-0.08, 0.08);
        const float vel = float(m.rng.range(0.65, 1.0) * (0.78 + 0.28 * std::sin(kPi * arcPhase)));
        const int kindMap[6] = {0, 4, 2, 5, 3, 5};   // piano, synth lead, bronze bowl, warm flute, glass marimba, ethereal flute
        m.bells.push_back({midiHz(midi), 0.0, std::clamp(pan, 0.15, 0.85), th.bellDur * m.rng.range(0.85, 1.25), vel, kindMap[themeIdx]});
        m.motifStep += m.rng.rangeInt(1, 2);
        --m.motifLeft;
        m.nextBell = now + (m.motifLeft > 0 ? m.rng.range(th.arpStepMin, th.arpStepMax)
                                            : m.rng.range(th.motifGapMin, th.motifGapMax));
    }

    float leadL = 0, leadR = 0;
    for (Bell& b : m.bells) {
        const double t = b.time;
        double tone = 0.0;
        if (b.kind == 0) {
            // Felt Piano: soft 10ms hammer + warm decay
            const double atk = saturate(t * 95.0);
            tone = (std::sin(kTau * b.freq * t) * std::exp(-t / b.dur) +
                    0.28 * std::sin(kTau * b.freq * 2.0 * t + 0.2) * std::exp(-t / (b.dur * 0.38)) +
                    0.10 * std::sin(kTau * b.freq * 3.0 * t + 0.7) * std::exp(-t / 0.18)) * atk;
        } else if (b.kind == 1) {
            // Plucked Acoustic Harp / Guitar: bright crisp pluck decaying to warm fundamental
            const double atk = saturate(t * 320.0);
            tone = (std::sin(kTau * b.freq * t) * std::exp(-t / b.dur) +
                    0.45 * std::sin(kTau * b.freq * 2.0 * t) * std::exp(-t / (b.dur * 0.32)) +
                    0.25 * std::sin(kTau * b.freq * 3.0 * t) * std::exp(-t / 0.14) +
                    0.12 * std::sin(kTau * b.freq * 4.0 * t) * std::exp(-t / 0.06)) * atk * 0.85;
        } else if (b.kind == 2) {
            // Struck Bronze Bowl / Cathedral Bell: lush inharmonic metallic shimmer
            const double atk = saturate(t * 140.0);
            tone = (std::sin(kTau * b.freq * 0.5 * t) * std::exp(-t / (b.dur * 1.4)) * 0.65 +
                    std::sin(kTau * b.freq * t) * std::exp(-t / b.dur) * 0.50 +
                    std::sin(kTau * b.freq * 2.756 * t + 0.4) * std::exp(-t / (b.dur * 0.45)) * 0.28 +
                    std::sin(kTau * b.freq * 5.404 * t + 1.1) * std::exp(-t / 0.35) * 0.10) * atk * 0.75;
        } else if (b.kind == 3) {
            // Crystalline Glass Marimba: pure wooden-glass percussive resonance
            const double atk = saturate(t * 400.0);
            tone = (std::sin(kTau * b.freq * t) * std::exp(-t / b.dur) +
                    0.22 * std::sin(kTau * b.freq * 4.0 * t) * std::exp(-t / 0.08)) * atk * 0.85;
        } else if (b.kind == 4) {
            // Analog bass or lead pluck: punchy filter-snapped saw/square blend
            const double atk = saturate(t * 280.0);
            const double env = std::exp(-t / b.dur) * atk;
            const double fEnv = std::exp(-t / (b.dur * 0.32));
            tone = (std::sin(kTau * b.freq * t) * 0.65 +
                    std::sin(kTau * b.freq * 2.0 * t) * 0.38 * fEnv +
                    std::sin(kTau * b.freq * 3.0 * t) * 0.22 * fEnv * fEnv) * env * 0.85;
        } else {
            // Warm Ethereal Flute / Solo String: slow expressive swell + gentle vibrato
            const double turns = vibrato(b.freq, 0.006, 5.2, 0.0, t);
            const double env = saturate(t / 0.28) * std::exp(-std::max(t - 0.35, 0.0) / (b.dur * 0.85));
            tone = (std::sin(kTau * turns) * 0.78 +
                    0.18 * std::sin(kTau * 2.0 * turns) * 0.5) * env * 0.80;
        }
        tone *= b.vel * noteTail(b.time, noteLife(b.dur, 9.5));
        leadL += float(tone * (1.0 - b.pan));
        leadR += float(tone * b.pan);
        b.time += dt_;
    }
    std::erase_if(m.bells, [](const Bell& b) { return b.time > noteLife(b.dur, 9.5); });
    if (m.bells.size() > 28) m.bells.erase(m.bells.begin());

    // Lush stereo ping-pong delay with warm high-frequency damping.
    const float echoL = m.delayL[m.delayPos % m.delayL.size()], echoR = m.delayR[m.delayPos % m.delayR.size()];
    const float dampL = follow(f[0], echoL, warmDamp_);
    const float dampR = follow(f[1], echoR, warmDamp_);
    const float dryL = bedL * 0.115f + leadL * 0.068f + rhythmL;
    const float dryR = bedR * 0.115f + leadR * 0.068f + rhythmR;
    m.delayL[m.delayPos % m.delayL.size()] = (bedL * 0.06f + leadL * 0.065f) + dampR * 0.54f;
    m.delayR[m.delayPos % m.delayR.size()] = (bedR * 0.06f + leadR * 0.065f) + dampL * 0.54f;
    ++m.delayPos;
    left = follow(f[2], dryL + dampL * 0.72f, warmOut_) * kGain[themeIdx];
    right = follow(f[3], dryR + dampR * 0.72f, warmOut_) * kGain[themeIdx];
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
