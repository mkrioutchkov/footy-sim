#pragma once
#include <string>
#include <string_view>
#include <vector>
#include <optional>
#include <array>
#include <cstdint>

// ── Enums ──

enum class Team : uint8_t { Home = 0, Away = 1 };
enum class Role : uint8_t { GK = 0, CB, FB, CM, WM, CF };
enum class ActionType : uint8_t { Pass, Shoot, Dribble, Tackle, Mark, Chase, Position, Hold };
enum class ActionPurpose : uint8_t { Keep=0, Build, Cross, Cutback, Through, Clear, Switch, Space, Offer, Cover, KeeperBackpass, RecoverLoose, RecoverOwnTouch, MeetIncoming, Receive, CounterOutlet, RestForward, Observe, RunAhead, InsideRun, HoldWidth, Overlap, CrossLane, EmergCloseDown, LocalCloseDown, Task, ComeShort, Pocket };

// ── Defensive task role (was string) ──
enum class DefensiveTask : uint8_t {
    None = 0, PrimaryPress, SecondaryPress, ShotLane, Cover,
    CrossLane, LaneBlock, BoxGuard, FarPostGuard, NearPostGuard,
    CutbackGuard, DefensiveLine, WideCover, MidfieldScreen, BoxScreen,
    SupportOutlet, AdvanceMidfield, RunAhead, InsideRun, HoldWidth,
    Overlap, RestDefence, CloseDown, LocalCloseDown, EmergencyCloseDown
};

// ── Set piece type (was string) ──
enum class SetPiece : uint8_t { None = 0, Corner, Penalty, FreeKick, ThrowIn, GoalKick };

// How a goal was scored — replaces the old stringly-typed lastGoal.source. Maps to
// the per-source goal counters in StatsCollector::recordGoal (internal only; never
// emitted as a string, so the switch there is the single source of truth).
enum class GoalSource : uint8_t {
    None = 0, Shot, Penalty, ShotDeflection, DirectCross, DirectDelivery,
    TackleDeflection, GoalkeeperParry, KnockAhead, ShotStateLost, LostShot,
    OwnPass, UnknownLoose, LooseUnclassified
};

// How the ball came loose — replaces the stringly-typed lastLooseOrigin. Drives the
// shot/save/block/header collection logic (e.g. a live shot vs a settled ball).
// Internal only (never emitted as a string).
enum class LooseOrigin : uint8_t {
    None = 0, Shot, ShotBlock, TackleDeflection, KnockAhead,
    HeaderClearance, HeaderLayoff, Woodwork,
    GoalkeeperCatch, GoalkeeperClaim, GoalkeeperParry, GoalkeeperPunch
};

enum class QualityFlag : uint8_t {
    Unknown = 0,
    WhyNoShoot,
    QuestionableBackpass,
    ClearPathShoot,
    ClearPathDrive,
    TimeWastingDribble,
    BackwardDribble,
    WhyPlayerRunningDirection,
    StationaryHold500ms,
    GhostHeader,
    BlindPass,
    SuicidePass,   // own-third lateral/backward ball cut by an already-closing lane defender within 800ms
    OwnCornerConcession,
    OffBallOverspeed,   // a player's actual per-tick displacement exceeded any designed motion (teleport-grade blip)
    EarlyKickoffGiveaway,   // a pass released within 5s of a kickoff, cut out by the opponent (seed 437 0:03)
    CarriedBallOverspeed,   // the glued/carried ball stepped faster than the carrier + firm-touch allowance (seed 437 0:59 orbit-teleport)
    BallTeleport,   // a loose ball's one-tick position jumped beyond any legal flight (seed 629 0:48 save-punch snap)
    CarrierOverspeed,   // a ball carrier's BODY stepped faster than the ramped dash peak (~104px/s) — the flat-120 burst artifact (round-23 arena 0:05)
    GiftedPass,   // an unforced ball cut by an opponent already standing in the release lane while the passer had space (round-23 "retard pass" outcome flag)
    OffsideBallRelocation,   // an offside award moved the ball >40px to the flagged player's feet — the ball had NOT arrived when the flag went up (round-30)
    PhantomDeflection,   // a loose ball turned with nobody near it, or moved further than its speed carries it (round-60, a save that threw it 3m)
    ReceiverBacksOff,    // the man a pass was meant for was moving away from the passer as he took it (round-60)
    PassIntoPresser,     // cut out within 700ms by the man already pressing the passer, in the lane at release (round-60)
    QuickTurnover,       // the ball won and lost again inside 3s of open play (round-60)
    TwoManRally,         // the same two men swapped the ball a fourth time running (round-61)
    ForwardLeftOffside,  // a forward stood beyond the last defender while the other side kept the ball in his half (round-62)
    KickoffMisdirected,  // the kick-off was taken by a team-mate it was not meant for (round-62)
    StaticCorner         // a corner swung in with fewer than three men on the move (round-62)
};

inline constexpr std::string_view to_string(Team t) { return t == Team::Home ? "home" : "away"; }
inline constexpr std::string_view to_string(Role r) {
    switch (r) {
        case Role::GK: return "GK"; case Role::CB: return "CB"; case Role::FB: return "FB";
        case Role::CM: return "CM"; case Role::WM: return "WM"; case Role::CF: return "CF";
    }
    return "CM";
}
inline constexpr std::string_view to_string(ActionType a) {
    switch (a) {
        case ActionType::Pass: return "pass"; case ActionType::Shoot: return "shoot";
        case ActionType::Dribble: return "dribble"; case ActionType::Tackle: return "tackle";
        case ActionType::Mark: return "mark"; case ActionType::Chase: return "chase";
        case ActionType::Position: return "position"; case ActionType::Hold: return "hold";
    }
    return "hold";
}
inline constexpr std::string_view to_string(ActionPurpose p) {
    switch (p) {
        case ActionPurpose::Keep: return "keep"; case ActionPurpose::Build: return "build";
        case ActionPurpose::Cross: return "cross"; case ActionPurpose::Cutback: return "cutback";
        case ActionPurpose::Through: return "through"; case ActionPurpose::Clear: return "clear";
        case ActionPurpose::Switch: return "switch"; case ActionPurpose::Space: return "space";
        case ActionPurpose::Offer: return "offer"; case ActionPurpose::ComeShort: return "come_short"; case ActionPurpose::Pocket: return "pocket"; case ActionPurpose::Cover: return "cover";
        case ActionPurpose::KeeperBackpass: return "keeper_backpass";
        case ActionPurpose::RecoverLoose: return "recover_loose_ball";
        case ActionPurpose::RecoverOwnTouch: return "recover_own_touch";
        case ActionPurpose::MeetIncoming: return "meet_incoming_ball";
        case ActionPurpose::Receive: return "receive_ball";
        case ActionPurpose::CounterOutlet: return "counter_outlet";
        case ActionPurpose::RestForward: return "rest_forward";
        case ActionPurpose::Observe: return "observe";
        case ActionPurpose::RunAhead: return "run_ahead";
        case ActionPurpose::InsideRun: return "inside_run";
        case ActionPurpose::HoldWidth: return "hold_width";
        case ActionPurpose::Overlap: return "overlap";
        case ActionPurpose::CrossLane: return "cross_lane";
        case ActionPurpose::EmergCloseDown: return "emergency_close_down";
        case ActionPurpose::LocalCloseDown: return "local_close_down";
        case ActionPurpose::Task: return "task";
    }
    return "keep";
}
inline constexpr std::string_view to_string(DefensiveTask dt) {
    switch (dt) {
        case DefensiveTask::None: return "none";
        case DefensiveTask::PrimaryPress: return "primary_press";
        case DefensiveTask::SecondaryPress: return "secondary_press";
        case DefensiveTask::ShotLane: return "shot_lane";
        case DefensiveTask::Cover: return "cover";
        case DefensiveTask::CrossLane: return "cross_lane";
        case DefensiveTask::LaneBlock: return "lane_block";
        case DefensiveTask::BoxGuard: return "box_guard";
        case DefensiveTask::FarPostGuard: return "far_post_guard";
        case DefensiveTask::NearPostGuard: return "near_post_guard";
        case DefensiveTask::CutbackGuard: return "cutback_guard";
        case DefensiveTask::DefensiveLine: return "defensive_line";
        case DefensiveTask::WideCover: return "wide_cover";
        case DefensiveTask::MidfieldScreen: return "midfield_screen";
        case DefensiveTask::BoxScreen: return "box_screen";
        case DefensiveTask::SupportOutlet: return "support_outlet";
        case DefensiveTask::AdvanceMidfield: return "advance_midfield";
        case DefensiveTask::RunAhead: return "run_ahead";
        case DefensiveTask::InsideRun: return "inside_run";
        case DefensiveTask::HoldWidth: return "hold_width";
        case DefensiveTask::Overlap: return "overlap";
        case DefensiveTask::RestDefence: return "rest_defence";
        case DefensiveTask::CloseDown: return "close_down";
        case DefensiveTask::LocalCloseDown: return "local_close_down";
        case DefensiveTask::EmergencyCloseDown: return "emergency_close_down";
    }
    return "none";
}
inline constexpr std::string_view to_string(SetPiece sp) {
    switch (sp) {
        case SetPiece::None: return "none";
        case SetPiece::Corner: return "corner";
        case SetPiece::Penalty: return "penalty";
        case SetPiece::FreeKick: return "free_kick";
        case SetPiece::ThrowIn: return "throw_in";
        case SetPiece::GoalKick: return "goal_kick";
    }
    return "none";
}
inline constexpr std::string_view to_string(QualityFlag flag) {
    switch (flag) {
        case QualityFlag::WhyNoShoot: return "why_no_shoot";
        case QualityFlag::QuestionableBackpass: return "questionable_backpass";
        case QualityFlag::ClearPathShoot: return "clear_path_shoot";
        case QualityFlag::ClearPathDrive: return "clear_path_drive";
        case QualityFlag::TimeWastingDribble: return "time_wasting_dribble";
        case QualityFlag::BackwardDribble: return "backward_dribble";
        case QualityFlag::WhyPlayerRunningDirection: return "why_player_running_direction";
        case QualityFlag::StationaryHold500ms: return "stationary_hold_500ms";
        case QualityFlag::OffBallOverspeed: return "off_ball_overspeed";
        case QualityFlag::EarlyKickoffGiveaway: return "pass_giveaway_first_5s";
        case QualityFlag::CarriedBallOverspeed: return "carried_ball_overspeed";
        case QualityFlag::BallTeleport: return "ball_teleport";
        case QualityFlag::CarrierOverspeed: return "carrier_overspeed";
        case QualityFlag::GiftedPass: return "gifted_pass";
        case QualityFlag::OffsideBallRelocation: return "offside_ball_relocation";
        case QualityFlag::Unknown: return "unknown";
    }
    return "unknown";
}
inline constexpr int teamIndex(Team t) { return static_cast<int>(t); }

DefensiveTask defensiveTaskFromStr(std::string_view s);
SetPiece setPieceFromStr(std::string_view s);
QualityFlag qualityFlagFromStr(std::string_view s);
Team teamFromStr(std::string_view s);
Role roleFromStr(std::string_view s);
int teamIndex(const std::string& team);

// ── Data structs ──

struct PlayerAttributes {
    double speed       = 50.0;
    double passing     = 50.0;
    double creativity  = 50.0;
    double shooting    = 50.0;
    double tackling    = 50.0;
    double positioning = 50.0;
    double stamina     = 95.0;
    double handling    = 50.0;   // keeper catching/holding ability (defaults to positioning if unset)
    double height      = 50.0;   // aerial dominance — headers/duels (defaults to positioning if unset)
};

struct Player {
    int id;
    std::string name;
    Team  team = Team::Home;
    Role  role = Role::CM;
    double x, y;
    double vx = 0, vy = 0;
    double targetX, targetY;
    double homeX, homeY;
    double stamina = 100.0;
    PlayerAttributes attrs;
    double facing      = 0.0;
    double tackleAnim  = 0.0;
    double headingAnim = 0.0;
    double diveAnim    = 0.0;   // keeper diving-save stretch (ms, render-only; set on dive/save, decays)
    // Round-31: `crossCollected` and `firstTouchFinish` used to live here as decaying
    // markers. Both were set and cleared inside the SAME shootBall() call, so nothing
    // could ever observe them — and `crossCollected` doubled as shootBall's header
    // marker. They are shootBall parameters now (see the tombstone there).
    // throughCollected is genuinely stateful: it is stamped on a through-ball
    // collector who does NOT shoot immediately, and read on later ticks.
    double throughCollected = 0.0;
    bool   wall = false;           // in the defensive FK wall this tick (render-hint; reset each tick, set in setPiecePositioning)
    int    dribbleType = 0;
    // Knock from a hard foul: decays over time, scales down max speed while
    // it lasts. A player carrying a real injury is a substitution candidate.
    double injurySeverity = 0.0;
    // Round-30: LATCHED knock marker. injurySeverity decays at 1/90 per second,
    // so the substitution test that read it directly had ~11s to notice a 0.30
    // knock and never did. Set with the injury, cleared only by the swap.
    bool needsReplacement = false;
    // Morale shading: deviation from neutral in [-1,1] (+ lifts effort/pace, - saps
    // it), decaying toward 0 over the match. Default 0 = NO effect (golden-safe).
    // Seeded from the spec (pre-match morale) / nudged by motivational shouts later —
    // small, deterministic, no rng in the apply (mirrors injurySeverity).
    double moraleBoost = 0.0;
    // Sent off (second yellow / straight red): the slot stays in the fixed-22
    // array (every pointer/lookup depends on that) but the player is parked
    // off the pitch and excluded from play — the team is genuinely a man down.
    bool sentOff = false;
    // Footedness: +1 right, -1 left, 0 two-footed. Drives weak-foot execution
    // error and natural curl side. Spec key "foot"; defaults right. Kept LAST:
    // Player is aggregate-initialized in several places.
    int foot = 1;
};

// A player worth considering as an opposing outfielder: on the other team, not
// the keeper, still on the pitch. Folds the pervasive skip-guard
// `if (o.team == myTeam || o.role == Role::GK || o.sentOff) continue;`.
inline bool isActiveOpponent(const Player& o, Team myTeam) {
    return o.team != myTeam && o.role != Role::GK && !o.sentOff;
}

struct Ball {
    double x = 525.0, y = 340.0;
    double vx = 0.0, vy = 0.0, z = 0.0, vz = 0.0;
    // Signed curl (rad/s rotation of the velocity vector) — whipped crosses
    // bend in flight; decays fast once grounded and clears on any touch.
    double curl = 0.0;
    int    controllerId    = -1;
    int    intendedReceiverId = -1;
    Team   lastTouchTeam = Team::Home;
    int    lastToucherId = -1;
};

struct TeamBlackboard {
    int pressingPlayerId  = -1;
    int pressingPlayerId2 = -1;
    std::array<int, 22> markedOpponents;
    struct OneTwo { int from, to; double expires; };
    std::optional<OneTwo> oneTwo;

    // Escort resolution: how long the SAME primary presser has jockeyed the
    // SAME carrier, and the carrier's forward progress at engage — a shadow
    // that isn't being beaten steps in and challenges instead of riding at his
    // standoff forever (census: a CB locked at 23px for 15+s without a duel).
    int    pressEscortPresserId = -1;
    int    pressEscortCarrierId = -1;
    double pressEscortSinceMs   = 0;
    double pressEscortStartProg = 0;

    // Throw-in support coordination — pre-computed targets for each teammate
    struct ThrowInSupport {
        bool active = false;
        double spotX = 0, spotY = 0;
        std::array<double, 22> targetX = {};
        std::array<double, 22> targetY = {};
    };
    ThrowInSupport throwInSupport;

    TeamBlackboard() { markedOpponents.fill(-1); }
};

struct EngineState {
    std::vector<Player> players;
    Ball ball;
    double clockMs    = 0.0;
    std::string matchState = "not_started";
    double speed      = 1.0;
    int homeScore = 0, awayScore = 0;
};
