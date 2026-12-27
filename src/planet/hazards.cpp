#include "planet/hazards.h"

#include <algorithm>
#include <cmath>

namespace wx {

namespace {

constexpr float kShelteredRechargePerSec = 18.0f;
constexpr float kMildWorldRechargePerSec = 6.0f;
constexpr int kMaxSuitTier = 5;
constexpr float kMitigationPerTier = 0.08f;  // up to 40% drain reduction at tier 5

}  // namespace

const char* SurfaceHazard::label() const {
    if (sheltered) return "Sheltered";
    switch (kind) {
        case HazardKind::ExtremeHeat:
            return "Thermal Hazard";
        case HazardKind::CryoFreeze:
            return "Cryo Freeze";
        case HazardKind::DustAbrasion:
            return "Abrasive Storm";
        case HazardKind::ToxicRadiation:
            return "Radiation";
        case HazardKind::None:
        default:
            return "Nominal";
    }
}

SurfaceHazard evaluateSurfaceHazard(PlanetType type, const WeatherState& weather, bool sheltered,
                                    int extractorOrSuitLevel) {
    SurfaceHazard h;
    if (sheltered) {
        h.kind = HazardKind::None;
        h.drainPerSec = 0.0f;
        h.rechargePerSec = kShelteredRechargePerSec;
        h.sheltered = true;
        return h;
    }

    const float intensity = std::clamp(weather.intensity, 0.0f, 1.0f);
    const int tier = std::clamp(extractorOrSuitLevel, 0, kMaxSuitTier);
    const float mitigation = 1.0f - kMitigationPerTier * static_cast<float>(tier);

    switch (type) {
        case PlanetType::Lava: {
            h.kind = HazardKind::ExtremeHeat;
            float baseDrain = 3.0f;
            if (weather.kind == WeatherKind::AshWind) {
                baseDrain += 2.5f * intensity;  // up to 5.5 %/s during ash storms
            }
            h.drainPerSec = baseDrain * mitigation;
            h.rechargePerSec = 0.0f;
            break;
        }
        case PlanetType::Ice:
        case PlanetType::IceGiant: {
            h.kind = HazardKind::CryoFreeze;
            float baseDrain = 2.0f;
            if (weather.kind == WeatherKind::Snow) {
                baseDrain += 2.5f * intensity;  // up to 4.5 %/s during blizzards
            }
            h.drainPerSec = baseDrain * mitigation;
            h.rechargePerSec = 0.0f;
            break;
        }
        case PlanetType::Desert: {
            if (weather.kind == WeatherKind::DustStorm && intensity > 0.1f) {
                h.kind = HazardKind::DustAbrasion;
                const float baseDrain = 1.5f + 2.5f * intensity;  // 1.75..4.0 %/s
                h.drainPerSec = baseDrain * mitigation;
                h.rechargePerSec = 0.0f;
            } else {
                h.kind = HazardKind::None;
                h.drainPerSec = 0.0f;
                h.rechargePerSec = kMildWorldRechargePerSec;
            }
            break;
        }
        case PlanetType::Barren: {
            if (weather.kind == WeatherKind::DustStorm && intensity > 0.1f) {
                h.kind = HazardKind::DustAbrasion;
                const float baseDrain = 1.5f + 2.0f * intensity;
                h.drainPerSec = baseDrain * mitigation;
                h.rechargePerSec = 0.0f;
            } else {
                h.kind = HazardKind::None;
                h.drainPerSec = 0.0f;
                h.rechargePerSec = kMildWorldRechargePerSec;
            }
            break;
        }
        case PlanetType::GasGiant: {
            h.kind = HazardKind::ToxicRadiation;
            const float baseDrain = 4.0f + 1.5f * intensity;
            h.drainPerSec = baseDrain * mitigation;
            h.rechargePerSec = 0.0f;
            break;
        }
        case PlanetType::Terran:
        case PlanetType::Ocean:
        default: {
            h.kind = HazardKind::None;
            h.drainPerSec = 0.0f;
            h.rechargePerSec = kMildWorldRechargePerSec;
            break;
        }
    }

    return h;
}

bool stepSuitShield(double& shieldPct, const SurfaceHazard& h, double dt) {
    if (!std::isfinite(shieldPct)) shieldPct = 0.0;
    if (!(dt > 0.0) || !std::isfinite(dt)) {
        shieldPct = std::clamp(shieldPct, 0.0, 100.0);
        return shieldPct <= 0.0;
    }

    const double netPerSec = static_cast<double>(h.rechargePerSec) - static_cast<double>(h.drainPerSec);
    shieldPct = std::clamp(shieldPct + netPerSec * dt, 0.0, 100.0);
    return shieldPct <= 0.0;
}

}  // namespace wx
