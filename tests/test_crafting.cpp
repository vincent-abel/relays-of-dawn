// Unit tests for Multi-Resource Gathering & Blueprint Crafting (world/crafting.h)
// and backwards-compatible progress.txt persistence (game/progress.h).
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <limits>
#include <string>

#include "game/progress.h"
#include "test_dirs.h"
#include "world/crafting.h"

using namespace wx;

static int failures = 0;
#define CHECK(cond)                                                     \
    do {                                                                \
        if (!(cond)) {                                                  \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                 \
        }                                                               \
    } while (0)

namespace {

void testBiomeMapping() {
    // Near ruins always yields ExoticShards regardless of biome.
    const PlanetType allBiomes[] = {
        PlanetType::Lava,     PlanetType::Barren, PlanetType::Desert,   PlanetType::Terran,
        PlanetType::Ocean,    PlanetType::Ice,    PlanetType::GasGiant, PlanetType::IceGiant,
    };
    for (PlanetType t : allBiomes) {
        CHECK(rareResourceForPlanet(t, true) == RareResource::ExoticShards);
    }

    // Standard biome mapping when not near ruins.
    CHECK(rareResourceForPlanet(PlanetType::Ice, false) == RareResource::CryoIce);
    CHECK(rareResourceForPlanet(PlanetType::IceGiant, false) == RareResource::CryoIce);
    CHECK(rareResourceForPlanet(PlanetType::Lava, false) == RareResource::RareMetals);
    CHECK(rareResourceForPlanet(PlanetType::Desert, false) == RareResource::Silicates);
    CHECK(rareResourceForPlanet(PlanetType::Barren, false) == RareResource::Silicates);
    CHECK(rareResourceForPlanet(PlanetType::GasGiant, false) == RareResource::Silicates);
    CHECK(rareResourceForPlanet(PlanetType::Terran, false) == RareResource::ExoticShards);
    CHECK(rareResourceForPlanet(PlanetType::Ocean, false) == RareResource::ExoticShards);

    // Names
    CHECK(std::string(rareResourceName(RareResource::Silicates)) == "Silicates");
    CHECK(std::string(rareResourceName(RareResource::RareMetals)) == "Rare Metals");
    CHECK(std::string(rareResourceName(RareResource::CryoIce)) == "Cryo-Ice");
    CHECK(std::string(rareResourceName(RareResource::ExoticShards)) == "Exotic Shards");
    CHECK(std::string(rareResourceName(RareResource::Count)) == "Unknown");
}

void testPouchBounds() {
    ResourcePouch p;
    CHECK(p.empty());
    for (int i = 0; i < kRareResourceCount; ++i) {
        CHECK(p.get(RareResource(i)) == 0);
    }
    // Invalid resource index & non-positive adds are safely ignored.
    CHECK(p.get(RareResource::Count) == 0);
    p.add(RareResource::Count, 10);
    p.add(RareResource::Silicates, 0);
    p.add(RareResource::Silicates, -5);
    CHECK(p.empty());

    // Normal add / has / consume
    p.add(RareResource::Silicates, 25);
    p.add(RareResource::RareMetals, 10);
    CHECK(!p.empty());
    CHECK(p.get(RareResource::Silicates) == 25);
    CHECK(p.has(RareResource::Silicates, 25));
    CHECK(!p.has(RareResource::Silicates, 26));
    CHECK(p.has(RareResource::Silicates, 0));
    CHECK(p.has(RareResource::Silicates, -1));
    CHECK(!p.has(RareResource::Count, 1));

    // Failed consume does not mutate
    CHECK(!p.consume(RareResource::Silicates, 26));
    CHECK(p.get(RareResource::Silicates) == 25);
    CHECK(!p.consume(RareResource::Count, 1));

    // Successful consume
    CHECK(p.consume(RareResource::Silicates, 10));
    CHECK(p.get(RareResource::Silicates) == 15);
    CHECK(p.consume(RareResource::Silicates, 0));
    CHECK(p.get(RareResource::Silicates) == 15);

    // Overflow clamping
    p.add(RareResource::CryoIce, kMaxRareResourceCount);
    p.add(RareResource::CryoIce, 50000);
    CHECK(p.get(RareResource::CryoIce) == kMaxRareResourceCount);

    // Sanitization clamps negatives and huge values
    ResourcePouch dirty;
    dirty.counts = {-12, 42, kMaxRareResourceCount + 500, 0};
    const ResourcePouch clean = saneResourcePouch(dirty);
    CHECK(clean.counts[0] == 0);
    CHECK(clean.counts[1] == 42);
    CHECK(clean.counts[2] == kMaxRareResourceCount);
    CHECK(clean.counts[3] == 0);

    // Extractor rig scaling for rare yield
    CHECK(rareYieldForDeposit(1.0) == 3);
    CHECK(rareYieldForDeposit(1.54) == 5);
    CHECK(rareYieldForDeposit(0.0) == 3);
    CHECK(rareYieldForDeposit(-2.0) == 3);
    CHECK(rareYieldForDeposit(std::numeric_limits<double>::quiet_NaN()) == 3);
}

void testBlueprintsAndCrafting() {
    // 1. EnergyCore: 60 Materials, 8 RareMetals, 4 ExoticShards -> +1 Core
    {
        const BlueprintSpec& sp = blueprintSpec(BlueprintId::EnergyCore);
        CHECK(sp.materialsCost == 60.0);
        CHECK(sp.rareCosts[size_t(RareResource::RareMetals)] == 8);
        CHECK(sp.rareCosts[size_t(RareResource::ExoticShards)] == 4);
        CHECK(sp.rewardCores == 1);

        ResourcePouch p;
        p.add(RareResource::RareMetals, 8);
        p.add(RareResource::ExoticShards, 3);  // 1 short
        double mat = 60.0;
        CHECK(!canCraft(BlueprintId::EnergyCore, mat, p));
        CHECK(!spendBlueprintInputs(BlueprintId::EnergyCore, mat, p));
        CHECK(mat == 60.0 && p.get(RareResource::RareMetals) == 8 && p.get(RareResource::ExoticShards) == 3);

        p.add(RareResource::ExoticShards, 1);
        CHECK(!canCraft(BlueprintId::EnergyCore, 59.0, p));
        CHECK(!canCraft(BlueprintId::EnergyCore, std::numeric_limits<double>::quiet_NaN(), p));
        CHECK(canCraft(BlueprintId::EnergyCore, mat, p));
        CHECK(spendBlueprintInputs(BlueprintId::EnergyCore, mat, p));
        CHECK(std::fabs(mat - 0.0) < 1e-9);
        CHECK(p.get(RareResource::RareMetals) == 0);
        CHECK(p.get(RareResource::ExoticShards) == 0);
    }

    // 2. HyperdriveFuelCell: 25 Materials, 6 CryoIce -> +40.0 fuel
    {
        const BlueprintSpec& sp = blueprintSpec(BlueprintId::HyperdriveFuelCell);
        CHECK(sp.materialsCost == 25.0);
        CHECK(sp.rareCosts[size_t(RareResource::CryoIce)] == 6);
        CHECK(sp.rewardFuel == 40.0);

        ResourcePouch p;
        p.add(RareResource::CryoIce, 10);
        double mat = 30.0;
        CHECK(canCraft(BlueprintId::HyperdriveFuelCell, mat, p));
        CHECK(spendBlueprintInputs(BlueprintId::HyperdriveFuelCell, mat, p));
        CHECK(std::fabs(mat - 5.0) < 1e-9);
        CHECK(p.get(RareResource::CryoIce) == 4);
    }

    // 3. OutpostPrefabKit: 40 Silicates, 10 RareMetals -> +100 Materials, +150 cr
    {
        const BlueprintSpec& sp = blueprintSpec(BlueprintId::OutpostPrefabKit);
        CHECK(sp.materialsCost == 0.0);
        CHECK(sp.rareCosts[size_t(RareResource::Silicates)] == 40);
        CHECK(sp.rareCosts[size_t(RareResource::RareMetals)] == 10);
        CHECK(sp.rewardMaterials == 100.0);
        CHECK(sp.rewardCredits == 150);

        ResourcePouch p;
        p.add(RareResource::Silicates, 45);
        p.add(RareResource::RareMetals, 12);
        double mat = 0.0;
        CHECK(canCraft(BlueprintId::OutpostPrefabKit, mat, p));
        CHECK(spendBlueprintInputs(BlueprintId::OutpostPrefabKit, mat, p));
        CHECK(p.get(RareResource::Silicates) == 5);
        CHECK(p.get(RareResource::RareMetals) == 2);
    }

    // 4. SurveyProbePack: 20 Silicates, 6 ExoticShards -> 300s +35% probe boost
    {
        const BlueprintSpec& sp = blueprintSpec(BlueprintId::SurveyProbePack);
        CHECK(sp.materialsCost == 0.0);
        CHECK(sp.rareCosts[size_t(RareResource::Silicates)] == 20);
        CHECK(sp.rareCosts[size_t(RareResource::ExoticShards)] == 6);
        CHECK(sp.rewardProbeBoostSec == 300.0);
        CHECK(std::fabs(sp.rewardProbeBoostMult - 1.35) < 1e-9);

        ResourcePouch p;
        p.add(RareResource::Silicates, 20);
        p.add(RareResource::ExoticShards, 6);
        double mat = 0.0;
        CHECK(canCraft(BlueprintId::SurveyProbePack, mat, p));
        CHECK(spendBlueprintInputs(BlueprintId::SurveyProbePack, mat, p));
        CHECK(p.empty());
    }

    // Invalid blueprint id
    {
        ResourcePouch p;
        p.add(RareResource::Silicates, 100);
        double mat = 100.0;
        CHECK(!canCraft(BlueprintId::Count, mat, p));
        CHECK(!spendBlueprintInputs(BlueprintId::Count, mat, p));
        CHECK(mat == 100.0 && p.get(RareResource::Silicates) == 100);
    }
}

void testProgressPersistenceRoundTrip() {
    const std::filesystem::path dir = testDirectory("crafting");
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    const std::filesystem::path legacyPath = dir / "legacy_progress.txt";
    const std::filesystem::path roundTripPath = dir / "crafting_progress.txt";

    // 1. Backwards compatibility: legacy file without rare_resources defaults to {0,0,0,0}.
    {
        std::ofstream out(legacyPath, std::ios::trunc);
        out << "relays-of-dawn progress 1\n"
            << "universe 777\n"
            << "hold 80 1 45\n"
            << "credits 250\n";
    }
    {
        Progress prog;
        prog.useFile(legacyPath.string());
        prog.follow(777, PlanetKey{});
        CHECK(prog.here().credits == 250);
        CHECK(prog.here().rareResources.empty());
        for (int i = 0; i < kRareResourceCount; ++i) {
            CHECK(prog.here().rareResources.get(RareResource(i)) == 0);
        }
    }

    // 2. Save and reload round-trip.
    {
        Progress prog;
        prog.useFile(roundTripPath.string());
        prog.follow(1337, PlanetKey{});
        prog.here().rareResources.add(RareResource::Silicates, 44);
        prog.here().rareResources.add(RareResource::RareMetals, 19);
        prog.here().rareResources.add(RareResource::CryoIce, 7);
        prog.here().rareResources.add(RareResource::ExoticShards, 11);
        prog.touch();
        std::string err;
        CHECK(prog.save(err, 12345));
        CHECK(err.empty());
    }
    {
        Progress loaded;
        loaded.useFile(roundTripPath.string());
        loaded.follow(1337, PlanetKey{});
        const ResourcePouch& rp = loaded.here().rareResources;
        CHECK(rp.get(RareResource::Silicates) == 44);
        CHECK(rp.get(RareResource::RareMetals) == 19);
        CHECK(rp.get(RareResource::CryoIce) == 7);
        CHECK(rp.get(RareResource::ExoticShards) == 11);
    }

    // 3. Negative values in file are sanitized cleanly.
    const std::filesystem::path badPath = dir / "bad_rare_progress.txt";
    {
        std::ofstream out(badPath, std::ios::trunc);
        out << "relays-of-dawn progress 1\n"
            << "universe 99\n"
            << "rare_resources -5 12 0 99999999\n";
    }
    {
        Progress loaded;
        loaded.useFile(badPath.string());
        loaded.follow(99, PlanetKey{});
        const ResourcePouch& rp = loaded.here().rareResources;
        CHECK(rp.get(RareResource::Silicates) == 0);
        CHECK(rp.get(RareResource::RareMetals) == 12);
        CHECK(rp.get(RareResource::CryoIce) == 0);
        CHECK(rp.get(RareResource::ExoticShards) == kMaxRareResourceCount);
    }

    std::filesystem::remove_all(dir, ec);
}

}  // namespace

int main() {
    testBiomeMapping();
    testPouchBounds();
    testBlueprintsAndCrafting();
    testProgressPersistenceRoundTrip();

    if (failures) {
        std::printf("%d check(s) failed\n", failures);
        return 1;
    }
    std::printf("all crafting tests passed\n");
    return 0;
}
