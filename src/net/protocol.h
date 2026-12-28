// Binary network framing and message serialization for the persistent universe.
// Pure C++20 codec with no OS socket or graphics dependency (lives in wx_core).
#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "world/contracts.h"
#include "world/gate_state.h"
#include "world/trade.h"
#include "world/types.h"

namespace wx::net {

constexpr uint16_t kFrameMagic = 0x5758;  // "WX"
// Version 2: the Welcome carries the world's clock, and a player near a planet is placed in that
// planet's own turning frame. Version 3: the gates lit, the resources taken, the names of the worlds
// in the directory and the table of the discoverers.
// Version 4: a player on foot tells where the ship he left stands.
// Version 5: a player tells the design of his ship, so that the others see it as he does.
// Version 6: and how far each of its legs stretches, so that its feet stand on a slope there too.
// Version 7: each parcel carries its architectural outpost style, which its owner can change live.
// Version 8: shared planet/outpost commodity markets, with live trade updates across peers.
// Version 9: Explorer Rank sync, Co-op Waypoint Beacons, Online Players Roster,
// co-op relay reignition bonuses, and visitor-open outpost landing pads.
// Version 10: ship hull livery sync in PlayerState so peers see each other's chosen livery live.
// Version 11: parcel access policy (Private/Visitors/OpenBuild) & server-side outpost yield collection.
// Version 12: Squads/Guilds (SquadAction/SquadUpdate, Squad parcel policy, squad tags) & Galactic Community Events (CommunityEventSync).
// Version 13: Server-authoritative player wallets & economy validation (WalletSync).
// Version 14: a pilot keeps his identity from one connection to the next (HelloMsg::token), the server keeps
// his whole account (upgrades, rare resources, contract, trade links in WalletSync), and what he buys,
// earns, mines or crafts goes through it (AccountAction).
// v15: everything goes through an encrypted connection (net/tls.h), and a pilot may have an account on
// the server, a login and a password, to be found again from another machine (AccountSign).
constexpr uint16_t kProtoVersion = 15;
// The legs of a ship travel as one byte each: from kLegShortestM up, in steps of kLegStepM.
constexpr double kLegShortestM = -0.25, kLegStepM = 0.005;
constexpr uint32_t kMaxFrameBytes = 1024u * 1024u;
constexpr size_t kFrameHeaderBytes = 8;

enum class MsgType : uint16_t {
    Hello = 1,
    Welcome = 2,
    PlayerState = 10,
    PlayerLeft = 11,
    ChatSend = 20,
    ChatRecv = 21,
    SubscribePlanet = 30,
    PlanetSnapshot = 31,
    ClaimPlanet = 32,
    ClaimParcel = 33,
    PlaceStructure = 34,
    RemoveStructure = 35,
    DeltaBroadcast = 36,
    ActionResult = 37,
    SetParcelStyle = 38,
    DirectoryRequest = 40,
    DirectoryResponse = 41,
    PublishScan = 42,     // client -> server: a world a probe locked at 100 %, for the public directory
    GateEvent = 50,       // client -> server: what the gate it dials is doing
    GateIncoming = 51,    // server -> clients in the dialled system: the same, to show it there
    WorldUpdate = 60,     // server -> clients: gates someone set cores in, and resources taken
    InstallCore = 61,     // client -> server: an energy core set in a dormant gate
    TakeResource = 62,    // client -> server: a core picked up, or a deposit emptied
    LeaderboardRequest = 63,
    LeaderboardResponse = 64,
    MarketQuery = 70,          // client -> server: fetch shared market snapshot for a planet
    MarketSnapshot = 71,       // server -> client: full shared commodity stock & price multipliers
    MarketTrade = 72,          // client -> server: execute a buy/sell trade on a planet's shared market
    MarketUpdate = 73,         // server -> peers on planet: live commodity stock & price multiplier delta
    CoopBeacon = 80,           // bidirectional: client -> server -> all clients co-op waypoint beacon
    OnlineRosterRequest = 81,  // client -> server: fetch list of currently connected pilots
    OnlineRosterResponse = 82, // server -> client: list of currently connected pilots
    RelayCoopBonus = 85,       // server -> system peers: co-op bonus when a Dawn Relay is reignited with 2+ players
    VisitorRefuel = 86,        // client -> server: player refueled at another player's outpost LandingPad
    VisitorTip = 87,           // server -> outpost owner: tip earned when a visitor refuels at their LandingPad
    SetParcelPolicy = 88,      // client -> server: change parcel access policy (owner-only)
    CollectOutpostYield = 89,  // client -> server: collect authoritative passive yield from owned outpost
    OutpostYieldResult = 90,   // server -> client: authoritative outpost yield collection result
    SquadAction = 92,          // client -> server: create/join/leave/query explorer squad
    SquadUpdate = 93,          // server -> client: squad membership state & action response
    CommunityEventSync = 95,   // server -> clients: current Galactic Community Event state & completion sync
    WalletSync = 96,           // server -> client: all that the server keeps of the pilot's account
    AccountAction = 97,        // client -> server: a purchase, a reward, ore mined, something crafted; answered by ActionResult
    AccountSign = 98,          // client -> server: the login and password of the pilot; answered by ActionResult
};

enum class FrameStatus : uint8_t { Ok, NeedMoreData, Invalid };

struct HelloMsg {
    uint16_t version = kProtoVersion;
    std::string playerName;
    uint8_t avatarVariant = 0;
    uint8_t explorerRank = 0;
    // The secret by which this server knows the pilot again (game/server_identity.h). It is for the
    // server alone. Empty or malformed: a guest, whose account nobody can come back to.
    std::string token;
};
constexpr size_t kTokenMin = 32, kTokenMax = 64;
bool isValidToken(const std::string& token);     // hexadecimal digits, as many as that

struct WelcomeMsg {
    PlayerId playerId = 0;
    uint64_t seed = kOfficialSeed;
    PlanetKey hubPlanet;
    uint64_t serverTimeMs = 0;
    double worldClock = 0;     // the world's clock at that moment, in game seconds: it turns the planets (galaxy/spin.h)
    std::string login{};        // of the pilot's account on this server; empty: he has none
};

// The account of a pilot: a login and a password by which he is found again from any machine. Without
// one he is known by the secret of this machine alone (HelloMsg::token), and lost with it.
enum class SignOp : uint8_t {
    Create = 0,            // gives the pilot who is playing that login and password
    SignIn = 1,            // from the next connection on, this machine is the pilot of that login
    ChangePassword = 2,    // the other machines have to sign in again
    SignOut = 3,           // from the next connection on, this machine is a new pilot
};
struct AccountSignMsg {
    uint32_t requestId = 0;
    SignOp op = SignOp::Create;
    std::string login;            // Create, SignIn
    std::string password;         // Create, SignIn; ChangePassword: the one he has
    std::string newPassword;      // ChangePassword
    bool leavePilot = false;      // SignIn: even if the pilot who is playing has no account and would be lost
};
// The ActionResult to a SignIn refused because the pilot who is playing would be lost: its createdId.
constexpr uint64_t kPilotWouldBeLost = 1;
constexpr size_t kLoginMin = 3, kLoginMax = 24, kPasswordMin = 8, kPasswordMax = 128;
// The login as it is kept: in small letters. Empty when it is not one (letters without accents, digits, - and _).
std::string accountLogin(const std::string& typed);
// Why this cannot be the password of that login; empty when it can.
std::string passwordProblem(const std::string& password, const std::string& login);

struct PlayerLeftMsg {
    PlayerId playerId = 0;
};

struct ChatSendMsg {
    bool global = false;
    ZoneKey zone;
    std::string text;
};

// A gate dialling another: each lock that closes, the opening, the closing. The far gate shows the
// same locks and the same surface, so that someone standing there sees the call come in.
enum class GateEventKind : uint8_t { Lock = 0, Open = 1, Close = 2 };
struct GateEventMsg {
    PlanetKey from;       // the world of the gate that dials
    PlanetKey to;         // the world of the gate dialled
    GateEventKind kind = GateEventKind::Lock;
    uint8_t locks = 0;    // locks closed so far, 1 to 7
};

struct SubscribePlanetMsg {
    PlanetKey planet;
};

struct PlanetSnapshotMsg {
    PlanetKey planet;
    bool hasDiscovery = false;
    DiscoveryRecord discovery;
    std::vector<ParcelRecord> parcels;
    std::vector<StructureRecord> structures;
};

struct ClaimPlanetMsg {
    uint32_t requestId = 0;
    PlanetKey planet;
    std::string customName;
};

struct ClaimParcelMsg {
    uint32_t requestId = 0;
    PlanetKey planet;
    std::string title;
    dvec3 anchorDir{0, 0, 1};
    double anchorHeightKm = 0.0;
    float radiusM = kDefaultParcelRadiusM;
    uint32_t flags = kParcelPublicVisit;
    uint8_t style = 0;
};

struct SetParcelStyleMsg {
    uint32_t requestId = 0;
    PlanetKey planet;
    ParcelId parcelId = 0;
    uint8_t style = 0;
};

struct PlaceStructureMsg {
    uint32_t requestId = 0;
    PlanetKey planet;
    StructureRecord structure;
};

struct RemoveStructureMsg {
    uint32_t requestId = 0;
    PlanetKey planet;
    StructureId structureId = 0;
};

enum class DeltaKind : uint8_t {
    DiscoveryAdded = 1,
    ParcelAdded = 2,
    StructureAdded = 3,
    StructureRemoved = 4,
    ParcelStyleUpdated = 5,
    ParcelPolicyUpdated = 6,
};

struct DeltaBroadcastMsg {
    PlanetKey planet;
    DeltaKind kind = DeltaKind::StructureAdded;
    DiscoveryRecord discovery;
    ParcelRecord parcel;
    StructureRecord structure;
    StructureId removedStructureId = 0;
    ParcelId styledParcelId = 0;
    uint8_t parcelStyle = 0;
    ParcelId policyParcelId = 0;
    uint8_t parcelAccessPolicy = uint8_t(ParcelAccessPolicy::Visitors);
};

struct ActionResultMsg {
    uint32_t requestId = 0;
    ActionError error = ActionError::Ok;
    uint64_t createdId = 0;
    std::string message;
};

struct DirectoryRequestMsg {
    uint32_t maxEntries = 32;
};

struct DirectoryResponseMsg {
    std::vector<BeaconRecord> entries;
};

// The server checks that the world gives a signature and names the entry itself (what it is and
// its name), so that a client cannot list what does not exist. The first to publish a world keeps it.
struct PublishScanMsg {
    uint32_t requestId = 0;
    PlanetKey planet;
};

// What travellers have changed (world/gate_state.h): after the Welcome all the server keeps, in as many
// messages as it takes, then each change as it happens, to everyone. An entry replaces the one the
// client had of the same gate or resource.
struct WorldUpdateMsg {
    std::vector<GateRecord> gates;
    std::vector<TakenRecord> taken;
};
constexpr size_t kWorldUpdateRecords = 1000;   // of each kind in one message, about 150 KB at most

// Both are answered by an ActionResult, which comes after the WorldUpdate of what they changed.
struct InstallCoreMsg {
    uint32_t requestId = 0;
    PlanetKey gate;
};

struct TakeResourceMsg {
    uint32_t requestId = 0;
    PlanetKey planet;
    uint32_t resource = 0;     // ResourceNode::id
};

struct LeaderboardRequestMsg {
    uint32_t maxEntries = 32;
};

struct LeaderboardResponseMsg {
    std::vector<DiscovererRecord> rows;    // the first one first
};

struct MarketItemWire {
    uint8_t commodityId = 0;   // Commodity enum value (0..kCommodityCount-1)
    int32_t stock = 0;
    int32_t targetStock = 0;
    double priceFactor = 1.0;  // dynamic supply/demand multiplier in [kMinPriceFactor, kMaxPriceFactor]
};

struct MarketQueryMsg {
    PlanetKey planet;
};

struct MarketSnapshotMsg {
    PlanetKey planet;
    uint8_t profile = uint8_t(MarketProfile::PlayerOutpost);
    int32_t outpostModules = 0;
    std::string marketName;
    uint64_t updatedAt = 0;    // unix seconds
    std::vector<MarketItemWire> items;
};

struct MarketTradeMsg {
    uint32_t requestId = 0;
    PlanetKey planet;
    uint8_t commodityId = 0;   // Commodity enum value (0..kCommodityCount-1)
    int32_t quantity = 0;      // positive quantity to buy or sell
    bool isBuy = true;         // true = buy from market, false = sell to market
};

struct MarketUpdateMsg {
    PlanetKey planet;
    uint8_t commodityId = 0;
    int32_t stock = 0;
    int32_t targetStock = 0;
    double priceFactor = 1.0;
    uint64_t updatedAt = 0;    // unix seconds
    std::string traderName;
};

enum class CoopBeaconKind : uint8_t {
    Rally = 0,
    DormantRelay = 1,
    RichSite = 2,
};
constexpr uint8_t kCoopBeaconKindCount = 3;
constexpr uint32_t kDefaultCoopBeaconTtlSec = 120;
constexpr uint32_t kMaxCoopBeaconTtlSec = 600;

struct CoopBeaconMsg {
    PlayerId senderId = 0;
    std::string senderName;
    uint8_t senderRank = 0;
    uint8_t kind = 0;          // 0 = Rally, 1 = DormantRelay, 2 = RichSite
    ZoneKey zone;
    PlanetKey planet;
    dvec3 posLocal;
    std::string label;
    uint32_t ttlSeconds = kDefaultCoopBeaconTtlSec;
};

struct OnlinePlayerEntry {
    PlayerId playerId = 0;
    std::string playerName;
    uint8_t explorerRank = 0;
    ZoneKey zone;
    PlanetKey planet;
    bool onFoot = false;
    std::string squadTag = {};
};

struct OnlineRosterRequestMsg {
    uint32_t maxEntries = 64;
};

struct OnlineRosterResponseMsg {
    std::vector<OnlinePlayerEntry> players;
};

struct RelayCoopBonusMsg {
    PlanetKey planet;
    PlayerId activatorId = 0;
    std::string activatorName;
    uint8_t participants = 0;
    int64_t bonusCredits = 0;
    int32_t bonusXp = 0;
};

struct VisitorRefuelMsg {
    PlanetKey planet;
    uint64_t parcelId = 0;
    PlayerId ownerId = 0;
};

struct VisitorTipMsg {
    PlanetKey planet;
    uint64_t parcelId = 0;
    std::string visitorName;
    int64_t tipCredits = 0;
};

struct SetParcelPolicyMsg {
    uint32_t requestId = 0;
    PlanetKey planet;
    uint64_t parcelId = 0;
    uint8_t accessPolicy = uint8_t(ParcelAccessPolicy::Visitors);
};

struct CollectOutpostYieldMsg {
    uint32_t requestId = 0;
    PlanetKey planet;
    uint64_t parcelId = 0;
};

struct OutpostYieldResultMsg {
    uint32_t requestId = 0;
    bool ok = false;
    uint64_t parcelId = 0;
    int64_t creditsAwarded = 0;
    double materialsAwarded = 0.0;
    std::string reason;
};

enum class SquadOp : uint8_t {
    Create = 0,
    Join = 1,
    Leave = 2,
    Info = 3,
};
inline constexpr uint8_t kSquadOpCount = 4;

struct SquadActionMsg {
    uint32_t requestId = 0;
    uint8_t op = uint8_t(SquadOp::Info);
    std::string tag;
    std::string name;
};

struct SquadUpdateMsg {
    uint32_t requestId = 0;
    bool ok = false;
    uint64_t squadId = 0;
    std::string tag;
    std::string name;
    std::vector<std::string> members;
    std::string message;
};

struct CommunityEventSyncMsg {
    uint32_t cycleId = 1;
    uint8_t kind = 0;
    uint32_t progress = 0;
    uint32_t target = 5;
    int64_t rewardCredits = 500;
    int32_t rewardXp = 250;
    bool justCompleted = false;
    std::string title;
};

struct WalletSyncMsg {
    int64_t credits = 0;
    double materials = 0.0;
    std::array<int32_t, 8> cargo{};
    std::array<int32_t, 4> rare{};            // by RareResource
    int32_t cores = 0;                        // energy cores
    ShipUpgrades upgrades;
    std::optional<Contract> contract;         // the one being delivered
    std::vector<PlanetKey> tradeLinks;        // worlds with a paid automated trade link
};
constexpr size_t kMaxTradeLinks = 256;

// What a pilot asks of his account. The server knows the prices and the rewards and works them out
// itself: the message only says what is done, and where (`planet`).
enum class AccountActionKind : uint8_t {
    BuyMaterials = 1,
    BuyCore = 2,
    BuyUpgrade = 3,          // a: which (upgradeSlot), b: 1 when bought on his own landing pad
    AcceptContract = 4,      // b: Contract::id, among those offered on that world
    DeliverContract = 5,
    FundTradeLink = 6,
    MineDeposit = 7,         // a: ResourceNode::id, units: what went into the hold
    Craft = 8,               // a: BlueprintId
    ClaimMilestone = 20,     // a: MilestoneId            these five are paid once to each pilot
    ClaimCodex = 21,         // a: CodexEntryKind, b: the entry
    ClaimLore = 22,          // a: the tablet
    ClaimWormhole = 23,      // b: OrbitalWormhole::pairId, in the system of `planet`
    ClaimEarth = 24,
};
// The answer to MineDeposit says in ActionResult::createdId what is left of the deposit, in units times this.
constexpr double kLeftScale = 1000.0;
struct AccountActionMsg {
    uint32_t requestId = 0;
    AccountActionKind kind = AccountActionKind::BuyMaterials;
    PlanetKey planet;
    uint32_t a = 0;
    uint64_t b = 0;
    double units = 0.0;
};

// Frame codec: 8-byte header [magic:u16][type:u16][len:u32] + payload.
std::vector<uint8_t> encodeFrame(MsgType type, const std::vector<uint8_t>& payload);
void encodeFrameInto(MsgType type, const uint8_t* payload, size_t payloadLen, std::vector<uint8_t>& out);
FrameStatus tryDecodeFrame(const uint8_t* data, size_t len, MsgType& outType, std::vector<uint8_t>& outPayload, size_t& consumed);

// Message encoders and decoders (return false if malformed or out-of-bounds).
std::vector<uint8_t> encodeHello(const HelloMsg& m);
bool decodeHello(const uint8_t* data, size_t len, HelloMsg& out);

std::vector<uint8_t> encodeWelcome(const WelcomeMsg& m);
bool decodeWelcome(const uint8_t* data, size_t len, WelcomeMsg& out);

std::vector<uint8_t> encodePlayerState(const RemotePlayerState& m);
void encodePlayerStateInto(const RemotePlayerState& m, std::vector<uint8_t>& out);
bool decodePlayerState(const uint8_t* data, size_t len, RemotePlayerState& out);

std::vector<uint8_t> encodePlayerLeft(const PlayerLeftMsg& m);
bool decodePlayerLeft(const uint8_t* data, size_t len, PlayerLeftMsg& out);

std::vector<uint8_t> encodeChatSend(const ChatSendMsg& m);
bool decodeChatSend(const uint8_t* data, size_t len, ChatSendMsg& out);

std::vector<uint8_t> encodeChatRecv(const ChatMessage& m);
bool decodeChatRecv(const uint8_t* data, size_t len, ChatMessage& out);

std::vector<uint8_t> encodeGateEvent(const GateEventMsg& m);
bool decodeGateEvent(const uint8_t* data, size_t len, GateEventMsg& out);

std::vector<uint8_t> encodeSubscribePlanet(const SubscribePlanetMsg& m);
bool decodeSubscribePlanet(const uint8_t* data, size_t len, SubscribePlanetMsg& out);

std::vector<uint8_t> encodePlanetSnapshot(const PlanetSnapshotMsg& m);
bool decodePlanetSnapshot(const uint8_t* data, size_t len, PlanetSnapshotMsg& out);

std::vector<uint8_t> encodeClaimPlanet(const ClaimPlanetMsg& m);
bool decodeClaimPlanet(const uint8_t* data, size_t len, ClaimPlanetMsg& out);

std::vector<uint8_t> encodeClaimParcel(const ClaimParcelMsg& m);
bool decodeClaimParcel(const uint8_t* data, size_t len, ClaimParcelMsg& out);

std::vector<uint8_t> encodeSetParcelStyle(const SetParcelStyleMsg& m);
bool decodeSetParcelStyle(const uint8_t* data, size_t len, SetParcelStyleMsg& out);

std::vector<uint8_t> encodePlaceStructure(const PlaceStructureMsg& m);
bool decodePlaceStructure(const uint8_t* data, size_t len, PlaceStructureMsg& out);

std::vector<uint8_t> encodeRemoveStructure(const RemoveStructureMsg& m);
bool decodeRemoveStructure(const uint8_t* data, size_t len, RemoveStructureMsg& out);

std::vector<uint8_t> encodeDeltaBroadcast(const DeltaBroadcastMsg& m);
bool decodeDeltaBroadcast(const uint8_t* data, size_t len, DeltaBroadcastMsg& out);

std::vector<uint8_t> encodeActionResult(const ActionResultMsg& m);
bool decodeActionResult(const uint8_t* data, size_t len, ActionResultMsg& out);

std::vector<uint8_t> encodeDirectoryRequest(const DirectoryRequestMsg& m);
bool decodeDirectoryRequest(const uint8_t* data, size_t len, DirectoryRequestMsg& out);

std::vector<uint8_t> encodeDirectoryResponse(const DirectoryResponseMsg& m);
bool decodeDirectoryResponse(const uint8_t* data, size_t len, DirectoryResponseMsg& out);

std::vector<uint8_t> encodePublishScan(const PublishScanMsg& m);
bool decodePublishScan(const uint8_t* data, size_t len, PublishScanMsg& out);

std::vector<uint8_t> encodeWorldUpdate(const WorldUpdateMsg& m);
bool decodeWorldUpdate(const uint8_t* data, size_t len, WorldUpdateMsg& out);

std::vector<uint8_t> encodeInstallCore(const InstallCoreMsg& m);
bool decodeInstallCore(const uint8_t* data, size_t len, InstallCoreMsg& out);

std::vector<uint8_t> encodeTakeResource(const TakeResourceMsg& m);
bool decodeTakeResource(const uint8_t* data, size_t len, TakeResourceMsg& out);

std::vector<uint8_t> encodeLeaderboardRequest(const LeaderboardRequestMsg& m);
bool decodeLeaderboardRequest(const uint8_t* data, size_t len, LeaderboardRequestMsg& out);

std::vector<uint8_t> encodeLeaderboardResponse(const LeaderboardResponseMsg& m);
bool decodeLeaderboardResponse(const uint8_t* data, size_t len, LeaderboardResponseMsg& out);

std::vector<uint8_t> encodeMarketQuery(const MarketQueryMsg& m);
bool decodeMarketQuery(const uint8_t* data, size_t len, MarketQueryMsg& out);

std::vector<uint8_t> encodeMarketSnapshot(const MarketSnapshotMsg& m);
bool decodeMarketSnapshot(const uint8_t* data, size_t len, MarketSnapshotMsg& out);

std::vector<uint8_t> encodeMarketTrade(const MarketTradeMsg& m);
bool decodeMarketTrade(const uint8_t* data, size_t len, MarketTradeMsg& out);

std::vector<uint8_t> encodeMarketUpdate(const MarketUpdateMsg& m);
bool decodeMarketUpdate(const uint8_t* data, size_t len, MarketUpdateMsg& out);

std::vector<uint8_t> encodeCoopBeacon(const CoopBeaconMsg& m);
bool decodeCoopBeacon(const uint8_t* data, size_t len, CoopBeaconMsg& out);

std::vector<uint8_t> encodeOnlineRosterRequest(const OnlineRosterRequestMsg& m);
bool decodeOnlineRosterRequest(const uint8_t* data, size_t len, OnlineRosterRequestMsg& out);

std::vector<uint8_t> encodeOnlineRosterResponse(const OnlineRosterResponseMsg& m);
bool decodeOnlineRosterResponse(const uint8_t* data, size_t len, OnlineRosterResponseMsg& out);

std::vector<uint8_t> encodeRelayCoopBonus(const RelayCoopBonusMsg& m);
bool decodeRelayCoopBonus(const uint8_t* data, size_t len, RelayCoopBonusMsg& out);

std::vector<uint8_t> encodeVisitorRefuel(const VisitorRefuelMsg& m);
bool decodeVisitorRefuel(const uint8_t* data, size_t len, VisitorRefuelMsg& out);

std::vector<uint8_t> encodeVisitorTip(const VisitorTipMsg& m);
bool decodeVisitorTip(const uint8_t* data, size_t len, VisitorTipMsg& out);

std::vector<uint8_t> encodeSetParcelPolicy(const SetParcelPolicyMsg& m);
bool decodeSetParcelPolicy(const uint8_t* data, size_t len, SetParcelPolicyMsg& out);

std::vector<uint8_t> encodeCollectOutpostYield(const CollectOutpostYieldMsg& m);
bool decodeCollectOutpostYield(const uint8_t* data, size_t len, CollectOutpostYieldMsg& out);

std::vector<uint8_t> encodeOutpostYieldResult(const OutpostYieldResultMsg& m);
bool decodeOutpostYieldResult(const uint8_t* data, size_t len, OutpostYieldResultMsg& out);

std::vector<uint8_t> encodeSquadAction(const SquadActionMsg& m);
bool decodeSquadAction(const uint8_t* data, size_t len, SquadActionMsg& out);

std::vector<uint8_t> encodeSquadUpdate(const SquadUpdateMsg& m);
bool decodeSquadUpdate(const uint8_t* data, size_t len, SquadUpdateMsg& out);

std::vector<uint8_t> encodeCommunityEventSync(const CommunityEventSyncMsg& m);
bool decodeCommunityEventSync(const uint8_t* data, size_t len, CommunityEventSyncMsg& out);

std::vector<uint8_t> encodeWalletSync(const WalletSyncMsg& m);
bool decodeWalletSync(const uint8_t* data, size_t len, WalletSyncMsg& out);

std::vector<uint8_t> encodeAccountSign(const AccountSignMsg& m);
bool decodeAccountSign(const uint8_t* data, size_t len, AccountSignMsg& out);
std::vector<uint8_t> encodeAccountAction(const AccountActionMsg& m);
bool decodeAccountAction(const uint8_t* data, size_t len, AccountActionMsg& out);

// A contract by itself: how the server keeps it in its database.
std::vector<uint8_t> encodeContract(const Contract& c);
bool decodeContract(const uint8_t* data, size_t len, Contract& out);

}  // namespace wx::net
