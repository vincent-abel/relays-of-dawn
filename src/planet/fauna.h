// The animals of a planet: herds that graze the open ground, flocks in its sky and schools in its
// water, and on some worlds creatures of their own. Where each group lives, of which kind it is and how
// many it counts are drawn from the planet's seed alone, so that every player meets the same ones; the
// groups are only kept round the camera. They wander by themselves and run from the walker and from a
// ship that comes close.
#pragma once
#include <cstdint>
#include <unordered_map>
#include <vector>

#include "core/math.h"
#include "galaxy/system.h"

namespace wx {

class Terrain;

enum class Creature : uint8_t {
    Grazer,    // a four-legged grazer of the meadows, in herds
    Strider,   // a long-legged, long-necked walker of dry ground
    Bird,      // in flocks
    Fish,      // in schools, under the water
    Crawler,   // six-legged, on strange worlds
    Floater,   // a broad gliding thing of the air of strange worlds, which glows at night
    Count
};
constexpr int kCreatureCount = int(Creature::Count);
const char* creatureName(Creature c);

enum class FaunaBehavior : uint8_t {
    Grazing = 0,
    Herding = 1,
    Fleeing = 2,
    Curious = 3
};
const char* faunaBehaviorName(FaunaBehavior b);

// Pure state-machine inputs for a single surface creature in a local tangent frame (metres).
struct FaunaBehaviorInput {
    FaunaBehavior current = FaunaBehavior::Grazing;
    double stateTimerSec = 0.0;        // remaining seconds in transient state (e.g. fleeing)
    dvec3 posM;                        // creature position in local tangent plane (metres)
    dvec3 forward{1, 0, 0};            // current unit heading in tangent plane
    dvec3 playerPosM;                  // walker position (metres)
    double playerSpeedMs = 0.0;        // walker ground speed (m/s)
    bool hasPlayer = false;
    dvec3 shipPosM;                    // ship position (metres)
    bool hasShip = false;
    bool shipActive = false;           // ship flying/landing nearby
    dvec3 herdCenterM;                 // centroid of other group members (metres)
    dvec3 herdHeading{1, 0, 0};        // average heading of other group members
    double nearestMateDistM = 1e9;     // distance to nearest herd mate (metres)
    dvec3 nearestMatePosM;             // position of nearest herd mate (metres)
    int herdCount = 0;                 // number of other group members
};

struct FaunaBehaviorOutput {
    FaunaBehavior next = FaunaBehavior::Grazing;
    double nextTimerSec = 0.0;
    dvec3 desiredDir{1, 0, 0};         // unit tangent heading to steer toward
    double desiredSpeedMs = 0.0;       // desired ground speed (m/s)
    double alarm = 0.0;                // 0..1
    double graze = 0.0;                // 0..1
};

// Pure deterministic behavior transition for surface fauna (Grazing, Herding, Fleeing, Curious).
FaunaBehaviorOutput stepFaunaBehavior(const FaunaBehaviorInput& in, double dt);

struct Animal {
    Creature kind = Creature::Grazer;
    FaunaBehavior behavior = FaunaBehavior::Grazing;
    dvec3 posKm;            // planet frame: the feet of a walker, the body of a bird or a fish
    dvec3 up;               // unit, from the planet's centre
    dvec3 forward;          // unit, along the ground: the way it faces
    float sizeM = 1;        // length of the body
    float gait = 0;         // where it is in its stride or its wing beat (radians)
    float pace = 0;         // 0 standing .. 1 running flat out
    float graze = 0;        // 0 head up .. 1 head down in the grass
    float seed = 0;         // 0..1, its own
    float alarm = 0;        // 0 at peace .. 1 fleeing
    float belowM = 0;       // a fish: how deep under the surface it swims
    float pitch = 0;        // a walker: how its body leans with the slope, radians, nose up
    float shown = 1;        // a fish: 1 seen under the water .. 0 hidden where the water is too shallow
    dvec3 movedKm;          // how far it went at the last update (planet frame): its motion on the picture
};

// What the animals react to: the walker, a ship.
struct FaunaThreat {
    dvec3 posKm;            // planet frame
    double reachM = 30;     // they run when it is nearer than this
    double speedMs = 6.0;   // ground speed (m/s); default > 5.5 keeps legacy sprint/threat callers fleeing
    bool isShip = false;    // true for a landed or flying ship
};

// The kind of animals a place would hold, from its climate (the same climate as the plants'). Pure.
struct FaunaPlace {
    PlanetType type = PlanetType::Terran;
    bool strange = false;   // the world grows strange species (FloraLook::alien > 0)
    bool atmosphere = true;
    double forest = 0, dry = 0, bare = 0;
    double heightKm = 0;
    double waterDepthM = 0; // of open water there
};
// The kind of the herd living at that place (Count when none would), and that of a flock (Count when none).
Creature herdKind(const FaunaPlace& place, double roll);
Creature flockKind(const FaunaPlace& place, double roll);

class Fauna {
public:
    Fauna(const Terrain& terrain, uint64_t planetSeed, bool atmosphere = true);
    // Moves on by `dt` seconds of the world's clock `time`, round the camera (`cameraKm`, planet frame);
    // fills in at most `budget` new groups. The same calls give the same animals.
    void update(const dvec3& cameraKm, double time, double dt, const std::vector<FaunaThreat>& threats, int budget = 4);
    const std::vector<Animal>& animals() const { return animals_; }
    size_t groups() const { return groups_.size(); }
    bool strange() const { return strange_; }

    static constexpr double kHerdRangeM = 1300, kFlockRangeM = 2200, kSchoolRangeM = 350;

private:
    struct Member {
        dvec3 offsetM;        // a walker: its place round the herd's middle (east, north); a bird or a fish: its place in the group
        dvec3 posKm, forward;
        double groundKm = 0;  // height of the ground under it
        double measuredGroundKm = 0, slope = 0;   // where it was last measured, and how it rose (km per metre)
        dvec3 measuredAt;
        double wait = 0;      // seconds until it moves again (a grazer)
        double gait = 0, pace = 0, graze = 0, alarm = 0, pitch = 0;
        FaunaBehavior behavior = FaunaBehavior::Grazing;
        double behaviorTimer = 0.0;
        bool leveled = false;   // its height and lean were measured where it stands now
        dvec3 leveledFacing;    // facing this way
        double bedKm = -1e9;    // a fish: the height of the bed under it, measured at bedAt
        dvec3 bedAt;
        double shown = 1;
        float sizeM = 1, seed = 0;
    };
    struct Group {
        Creature kind = Creature::Grazer;
        dvec3 homeKm;         // the middle of the herd, the centre the flock wheels about, the school's pool
        double homeGroundKm = 0;
        double radiusM = 20, heightM = 0;
        bool soaring = false;      // great birds circling high on the rising air
        bool skein = false;        // birds flying in a V behind a leader, beating their wings together
        double fleeSince = -1e9;   // when it last took fright
        dvec3 fleeDir;             // which way, along the ground
        dvec3 driftM;              // how far the flock or the school has moved off its course
        std::vector<Member> members;
        bool stillThere = true;
    };
    bool makeGroup(int layer, int64_t i, int64_t j, int64_t k, Group& out) const;
    void moveHerd(Group& g, double time, double dt, const std::vector<FaunaThreat>& threats, const dvec3& cameraKm);
    void moveFlock(Group& g, double time, double dt, const std::vector<FaunaThreat>& threats);
    void moveSkein(Group& g, double time, double dt, double w, double fright, const dvec3& east, const dvec3& north, const dvec3& up);
    void moveSchool(Group& g, double time, double dt, const std::vector<FaunaThreat>& threats);
    double groundAt(const dvec3& dir, double& waterKm) const;

    const Terrain& terrain_;
    uint64_t seed_;
    bool atmosphere_, strange_;
    std::unordered_map<uint64_t, Group> groups_;
    std::vector<Animal> animals_;
};

}  // namespace wx
