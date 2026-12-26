// The footsteps: every ground has its own, all as loud as one another, and the ground chosen under a
// walker agrees with what is drawn there.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <complex>
#include <cstdio>
#include <map>
#include <vector>

#include "planet/step_surface.h"
#include "planet/sward.h"
#include "planet/terrain.h"

using namespace wx;

static constexpr double kTurn = 6.283185307179586;

static int failures = 0;
#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);          \
            ++failures;                                                          \
        }                                                                        \
    } while (0)

namespace {

constexpr const char* kNames[kStepSurfaces] = {"earth", "grass", "sand", "snow", "stone", "metal", "wood"};
constexpr int kRate = 48000, kWindow = kRate * 2 / 5;     // 0.4 s: the whole of a step

// A synthesiser with the music gone quiet.
struct Quiet : Synth {
    Quiet() : Synth(5) {
        AudioState off;
        off.music = 0;
        setState(off);
        run(kRate);
    }
    std::vector<float> run(int frames) {
        std::vector<float> out(size_t(frames) * 2);
        render(out.data(), frames);
        return out;
    }
};

// The mean frequency of a sound, weighted by its power.
double centroidHz(const std::vector<float>& stereo) {
    std::vector<std::complex<double>> a(32768);
    for (size_t i = 0; i < stereo.size() / 2 && i < a.size(); ++i) a[i] = double(stereo[2 * i] + stereo[2 * i + 1]);
    const size_t n = a.size();
    for (size_t i = 1, j = 0; i < n; ++i) {
        size_t bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap(a[i], a[j]);
    }
    for (size_t len = 2; len <= n; len <<= 1) {
        const std::complex<double> turn = std::polar(1.0, -kTurn / double(len));
        for (size_t i = 0; i < n; i += len) {
            std::complex<double> w = 1;
            for (size_t k = 0; k < len / 2; ++k, w *= turn) {
                const std::complex<double> u = a[i + k], v = a[i + k + len / 2] * w;
                a[i + k] = u + v;
                a[i + k + len / 2] = u - v;
            }
        }
    }
    double sum = 0, weight = 0;
    for (size_t i = 1; i < n / 2; ++i) {
        const double power = std::norm(a[i]);
        sum += power * double(i) * kRate / double(n);
        weight += power;
    }
    return sum / weight;
}

void sounds() {
    double db[kStepSurfaces], centroid[kStepSurfaces];
    for (int s = 0; s < kStepSurfaces; ++s) {
        Quiet synth;
        constexpr int kSteps = 24;
        double energy = 0, peak = 0, length = 0, bright = 0;
        for (int k = 0; k < kSteps; ++k) {
            synth.step(StepSurface(s), 1.15f);     // as at a run
            const std::vector<float> step = synth.run(kWindow), after = synth.run(kRate / 10);
            for (size_t i = 0; i < step.size(); ++i) {
                CHECK(std::isfinite(step[i]));
                energy += double(step[i]) * step[i];
                peak = std::max(peak, std::fabs(double(step[i])));
                if (std::fabs(step[i]) > 0.001f) length = std::max(length, double(i / 2) / kRate);
            }
            for (float x : after) CHECK(std::fabs(x) < 0.001f);
            bright += centroidHz(step);
        }
        db[s] = 10.0 * std::log10(energy / (2.0 * kWindow * kSteps));
        centroid[s] = bright / kSteps;
        std::printf("%-6s rms %.1f dB  peak %.3f  centroid %5.0f Hz  duration %.3f s\n", kNames[s], db[s], peak, centroid[s], length);
        CHECK(db[s] > -48.0 && peak > 0.05 && peak < 0.6 && length < 0.4);
    }
    CHECK(*std::max_element(db, db + kStepSurfaces) - *std::min_element(db, db + kStepSurfaces) < 3.0);
    for (StepSurface hard : {StepSurface::Stone, StepSurface::Metal})
        for (StepSurface soft : {StepSurface::Grass, StepSurface::Sand}) CHECK(centroid[int(hard)] > 1.3 * centroid[int(soft)]);
    CHECK(centroid[int(StepSurface::Wood)] < 0.5 * centroid[int(StepSurface::Sand)]);

    for (int s = 0; s < kStepSurfaces; ++s) {
        Quiet a, b;
        a.step(StepSurface(s));
        b.step(StepSurface(s));
        const std::vector<float> one = a.run(kWindow);
        CHECK(one == b.run(kWindow));
        a.step(StepSurface(s));
        CHECK(one != a.run(kWindow));
    }
    // The work sounds and the old calls: Sound::Step is a step on earth.
    Quiet a;
    a.trigger(Sound::Step);
    const std::vector<float> out = a.run(kWindow);
    CHECK(std::any_of(out.begin(), out.end(), [](float x) { return std::fabs(x) > 0.02f; }));
}

void built() {
    using build::OutpostStyle;
    CHECK(parcelSurface(1, OutpostStyle::Orbital) == StepSurface::Metal);
    CHECK(parcelSurface(0, OutpostStyle::Frontier) == StepSurface::Metal);
    CHECK(parcelSurface(3, OutpostStyle::Orbital) == StepSurface::Stone);
    CHECK(parcelSurface(1, OutpostStyle::Monolith) == StepSurface::Stone);
    CHECK(parcelSurface(8, OutpostStyle::Orbital) == StepSurface::Grass);
    CHECK(bridgeSurface(CivilizationEra::Prehistoric) == StepSurface::Wood);
    CHECK(bridgeSurface(CivilizationEra::Medieval) == StepSurface::Stone);
    CHECK(bridgeSurface(CivilizationEra::SciFi) == StepSurface::Metal);

    StepSurface out = StepSurface::Earth;
    auto at = [&](const Site& site, double x, double z, PlanetType type = PlanetType::Terran) {
        return townSurface(site, x, z, type, out);
    };
    // A gate in the wild: its slabs, then the country.
    Site wild;
    wild.city = false;
    CHECK(at(wild, 0, -10) && out == StepSurface::Stone);
    CHECK(!at(wild, 200, 0));
    // A city of the last era: the plaza, the streets and the pavements are stone.
    Site city;
    city.city = true;
    city.cityRadius = 1200;
    CHECK(at(city, 40, 40) && out == StepSurface::Stone);
    CHECK(at(city, 224, 210) && out == StepSurface::Stone);     // the middle of a street (blocks of 64 m)
    CHECK(!at(city, 3000, 0));
    // A prehistoric village: trodden earth on its lanes, grass or sand between them by the world.
    Site village;
    village.gate = false;
    village.city = true;
    village.era = CivilizationEra::Prehistoric;
    village.cityRadius = 150;
    village.block = 30;
    village.organicRadius = 195;
    village.lanes.push_back({-150, 0, 150, 0, 1.7f});
    CHECK(at(village, 60, 0) && out == StepSurface::Earth);
    CHECK(at(village, 60, 40) && out == StepSurface::Grass);
    CHECK(at(village, 60, 40, PlanetType::Desert) && out == StepSurface::Sand);
    CHECK(at(village, 60, 40, PlanetType::Ice) && out == StepSurface::Snow);
    // A medieval village keeps earth on its lanes; a medieval town paves them.
    village.era = CivilizationEra::Medieval;
    CHECK(at(village, 60, 0) && out == StepSurface::Earth);
    village.block = 44;
    village.cityRadius = 400;
    village.organicRadius = 520;
    CHECK(at(village, 60, 0) && out == StepSurface::Stone);
}

Planet world(PlanetType type) {
    Planet p;
    p.type = type;
    p.radiusKm = 3000;
    p.seed = 0xC0FFEEull + uint64_t(type);
    p.tempK = 288;
    return p;
}

// What a walker meets at places spread over a whole world.
std::map<StepSurface, int> roam(const Terrain& terrain, uint64_t seed, int count) {
    std::map<StepSurface, int> found;
    for (int i = 0; i < count; ++i) {
        const double y = 1.0 - 2.0 * (i + 0.5) / count, a = 2.39996323 * i, r = std::sqrt(1.0 - y * y);
        ++found[naturalSurface(terrain, seed, {r * std::cos(a), y, r * std::sin(a)})];
    }
    return found;
}

void natural() {
    constexpr int kPlaces = 1500;
    for (PlanetType type : {PlanetType::Terran, PlanetType::Ocean, PlanetType::Desert, PlanetType::Ice, PlanetType::Lava, PlanetType::Barren}) {
        const Planet p = world(type);
        const Terrain terrain(p);
        roam(terrain, p.seed, 50);      // what is planned on first use
        const auto from = std::chrono::steady_clock::now();
        std::map<StepSurface, int> found = roam(terrain, p.seed, kPlaces);
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count() / kPlaces;
        std::printf("%-10s %.3f ms:", planetTypeName(type), ms);
        for (const auto& [surface, n] : found) std::printf(" %s %d", kNames[int(surface)], n);
        std::printf("\n");
        CHECK(ms < 0.2);
        CHECK(found[StepSurface::Metal] == 0 && found[StepSurface::Wood] == 0);
        switch (type) {
            case PlanetType::Terran: CHECK(found[StepSurface::Grass] > kPlaces / 20 && found[StepSurface::Snow] > 0); break;
            case PlanetType::Desert: CHECK(found[StepSurface::Sand] > kPlaces / 3 && found[StepSurface::Grass] == 0); break;
            case PlanetType::Ice: CHECK(found[StepSurface::Snow] > kPlaces / 3 && found[StepSurface::Grass] == 0); break;
            case PlanetType::Lava: CHECK(found[StepSurface::Stone] > kPlaces * 9 / 10); break;
            case PlanetType::Barren: CHECK(found[StepSurface::Earth] > kPlaces / 3 && found[StepSurface::Grass] == 0); break;
            default: break;
        }
    }
    // A beach next to the water is sand: flat ground a few metres over the sea of a living world.
    const Planet p = world(PlanetType::Terran);
    const Terrain terrain(p);
    int beaches = 0, sandy = 0;
    for (int i = 0; i < 200000 && beaches < 40; ++i) {
        const double y = 0.8 - 1.6 * (i + 0.5) / 200000, a = 2.39996323 * i, r = std::sqrt(1.0 - y * y);
        const dvec3 dir(r * std::cos(a), y, r * std::sin(a));
        double h = 0, water = 0;
        const Terrain::Cover cover = terrain.cover(dir, kMaxOctaves, h, water);
        if (h - water < 0.0005 || h - water > 0.004 || water < -0.001 || water > 0.001 || cover.bare > 0.1f) continue;
        const Sward::GroundShares share = Sward::shares(terrain, p.seed, dir, h, water, 0.0, double(cover.dry), double(cover.bare));
        if (share.second < 0.6) continue;
        ++beaches;
        if (naturalSurface(terrain, p.seed, dir) == StepSurface::Sand) ++sandy;
    }
    std::printf("beaches: %d of %d sandy\n", sandy, beaches);
    CHECK(beaches > 0 && sandy * 10 >= beaches * 8);
}

// The pace of the feet is a person's, from a stroll to the run of the game, and never slows as he hurries.
void cadence() {
    const auto rate = [](double paceMS) { return paceMS / stepLengthM(paceMS); };
    CHECK(rate(1.4) > 1.4 && rate(1.4) < 2.0);
    CHECK(rate(5.0) > 2.7 && rate(5.0) < 3.3);
    CHECK(rate(11.0) > 4.0 && rate(11.0) < 5.0);
    for (double v = 0.1; v < 20.0; v += 0.1) CHECK(rate(v + 0.1) > rate(v) && stepLengthM(v + 0.1) >= stepLengthM(v));
    CHECK(stepLengthM(0.0) > 0.4);
}

}  // namespace

int main() {
    sounds();
    cadence();
    built();
    natural();
    std::printf(failures ? "%d failures\n" : "ok\n", failures);
    return failures ? 1 : 0;
}
