#pragma once
#include "rng.h"
#include "constants.h"
#include "types.h"
#include "ball_flight.h"
#include "pitch_zones.h"
#include "role_traits.h"
#include "stats.h"
#include "small_vector.h"
#include <algorithm>
#include <memory>
#include <utility>

// Forward declarations — full includes only in .cpp files that need them.
// PlayerAI is named here so the engine can grant it friendship (see the internals
// section of GameEngine): the agents are part of the engine unit, not consumers
// of it. The six role subclasses deliberately are NOT friends — they reach engine
// internals through protected accessors on PlayerAI (agent.h), which keeps this
// list at one entry.
class PlayerAI;
struct CarrierPressure;
struct PassSelectionAudit;
struct ShotSelectionAudit;

// How far the law keeps opponents from the ball at this restart (engine.cpp).
double minDistFor(SetPiece sp);

class GameEngine {
public:
    // ══════════════════════════════════════════════════════════════════════════
    // Nested types that appear in the driver API
    // ══════════════════════════════════════════════════════════════════════════
    // These eight are reachable from main.cpp: RosterOverride and Config are how
    // a --match spec is loaded, DirectiveKind/CondScore/CondPhase/Directive/
    // TimelineEntry are how tactics arrive, and VisualEvent is what the trace
    // drain yields (main.cpp reaches it through `auto`, never by name, but it
    // still has to be accessible). The remaining nested types are internal and
    // live below the private line with the members that use them.

    struct VisualEvent {
        std::string type;
        double x = 0, y = 0, clockMs = 0;
        int playerId = -1, targetId = -1;
        // Round-30: "goal" only — the toucher is a defender who put it into his
        // OWN net, so the event's player id belongs to the CONCEDING side. The
        // trace writer synthesises team from the player id, so without this the
        // goal lands on the wrong team and the replay scorebug reads the wrong
        // scoreline for the rest of the match.
        bool ownGoal = false;
        // Round-31: "sub" only. A substitution has TWO identities but the pitch has
        // ONE slot: substituteSlot renames the slot in the same tick, so the event's
        // playerId always resolves to the man ARRIVING and the man leaving cannot be
        // named from engine state at all. Carry both names on the event.
        std::string outName, inName;
    };

    // ── Tactical callbacks ──
    struct Config {
        double aggression=50, passingDirectness=50, overlapFrequency=50;
        double midfieldFreedom=50, defensiveLineHeight=50;
    };

    // A man on the bench. The last four fields are only known for a club's own reserve (Round-56);
    // the exhibition legends have just a name and attributes.
    struct BenchPlayer {
        std::string name;
        PlayerAttributes attrs;
        bool used = false;
        bool fromSquad = false;       // sent by the match spec, as opposed to a legend
        Role role = Role::CM;         // his own position, for choosing who replaces whom
        int foot = 1;
        double moraleBoost = 0.0;
    };

    // ── Data-driven rosters (FM-style game). When a roster is active, the 11
    // players in that team's fixed formation slots (0..10) take their name +
    // attributes from the override instead of the hardcoded legends, and the
    // Config dials are taken as-is (configOverride) rather than randomized.
    // This is how a user-created team plays. Set before initWithSeed(). ──
    struct RosterOverride {
        bool active = false;
        std::array<PlayerAttributes, 11> attrs{};
        std::array<std::string, 11> names{};
        std::array<int, 11> feet{ 1,1,1,1,1,1,1,1,1,1,1 };   // +1 R / -1 L / 0 both ("foot" spec key)
        // Formation/lineup: per-slot role + home anchor (engine frame, absolute —
        // the backend mirrors for away). Default = the current 4-3-3 roles; anchors
        // <=0 mean "use the hardcoded default for this slot". hasLayout=false =>
        // the whole hardcoded literal layout (back-compat; no-directive match
        // stays byte-identical).
        std::array<Role, 11> roles{ Role::GK, Role::FB, Role::CB, Role::CB, Role::FB,
                                    Role::CM, Role::CM, Role::CM, Role::WM, Role::CF, Role::WM };
        std::array<double, 11> homeX{};
        std::array<double, 11> homeY{};
        bool hasLayout = false;
        // Optional per-slot pre-match morale shading in [-1,1] (default 0 = neutral).
        std::array<double, 11> moraleBoost{};
        // Round-56: the club's own reserves ("bench" in the spec). hasBench with an empty list means
        // the club has nobody to bring on. Without the key the legends sit on the bench, as before.
        bool hasBench = false;
        std::vector<BenchPlayer> bench;
    };

    // ── Plain-English tactics (P1): compiled directives the engine executes
    // each tick. Player ids are resolved (0..21) by the caller. Conditions are a
    // PURE function of clock + score (no rng — must not perturb the stream).
    // See docs/TACTICS.md. ──
    enum class DirectiveKind : uint8_t {
        // ── per-player (playerId 0..21) ──
        ManMark, ShootOnSight, GetForward, SitDeep, TargetPlayer,
        StayWide, ComeInside, CutInside, OverlapRun, StayCentral,
        CrossEarly, SwitchPlay, PlaySimple, Cutback,
        RunInBehind, MakeRuns, ComeShort, DriftIntoPocket, DribbleMore, StayBack,
        TargetManHoldup, BallPlaying,
        PressHard, TackleHard, StayOnFeet, Contain,
        // ── set-piece taker designations (per-player; playerId = the designated taker) ──
        FkTaker, CornerTaker, PenTaker, LongThrowTaker,
        // ── team-wide dial commands (teamScope >= 0, playerId unused) ──
        AllOutAttack, ParkTheBus, HighPress, DropOff, PlayItLong,
        KeepItOnGround, GetItWide, PlayNarrow, PushUp, SlowItDown,
        CounterAttack, OffsideTrap, ShootFromDistance, WorkItIntoBox,
        // ── tactical-depth continuous dials (team-wide; intensity is the slider 0-1, 0.5=neutral) ──
        PressIntensity, Mentality, LineHeight,
    };
    enum class CondScore : uint8_t { Any, Winning, Drawing, Losing };
    enum class CondPhase : uint8_t { Any, InPossession, OutOfPossession, Transition };
    struct Directive {
        int playerId = -1;                          // who it applies to (engine id 0..21)
        int teamScope = -1;                         // -1 = player-scoped; 0 = home team, 1 = away team (dial commands)
        DirectiveKind kind = DirectiveKind::ManMark;
        int targetId = -1;                          // man_mark / target_player target
        double intensity = 1.0;
        int fromMin = 0;                            // active from this match minute...
        int toMin = 1000;                           // ...to this one, inclusive (default = whole match)
        CondScore scoreState = CondScore::Any;      // active only in this score state
        int scoreBy = 0;                            // ...by at least N goals (0 => any margin)
        CondPhase phase = CondPhase::Any;           // active only in this possession phase (in/out/transition)
        std::string name;                           // the kind as the spec wrote it, for the viewer's labels only
    };
    // Timed plan changes (P2): each entry REPLACES the active directive set once
    // the clock reaches atMs. The match is then a pure function of seed + this
    // timeline, so it replays identically. Applied at the top of applyDirectives.
    // moraleDelta[id] is added to that player's moraleBoost when the entry fires (a
    // motivational shout's effect); 0 for everyone by default. A mid-match FORMATION
    // change also carries a per-player layout: where layoutHX[id] > 0, that player
    // re-anchors (base + current) + re-roles + gets a fresh role-AI on fire.
    struct TimelineEntry {
        double atMs = 0.0;
        int team = -1;   // §1.3/§4: which side this entry replaces (0=home, 1=away); -1 = both (back-compat)
        std::vector<Directive> directives;
        std::array<double, 22> moraleDelta{};
        std::array<double, 22> layoutHX{};
        std::array<double, 22> layoutHY{};
        std::array<Role, 22>   layoutRole{};
        // A layout slot is APPLIED only when role+homeX+homeY were ALL present in
        // the spec — guards against a partial row defaulting role to GK / homeY to 0,
        // and lets a legit homeX==0 (left touchline) anchor through.
        std::array<bool, 22>   layoutSet{};
    };
    // THE DRIVER API — everything outside the engine unit may touch
    // ══════════════════════════════════════════════════════════════════════════
    // This is the whole public surface, and it is deliberately small. main.cpp is
    // the ONLY translation unit that links against GameEngine; the web backend and
    // the python probes drive the built binary over the CLI/JSON seam documented in
    // docs/CONTRACT.md. So this section IS that contract, expressed in the type
    // system: configure, run, observe.
    //
    // Before this split the class was 1007 lines of `public:` — 235 declarations,
    // every one reachable from anywhere. This section is 21, which is what
    // main.cpp actually reaches. Adding to it is now a
    // deliberate act: if you find yourself widening it to reach engine internals
    // from a new consumer, that is the signal to add a METHOD here rather than
    // expose a field — the difference between `traceEventQueue` (which left the
    // caller clearing engine state) and `drainTraceEvents()` (which does not).

    // ── Lifecycle ── one match per instance. initWithSeed self-guards a re-init:
    // a second call would reallocate state.players and dangle every Player& the
    // agents hold.
    GameEngine();
    ~GameEngine();
    void initWithSeed(int seed);
    void startMatch();
    void setMatchLengthMinutes(double minutes) {
        matchDurationMs = minutes * 60000.0;
        halfDurationMs  = matchDurationMs / 2.0;
    }
    void equalizeAttributes(int val);

    // ── Configure (before startMatch) ── how a --match spec, the env and the
    // CLI flags reach the simulation.
    // The two rosters and their base tactic dials, filled from a --match spec
    // (loadTeam in main.cpp); configOverride says a spec supplied them, so
    // initWithSeed must not roll random "manager" personalities instead.
    RosterOverride homeRoster, awayRoster;
    std::array<Config, 2> baseConfig;   // [0]=home, [1]=away base tactic dials (from the roster/manager)
    bool configOverride = false;
    // §weather feature-depth: match-level pitch condition affecting BALL physics. 0=clear (DEFAULT
    // -> zero effect, byte-identical default game), 1=rain/wet (the pitch greases the ball: it skids
    // further, shedding less rolling friction). Set from FOOTY_WEATHER env (or spec) before startMatch.
    // Kept ball-only + small on purpose. 2=wind (§v2): a seed-derived per-match wind vector drifts
    // AIRBORNE balls laterally (height-gated, so ground passes are immune -> passPct protected).
    int weather = 0;
    // §arena: 1v1 exhibition mode (GK + one outfielder a side on the full
    // pitch). Set from --arena before initWithSeed. The spare outfielders are
    // parked off-pitch exactly like sent-off players — the fixed-22 array and
    // every lookup stay valid — but no red cards are recorded (it's a mode,
    // not a match event) and subs are disabled (nobody to legally replace).
    bool arenaMode = false;
    // Outfielders per side in arena mode: 1 (1v1, default) up to
    // ARENA_MAX_OUTFIELDERS. Kept slots are chosen in initWithSeed; GKs always play.
    int arenaOutfielders = 1;
    bool passDebug = false;   // FOOTY_PASSDEBUG: dump each intercepted pass's decision context to stderr

    // ── Tactics in ── plain directives, a pre-planned timeline, and the live
    // inject queue the watch flow pushes mid-match.
    std::vector<Directive> directives;
    std::vector<TimelineEntry> directiveTimeline;
    std::vector<TimelineEntry> liveCommandQueue;   // §1.3b: live inject overlay (stdin/scheduler), drained by applyLiveCommands at atMs<=clock

    // ── Run ──
    bool step();   // §1.4 LIVE: one fixed tick, returns false at full-time (while(step()) loop + runner-ready)
    // Make the engine consistent with a world overwritten from outside (the
    // --snapshot-in resume). The caller assigns positions/ball/clock/score onto
    // `state`; this restores the engine-side invariants that go with them.
    void resumeFromSnapshot();

    // ── Observe ── the world, the summary, and the per-tick trace feed.
    EngineState state;
    // The PRNG is a single word, and the whole determinism guarantee hangs off
    // it, so the object itself is private (it is `mutable`, so a public field
    // would let even a const GameEngine& perturb the stream). These two are the
    // only operations outside the engine needs: --snapshot-out records the state
    // and a same-version --snapshot-in replays the exact draw sequence.
    [[nodiscard]] uint32_t rngState() const { return rng.getState(); }
    void setRngState(uint32_t v) { rng.setState(v); }
    std::string getJSON() const;
    [[nodiscard]] std::string tacticsJSON() const;   // the instructions in force now (engine_defense.cpp)
    // --frame-sample N (main.cpp): 0 = every frame is emitted, the default, and getJSON is
    // then byte-identical to before. When > 0 getJSON stamps each frame "frameSample": N so a
    // consumer can tell an already-thinned stream from a full one — the web capture thins a
    // full stream itself (an engine binary older than the flag ignores it) and must not thin
    // a thinned one twice.
    int frameSample = 0;
    // True while a penalty or woodwork visual event is younger than
    // FRAME_SAMPLE_FRESH_EVENT_MS — the one frame-pinning condition the sampler cannot read
    // off EngineState. It mirrors the events[] block of getJSON (same rounded age), which is
    // why it is declared and defined beside it: change one, change the other.
    [[nodiscard]] bool hasFreshNotableEvent() const;
    // Full event log for the trace file — the host drains it every tick
    // (visualEvents is renderer-facing and capped, so it drops history). Handed
    // over as a drain rather than a bare vector: the caller used to read the
    // queue and then clear() it, which is the engine's invariant being
    // maintained from outside — the same shape as the snapshot bug fixed in
    // 74b5c72. Taking the events transfers that responsibility back.
    [[nodiscard]] std::vector<VisualEvent> drainTraceEvents() {
        return std::exchange(traceEventQueue, {});
    }
    // Render-only facing: a display copy of each player's facing that damps rapid
    // direction reversals, so a jockeying defender doesn't shimmer ~30deg
    // left-right in the watch view. NEVER read by logic (tackle geometry/dribble
    // use the raw Player::facing) — purely the getJSON output plus the trace's v3
    // render-hint slot, so gameplay is byte-identical. Advanced by
    // updateRenderFacing() at the END of every fixedUpdate, in every phase.
    std::array<double, 22> renderFacing = {};

    // ══════════════════════════════════════════════════════════════════════════
    // Engine internals — the simulation itself
    // ══════════════════════════════════════════════════════════════════════════
    // The agents are NOT external consumers: PlayerAI is co-designed with the
    // engine, lives in this directory, is owned by it (`agents`) and constructed
    // by it, and makes ~610 direct member accesses across the agent unit
    // (grep -oE '\bengine\.[A-Za-z_]\w*' agent*.cpp role_ai.cpp gk_ai.cpp). Friendship states that
    // relationship exactly, rather than pretending 200 internal fields are an API.
    //
    // The six role subclasses are deliberately absent. Friendship is not
    // inherited, and naming all six here would make the engine's private section
    // a fiction; instead the three internals they need are protected accessors on
    // PlayerAI (agent.h), so their dependency on engine internals is one explicit,
    // greppable list rather than blanket access.
    //
    // This list should not grow. A new class needing this much access is either an
    // agent — in which case route it through PlayerAI — or a sign that the thing
    // it wants belongs in the driver API above.
private:
    friend class PlayerAI;

    mutable SeededRNG rng;

    std::vector<VisualEvent> traceEventQueue;

    // ── Internal nested types ── named by nothing outside the engine unit.
    // Declaration order is unchanged; they depend on each other.


    // ── Match Metrics & Tracking ──
    struct Metrics {
        double possessionHome = 0, possessionAway = 0;
        double peakBallSpeed = 0, looseBallSpeedTotal = 0;
        double passLaunchSpeedTotal = 0, shotLaunchSpeedTotal = 0;
        int looseBallSpeedSamples = 0, passLaunchCount = 0, shotLaunchCount = 0;
    };

    // Ball-carrier diagnostics: stuck detection, backward-carry, carry distance,
    // stationary-hold — feeds quality-flag stats, does not steer play.
    struct CarrierTracker {
        int watchedCarrierId = -1;
        double watchedCarrierX = 0, watchedCarrierY = 0, watchedCarrierMs = 0;
        double lastStuckAlertMs = -1e9;
        int stuckCarrierAlerts = 0;

        int backwardCarryCarrierId = -1;
        double backwardCarryStartX = 0;
        bool backwardCarryRecorded = false;

        int carryTrackerId = -1;
        double carryLastX = 0, carryLastY = 0, carryPathDistance = 0;
        // Marathon/shuttle carry flags (2026-07-02 user: "Tanaka dribbled non
        // stop for ages side to side, defenders in repeat patterns"): carry
        // start clock, amplitude-qualified lateral reversals (hysteresis peak
        // detection — carryPivotY is the y-extreme of the current committed
        // swing direction), and one-shot markers.
        double carryStartMs = 0;
        double carryStartX = 0;   // x at carry start — net forward-progress gate for the moving-marathon release
        // Facing at possession-gain: the clearance shank must measure "across
        // the body" against where he FACED when he won it — the body rotates
        // freely during even a 400ms hold, so the live facing reads square by
        // release and the shank never fired (seed 111 2:05, pid19's 43.6m
        // first-time switch at full pace).
        double carryStartFacing = 0;
        int carryRevsY = 0, carryLastDirY = 0;
        double carryPivotY = 0;
        bool marathonRecorded = false, shuttleRecorded = false;
        bool marathonReleased = false;   // one-shot: forced-release of a stuck long carry already fired
        // Round-43: the opponent escorting this carry — the same man, inside
        // JOCKEY_LOCK_RADIUS throughout — and since when. -1 = nobody. Maintained
        // every tick by trackCarrierPossession; read through jockeyLockEscort().
        int escortId = -1;
        double escortSinceMs = 0;

        int stationaryHoldCarrierId = -1;
        double stationaryHoldMs = 0;
        bool stationaryHoldRecorded = false;
    };

    // Anti-stall watchdog: if a controlled ball sits still too long, nudge it.
    struct FreezeDetector {
        int simulationFreezes = 0;
        double freezeWatchMs = 0;
        double freezeBallX = 0, freezeBallY = 0;
        int freezeLastController = -1;
        double lastFreezeAlertMs = -1e9;
        // Closest OUTFIELDER to a stalled loose ball while it is watched — the
        // "is anyone actually coming for it?" baseline. Round-38: was closest of
        // ALL players, which let a keeper standing near a dead ball pin the
        // baseline so low that no real chaser could ever beat it (engine_audit).
        double looseNearestD = 1e9;
    };

    struct GoalInfo {
        GoalSource source = GoalSource::None;
        Team scoringTeam = Team::Home;
        Team touchTeam = Team::Home;
        int toucherId = -1;
        double ballSpeed = 0;
    };

    struct MatchPhase {
        int half = 1;
        double halfTimePause = 0;
        bool addedTimeActive = false;
        Team nextKickoffTeam = Team::Home;
        Team matchKickoffTeam = Team::Home;   // who kicked the match off (law: other side starts H2)
        double lastKickoffMs = 0;
        bool kickoffPhase = false;
        double actionTimer = 0;
        double stoppageMs = 0;            // accumulated dead time this half
        double announcedAddedMs = 0;      // the whistle threshold (scaled to the real half length)
        int announcedAddedMin = 0;        // the board: +N whole minutes, pre-scale
    };
    // Round-23 (arena reaudit): post-goal WALK-IN. Instead of teleporting all 22
    // dots to their kickoff spots in one 80ms tick (then a statue hold), players
    // stroll to the formation over the hold and the scorer wheels away to
    // celebrate. Targets are the EXACT formation spots and the hold snaps to them
    // at the end, so the kickoff (and everything after) stays byte-identical —
    // only the dead-ball visual changes. Deterministic drift only, no rng.
    //
    // Dead-ball choreography is one feature and one lifetime (armed at the goal /
    // half-time pause, cleared by the restart), so its seven fields sit together
    // rather than loose among the match-state members.
    struct RestartWalk {
        bool active = false;
        double startMs = 0.0, ballX = 0.0, ballY = 0.0;   // Round-62: the ball lies in the net, the beaten keeper fetches it
        int takerId = -1, fetcherId = -1;
        int scorerId = -1;                  // wheels away to celebrate; -1 at half time
        double presentMs = 0.0;
        // Round-34: per-dot ceiling on the walk-in step, captured when the walk is
        // armed. The lerp-to-arrive is CONSTANT pace d0/hold, so a flat cap would
        // leave any dot beyond cap*hold permanently short and re-create the
        // terminal teleport. max(KICKOFF_WALK_SPEED, d0/hold) caps the 99.5% that
        // can walk it and lets the rare outlier move at exactly the pace that
        // still arrives — bounded, and never the old 49 km/h.
        std::array<double, 22> pace = {};
        std::array<double, 22> targetX = {};
        std::array<double, 22> targetY = {};
        // Round-30: half time is an INTERVAL. The same walk machinery, re-aimed at
        // the H2 formation spots that kickoff() will snap to when the break ends —
        // set when halfTimePause is armed, cleared when the restart fires.
        bool halfTime = false;
    };

    // Substitutions: an in-place identity swap (the on-pitch slot keeps its
    // id/role/position; only name+attrs+freshness change), so the 22-slot
    // player array and every pointer into it stay valid. Each team has a reserve
    // pool (BenchPlayer, above) and a 5-sub allowance.
    // Round-31 summary-side sub log. The binary trace's event record is fixed-width
    // with no room for a name, so a .bin replay cannot recover who went off from the
    // event alone. The exporter joins this log to the trace's "sub" events on
    // (clockMs, slotId) — it is published in getJSON as "substitutionLog".
    struct PlayerTally {
        int goals = 0;
        int assists = 0;
        int shots = 0;
        int tackles = 0;
        int passes = 0;           // pass attempts (match-rating input via --summary)
        int passesCompleted = 0;  // ...and completions (credited to pendingPass.fromId)
    };
    struct SubstitutionRecord {
        double clockMs = 0;
        int slotId = -1;
        Team team = Team::Home;
        std::string outName, inName;
        // The DEPARTING player's tally at the moment he came off. A slot has one
        // stat line but a match can put two men in it, so the summary reports the
        // slot's remaining line under the arrival's name and the starter's here —
        // otherwise the substitute is credited with everything his predecessor did.
        PlayerTally outTally;
        // ...and his card count, which lives in runtime[] rather than PlayerTally
        // and is therefore wiped by resetSlotRuntime a few lines after the record
        // is pushed. Without it a booked-then-substituted man's rating came out
        // 0.3 too high in the web layer: the slot's `yellow` reports the ARRIVAL's
        // 0, and the departing man's booking was unrecoverable from engine state
        // (web/backend/match.ts carried a note saying exactly that).
        int outYellowCards = 0;
    };

    // Per-player match tallies for the report (scorers, assists). Indexed by
    // slot id; a substitution inherits the slot's running tally, which is fine
    // for a match report keyed on the shirt. One struct per player (was six
    // parallel arrays) — add a per-player stat by adding ONE field here.
    // Round-36 POST-REGAIN SECURING (owner, seed 407 0:26: "7B makes good tackle,
    // why turn into traffic?"). Securing the ball after winning it was a MISSING
    // concept. The 400ms gather lock (stunLockTicks=24) settled the winner along
    // `facing`, and the tackle lunge sets facing AT the man being tackled — census:
    // 344/344 tackle wins (100%) begin with the winner facing within 60 deg of the
    // man he just beat (mean cos +0.862), and the gather then walked him 18-21px
    // along that vector, i.e. straight back into the beaten man and whoever backs
    // him up. A regain now caches ONE fixed direction (noteRegain) and the gather
    // settles along that. Cached rather than recomputed per tick because a
    // time-rotating settle target makes the carrier orbit it and pirouette at the
    // turn cap (the reason the settle read `facing` in the first place).
    // Every clock below is a per-player DUEL timer: armed by a challenge or a
    // regain, read for a bounded window, then irrelevant. They were fourteen
    // parallel std::array<...,22> members scattered down the class; one record
    // per player keeps a mechanic's fields adjacent and makes it obvious that
    // nothing else in the engine owns duel phase.
    //
    // All are match-clock ms and default to 0 (never armed). Reads use strict
    // `<` / `> 0` so the zero epoch can never read as live on the kickoff tick.
    struct DuelTimers {
        double secureDirX = 0.0, secureDirY = 0.0;   // cached regain settle direction
        double secureUntilMs = 0.0;
        // Round-21 (take-on): a defender just beaten by a take-on is off-balance and
        // wrong-footed — his pursuit pace is cut until this clock, so the carrier's
        // beat burst opens a REAL gap instead of the beaten man re-gluing at 22px.
        // (Benefits 11v11 too: beating your man should buy a yard.)
        double beatenSlowUntilMs = 0.0;
        // Round-27 COMMIT 2 (tackle jitter): stabilize the committed/contain decision
        // in attemptTackle. When chance hovers at the (decayed) commitBar the raw
        // decision flip-flops every tick — fire-retract-fire target thrash. Latch the
        // mode and hold it >=150ms unless the carrier situation changes sharply.
        double tackleModeUntilMs = 0.0;   // dwell window end
        int    tackleModeLatch   = 0;     // 0 unset, +1 committed, -1 contain
        // Round-27 COMMIT 2 (eased stop): a tackle victim's velocity was hard-zeroed
        // on the win (~8% of tackles show the abrupt halt). Instead bleed his momentum
        // over ~3 ticks while this clock is live (applyMovement reads it).
        double tackleStopEaseUntilMs = 0.0;
        // Round-21 (take-on audit) COMMIT 4a: the exploit window after a WON take-on.
        // While this clock is live the carry-speed classifier is forced to
        // DRIBBLE_FAST — otherwise the next decision tick re-classified (the beaten
        // man is now the nearest opp, killing the burst gates) and the carry collapsed
        // to DRIBBLE_MEDIUM (52) while the recovering defender sprinted (68) and
        // reeled him straight back in. The beat has to buy a real running start.
        double beatWindowUntilMs = 0.0;
        // Round-28 C3 (duel legibility): the gather window after a duel WIN (clean
        // tackle or read-the-feint take-on). While this clock is live the carried
        // ball tucks straight to the foot (no knock-ahead) and pulls in faster (still
        // under the CarriedBallOverspeed tripwire), so a won ball reads as gathered
        // within 2-3 ticks instead of floating 17-25px away across the duel gap.
        double carrierGatherUntilMs = 0.0;
        // Round-28 C4: a shepherd-engaged trailing defender is CONTAINING (get
        // goal-side, force the turn) — not nicking. While this clock is live his
        // tackle commit bar is raised so the recovery sprint into the shield bubble
        // doesn't inflate incidental steals; he only commits to a clear chance.
        double containUntilMs = 0.0;
        // Round-28 C7 (Messi beat trigger): the tick a defender COMMITTED a challenge
        // against this carrier (indexed by CARRIER id), and WHO committed it. The
        // carrier's take-on reads the pair as the primary "beat the committed man"
        // trigger — he dropped his shoulder, the defender bit, now go past — instead
        // of a jockey timer + rng.
        double committedTackleVsCarrierMs = 0.0;
        int    committedTackleVsCarrierBy = 0;
        // Round-28 C8 probe: while this clock is live the carrier's dribble step is
        // slowed to ~0.7x (moveBallCarrier) — the slow, ball-showing probe touch that
        // INVITES the jockey's commit (which C7's commit-read then punishes). Renewed
        // tick-by-tick by the agent, and ONLY inside a hard-capped 0.4-0.9s window of
        // the jockey lock: the cap is structural — an uncapped probe against the
        // round-27 contain deadband+dwell re-creates the static face-off / marathon /
        // arena-freeze tombstones.
        double probeSlowUntilMs = 0.0;
        // Post-rebound contest block: neither duelist may re-collect (or be
        // re-tackled) until this clock. See blockReboundFor / canContestBall.
        double contestBlockedUntil = 0.0;
    };
    // Tackle lunge dash (seed 305 0:09/0:42: the round-11 commit-the-body snap
    // moved the tackler 60% of the gap in ONE tick ≈ 900px/s — read as a
    // teleport). Same commitment, now played out over the next few ticks at a
    // bounded burst pace in fixedUpdate (runs for controller and off-ball alike).
    //
    // One dash is ONE mechanic: these nine fields were nine parallel
    // std::array<...,22> members and are always armed, stepped and cleared
    // together, so they live in one per-player record. Stage 2 (the round-28 C8
    // chop) is documented on dir2X/dir2Y/switchPx below.
    struct LungeDash {
        double dirX = 0.0, dirY = 0.0;      // live heading (stage 2 overwrites it at the cut)
        double remainPx = 0.0;              // distance left to play out; 0 = no dash
        // Round-23 (carrier burst realism, arena 0:05 "sudden bursts of pace with
        // the ball... unrealistic"): the dash RAMPS toward a per-player peak and
        // decays back to dribble pace as it lands, instead of snapping to a flat
        // 120px/s for its whole length. `spd` is the live pace, `peak` the ceiling;
        // `doneMs` stamps the tick a dash finishes so the carry step isn't stacked
        // on top of the last dash step (a one-tick handoff spike).
        double spd = 0.0, peak = 0.0;
        double doneMs = 0.0;
        // Round-28 C8 (Messi beat execution): two-stage chop for a WON take-on. The
        // dash plays stage 1 (dirX/dirY — hard toward the chosen shoulder, 45-90°
        // off the goal axis), then cuts onto dir2X/dir2Y once remainPx <= switchPx
        // (~60% left), emitting a 'chop' trace event at the cut. switchPx == 0 (the
        // default, and every non-take-on seed) means single-stage — the tackler's
        // short committed step is untouched.
        double dir2X = 0.0, dir2Y = 0.0;
        double switchPx = 0.0;
    };
    // MEASUREMENT-ONLY scratch — the tripwire and census carry-over state.
    // Grouped so it is obvious at a glance that nothing here feeds the sim:
    // these fields draw no rng and gate no simulation branch, so a change in
    // this struct can never move the golden fingerprint.
    struct Telemetry {
        // OffBallOverspeed tripwire: last-tick positions for the displacement
        // check in fixedUpdate. Invalidated on restarts/kickoffs/halves/subs so
        // legitimate repositioning teleports don't count.
        std::array<double, 22> prevX = {};
        std::array<double, 22> prevY = {};
        bool prevValid = false;
        // Round-34 census state (stats.h Census).
        std::array<double, 22> censusPrevX = {};
        std::array<double, 22> censusPrevY = {};
        int censusPrevCat = -1;
        double censusLooseStartMs = -1.0;
        std::array<bool, 2> censusGkLastDepth96 = {};
        // Throttles for the periodic diagnostic dumps.
        double blobLogNextMs = 0.0;
        double lineDepthNextMs = 0.0;
    };

    struct SetPieceState {
        bool armed = false;
        SetPiece type = SetPiece::None;
        Team team = Team::Home;
        int takerId = -1;
        double spotX = 0, spotY = 0;
        bool takerArrived = false;
        bool fast = false;   // rare sneaky quick free kick: skip the full hold, play it before the defense sets
        double walkMs = 0;   // time spent trying to reach the ball — backstop against a never-arriving taker
        // Out-ball glide: for corner/throw/goal-kick awards the ball keeps
        // ROLLING out under friction until this clock, then snaps to the spot —
        // it used to teleport mid-flight ("goal kicks look weird"). 0 = placed.
        double placeBallAtMs = 0;
        // Free-kick RUN-UP (owner: "free kicks especially shot ones should have
        // run ups"). Planned ONCE when the FK taker reaches the ball: he holds at
        // (runUpStartX,runUpStartY) — a few steps behind the ball along the strike
        // axis, angled to the side for a shot — then dashes along (runUpDir) THROUGH
        // the ball in the last RUNUP_LEAD_MS and strikes on arrival. Geometry+ids
        // only, no rng. runUpActive=false ⇒ legacy stand-and-poke (fast FK / other
        // restarts / the never-arrived backstop path).
        bool runUpActive = false;
        double runUpStartX = 0, runUpStartY = 0;
        double runUpDirX = 0, runUpDirY = 0;
        std::string reason;
    };

    // Round-62: a corner is planned once and played out (engine_corner.cpp).
    enum class CornerJob : uint8_t { None, Taker, Runner, Edge, Short, Rest, Zone, Marker, EdgeGuard, ShortCover, Outlet };
    struct CornerPlan {
        bool active = false;
        Team team = Team::Home;
        int takerId = -1, targetId = -1;   // the man it is aimed at, once it is kicked
        int zoneToBallId = -1;             // the man of the six-yard line who goes for it
        double nearSign = 1.0;             // which side the flag is on
        double readyAtMs = -1.0, goMs = -1.0, kickMs = -1.0, dropX = 0.0, dropY = 0.0;
        std::array<CornerJob, 22> job = {};
        std::array<double, 22> x = {}, y = {}, runX = {}, runY = {};   // where he waits, where his run ends
        std::array<int, 22> manId = {};                                // whom a Marker has
        std::array<int, CORNER_RUNS> aim = {-1, -1, -1, -1, -1};       // the runner of each run
    };

    // A played advantage: the ref waved a foul on because the fouled side kept the
    // ball. If they LOSE it to the offending team within the window, the ref brings
    // the free kick BACK to the foul spot (real-ref recall); otherwise it stands.
    // Set on grant in attemptTackle, resolved atop fixedUpdate, cleared on kickoff.
    struct AdvantageState {
        bool active = false;
        Team team = Team::Home;        // the FOULED side — gets the FK if recalled
        double foulX = 0, foulY = 0, grantMs = 0;
    };

    struct ShotTracking {
        bool active = false;
        bool tracked = false;
        bool preventable = false;
        bool header = false;
        bool penalty = false;
        bool dribble20m = false;
        bool freshFinish = false;   // first-touch / fresh cross or through-ball snap finish: keeper is wrong-footed
        int type = 0;               // shot type for instrumentation (0 normal 1 finesse 2 power 3 curl) — debug only
        Team team = Team::Home;
        int shooterId = -1;
        // Pre-rolled at launch: the one defender allowed to block this shot
        // (-1 = shot is committed past every body in the lane).
        int blockerId = -1;
        // Pre-rolled: may the keeper recover this shot via positioning pickup
        // after a failed reflex save? false = it beat him clean.
        bool scoopAllowed = true;
        void clearFlags() { tracked = false; preventable = false; header = false; penalty = false; dribble20m = false; }
        double originX = 0, originY = 0;
    };

    // A save rolled at the assessment gate but resolved only when the ball
    // PHYSICALLY reaches the keeper — the roll used to teleport the ball
    // 100-200px into his gloves the same tick the shot was struck.
    struct PendingSave {
        bool active = false;
        int gkId = -1;
        int shooterId = -1;
        double crossY = 0;     // predicted intercept y at roll time (dive target)
        double reach = 0;      // rolled reach, reused for the handling decision
        bool willSave = true;  // false = a beaten dive: he commits but won't save
        double fromY = 0;      // Round-60: where he dived from: how far, and to which side
    };

    // Goal-kick distribution window: the active goal-kick + a release/timeout timer.
    struct GKMonitor {
        double distributeTimer = 0;
        bool active = false;
        Team team = Team::Home;
        double startedMs = 0;
        double holdSinceMs = -1;   // clock when the keeper began HOLDING for a lane (-1 = not holding)
    };
    struct PendingPass {
        bool active = false;
        int fromId = -1, toId = -1;
        Team team = Team::Home;
        bool isCross = false;
        bool isThrough = false;
        bool isCutback = false;   // render-hint only: in-flight ball is a pulled-back cutback (Gaylord's box-finish lime cue); never read by gameplay
        bool offsideExempt = false;
        // The law judges the receiver's position at the MOMENT the ball is
        // played — captured here; judging at collection flagged legal runs.
        bool receiverOffsideAtPass = false;
        double passerX = 0.0;
        double passerY = 0.0;
        double offsideLine = 0.0;
        // Round-31: a genuine AERIAL long ball (>= AERIAL_LONG_BALL_DIST, not a
        // cross). Set in beginTrackedPass AFTER the aggregate init there, so it
        // stays out of that positional initialiser list.
        bool isLofted = false;
        // Every attacking teammate's offside status AT THE PASS (the law) — judges an
        // UNINTENDED collector by his pass-time position, not where he chased the ball to.
        std::array<bool, 22> offsideAtPass{};
        // Pass-decision audit, carried to the interception site (FOOTY_PASSDEBUG).
        double auComp = 0.0; int auBlk = 0; int auPress = 0; double auFwd = 0.0;
        double auSafer = 0.0; int auSaferId = -1;
        // Suicide-pass audit (seed 111 1:13): own-third lateral/backward ball
        // released with an already-closing lane defender who wins the race.
        // Armed at release; the flag fires only if the ball is actually cut
        // within 800ms (spec confirmed on the Chiellini->Van Dijk turnover).
        bool suicideRisk = false;
        // Round-34 census: an opponent was within 70px (7m) of the PASSER at
        // release. The owner-visible statistic behind the 0:59 ball is what
        // share of interceptions are made by a man who was already standing
        // next to the passer. Set in beginTrackedPass, read only by the census.
        bool nearPress70 = false;
        double releaseMs = 0.0;
        // Round-23 gifted_pass (the "retard pass" outcome flag): geometry judged at
        // the moment the ball is played. passerSpaceAtRelease = nearest-opponent
        // distance to the passer; laneDistAtRelease[id] = that opponent's
        // point-to-segment distance to the release lane. A cut ball whose passer had
        // space yet threaded it through the very opponent already in the lane (looked
        // up by the interceptor's id, not the nearest man to the lane) is a gift.
        double passerSpaceAtRelease = 0.0;
        std::array<double, 22> laneDistAtRelease{};
        // Round-26: this tracked "pass" is really an ActionPurpose::Clear release
        // (forced hoof/scatter or a slower flat clear) routed through forcePassTo.
        // A clearance is ALREADY counted via stats.recordClearance(), so it must
        // NOT also land in the pass-completion ledger (passesAttempted/Completed/
        // Intercepted) — doing so double-booked every panic clearance as a failed
        // pass. All other resolvePendingPass bookkeeping (quality-flag census,
        // assist chain, keeper-backpass, events) still runs.
        bool isClear = false;
    };
    struct ActiveKnockAhead {
        bool active = false;
        int playerId = -1;
        Team team = Team::Home;
        double launchedAt = 0;
        int nearestOpponentId = -1;
        double nearestOpponentDistance = 0;
        bool risky = false;
    };

    // ── Agent-accessible state ──
    struct RecentPass { double bx=525,by=340,vx=0,vy=0; Team team=Team::Home; double clockMs=0; };
    // Runtime dial deltas set by team-wide directives ("park the bus", "all out
    // attack", "high press" ...). [0]=home, [1]=away. Rebuilt every tick by
    // applyDirectives (pure clock+score function, no rng), added on top of the
    // base config in configFor and clamped. All-zero = no override.
    struct ConfigDelta { double aggression=0, passingDirectness=0, overlapFrequency=0, midfieldFreedom=0, defensiveLineHeight=0; };
    // Per-team directive hooks — extra tactical state set each tick by
    // applyDirectives, layered on top of the 5 base dials in Config. [0]=home,
    // [1]=away. All-zero = no directive, so the no-directive match is byte-
    // identical. Adding a plain-English directive is now ONE field here (+ its
    // set in applyDirectives and read at the relevant scorer).
    struct TeamTactics {
        double longBallBias = 0;        // play_it_long: long-ball gamble bias (pass scorer, NOT a dial)
        double slowTempo = 0;           // slow_it_down: safe-pass / anti-risk bias in scorePassToTarget
        double counterAttackBonus = 0;  // counter_attack: quick-transition through-ball + off-ball-run amplifier
        double shootDistBias = 0;       // shoot_from_distance / work_it_into_box: ± px on each shooter's max range
        bool   offsideTrapActive = false;   // offside_trap: hold the line high in the danger zone
        bool   allOutActive = false;        // all_out_attack: commit the overlap FB + a CM forward
        bool   defenseHoldingShape = false; // mid-block this tick — drop this team's forwards out of the build-up zone
    };
    // Per-player defensive marching order, rebuilt each tick by updateTeamAssignments
    // / assignDefensiveRoles and consumed by the agents: which task (press, mark,
    // lane-block, box-guard…), which opponent to mark, and where to stand.
    struct AgentTeamAssignment { DefensiveTask role = DefensiveTask::None; int opponentId=-1; double targetX=0, targetY=0; };
    // Marking hysteresis (seed 133 10:39 goal: one CB's assignment flip-flopped
    // SEVEN times in 8s between a corner decoy and the central cover zone —
    // per-tick wipe-and-rebuild lets near-equal candidates thrash, so he
    // covered neither and the scorer's zone sat empty). A held MAN-mark now
    // persists >=900ms; while held, the target is re-derived from the marked
    // opponent's CURRENT position (mark maintenance), so it never goes stale.
    struct AssignLock { DefensiveTask role = DefensiveTask::None; int oppId = -1; double changedMs = -1e9; };
    // Nearest opposing outfielder to a player (GK carriers report "nobody near").
    struct NearestOpp { double dist = 1e9; double x = 0.0; double y = 0.0; };
    // Defense pipeline helpers
    struct DefenseContext {
        struct Rated { Player* player; double distance; double eta; double score; };
        struct Threat { Player* player; double depth; };
        Team team;
        double fd;
        double ownGoalX;
        bool danger;
        Config tactics;
        double lineProgress = 0;
        bool shootingRange = false;
        bool wideDanger = false;
        double carrierGoalDist = 0;
        // Round-29: max progress the line may hold (the deepest-runner/offside
        // cap) — the cohesion floor in assignDefensiveLine must never push a
        // member past it (that would play the runner onside behind the line).
        double lineCohesionCap = 360.0;
        std::array<bool, 22> assigned = {};
        SmallVector<Rated, 12> ranked;
        SmallVector<Threat, 12> threats;
        bool used(const Player* p) const { return assigned[p->id]; }
    };
    // Per-player score nudges the scorers read THIS tick; rebuilt every tick by
    // applyDirectives() (stateless, so deterministic).
    struct DirectiveBias { double shootOnSight=0.0; int passTargetId=-1; double passTargetBias=0.0; double overlapBias=0.0;
        bool crossEarly=false; double switchBias=0.0; double simplifyBias=0.0; double cutbackBias=0.0;
        double runAheadBias=0.0; double comeShortBias=0.0; double pocketBias=0.0; double cutInsideBias=0.0; double dribbleBonus=0.0; double stayBackBias=0.0;
        double holdUpBias=0.0;
        bool   ballPlaying=false;   // "ball-playing CB": step out + carry/progress the ball from the back
        // gk_up_for_corners: 1.0 = keeper joins every late attacking corner;
        // 0.5 = only late AND behind. 0 = never (default).
        double gkUpForCorners = 0.0;
        double pressTightness=0.0; double tackleAggression=0.0; double stayOnFeet=0.0; double containBias=0.0; };

    // Called only from inside the engine unit (and, for kickoff, from the agents).
    // main.cpp names these in comments but never calls them.
    // holdMs: how long the teams stand in formation before the tap. Opening /
    // second-half kickoffs use the short default; a post-goal kickoff passes a
    // longer hold (the celebration-and-reset breather).
    void kickoff(Team t, double holdMs = 1500.0, bool walkIn = false);
    void spotKickoffBall(int takerId);
    void applyDirectiveEntry(const TimelineEntry& e);   // §1.3: shared timeline+live-inject entry apply (team-scoped)
    void applyLiveCommands();   // §1.3b: drain liveCommandQueue (atMs<=clock) via applyDirectiveEntry (per-team)
    [[nodiscard]] Player* playerById(int id);
    [[nodiscard]] const Player* playerById(int id) const;


    TeamBlackboard blackboards[2]; // [0]=home, [1]=away
    static int teamIndex(Team team) { return static_cast<int>(team); }
    StatsCollector stats;
    std::vector<std::unique_ptr<PlayerAI>> agents;
    std::array<Player*, 22> playerLookup = {};
    double accumulator = 0.0;
    Metrics metrics;
    CarrierTracker carrierTracker;
    FreezeDetector freezeDetector;
    GoalInfo lastGoal;

    // ── Game Logic State ──
    int teammatePingPongs = 0;
    double lastSameTeamCollectionMs = 0;
    std::optional<Team> lastCollectionTeam;
    // Last deliberate-risk launch (through/cross) — sticky past pendingPass
    // resolution so the senseless-out-of-play census can exclude an overhit
    // killer ball that runs dead AFTER the pass tracker already failed it.
    double lastRiskyBallMs = -1e9;
    int lastRiskyBallToucher = -1;
    int dizzySpins = 0;
    double nextTacticalAuditMs = 0;
    MatchPhase phase;
    RestartWalk restartWalk;
    CornerPlan corner;
    void planCorner();
    [[nodiscard]] bool cornerTarget(const Player& p, double& x, double& y) const;
    [[nodiscard]] bool cornerSprint(const Player& p) const;
    bool cornerHeld();
    [[nodiscard]] int cornerAim(double roll) const;
    bool deliverPlannedCorner(Player& holder, double roll);
    // Round-30: per-team clock at which the next tired-legs change may be
    // considered (the manager window). Injuries bypass it.
    std::array<double, 2> nextSubWindowMs = {0.0, 0.0};

    // Match length is a RUNTIME parameter (default 90'), not the compile-time
    // constant it used to be — the product needs 20/40/90-minute variants and
    // each wants its own clock. Set before startMatch; half is always half.
    double matchDurationMs = MATCH_DURATION;
    double halfDurationMs   = HALF_DURATION;
    double windX = 0.0, windY = 0.0;   // §weather v2: per-match wind accel vector (units/s^2), seed-derived when weather==2

    // ── The press-slot cap is a SHARE of the side (round-30, arena generality) ──
    // The cap was a FIXED 2 pressers, written against an 11-a-side shape where
    // that is 20% of the outfielders. Below 11-a-side the same absolute 2 is a
    // far bigger share, and the pitch does not shrink with the squad: measured
    // on traces, a 5v5 committed 31% of its outfielders to pressing the carrier
    // where an 11v11 commits 16%, so a small-sided team swarmed the ball and
    // left proportionally twice as much ground open. Scaling it lands 5v5/7v7
    // discipline right on the 11v11 band (fouls 43/90 -> 22-25/90 against
    // 11v11's 18; tackles 641-683/90 -> 243-327/90).
    //
    // The OTHER density cap — agent_defend's "nearest 3 converge on a loose
    // ball" — was measured the same way and deliberately LEFT ALONE: scaling it
    // to 30% of the side made 2v2/3v3 measurably worse (fouls 32.6 -> 47.2/90 at
    // 3v3) because a 2-3 man side that lets only its single nearest man converge
    // leaves loose balls uncontested. See the note at that site.
    int sideOutfielders() const {
        return arenaMode ? (arenaOutfielders < 1 ? 1
                            : arenaOutfielders > ARENA_MAX_OUTFIELDERS ? ARENA_MAX_OUTFIELDERS
                            : arenaOutfielders)
                         : 10;
    }
    // Pressers allowed on the carrier at once: 20% of the side, at least 1.
    // 10 outfielders -> 2, the historic constant, so 11v11 is byte-identical BY
    // CONSTRUCTION rather than by luck.
    int pressSlotCap() const {
        int n = (sideOutfielders() + 2) / 5;      // round(n/5) for n in [1,10]
        return n < 1 ? 1 : n > 2 ? 2 : n;
    }

    // Round-21 (arena audit): set true when equalizeAttributes() ran (the bare-CLI
    // debug default flattens every attribute to 65). Surfaced in getJSON so tuning
    // scripts can't silently mix an equalized regime with a real-attribute one.
    bool attrsEqualized = false;
    std::array<std::vector<BenchPlayer>, 2> bench;
    std::array<int, 2> subsRemaining = {5, 5};
    double nextSubCheckMs = 0;
    std::vector<SubstitutionRecord> substitutionLog;
    void initBench();
    void updateSubstitutions();
    // A slot's runtime describes the man standing in it — a new man starts clean.
    void resetSlotRuntime(int slotId);
    void substituteSlot(Player& slot, BenchPlayer& in);
    void sendOff(Player& p);
    // Stand an out-of-play (sent-off / arena-parked) man off the field. Single
    // source of truth for WHERE — three sites re-park him (init, kickoff, and
    // the per-tick sweep) and they must agree.
    void parkOffPitch(Player& p) const;
    // ══════════════════════════════════════════════════════════════════════════
    // PlayerRuntime — what the engine tracks about whoever is standing in a SLOT
    // ══════════════════════════════════════════════════════════════════════════
    // Player is the person; this is the slot. Everything here was a separate
    // std::array<...,22> until the fields were counted: ten of them, all with the
    // same lifetime, all needing to be wiped together when a substitute takes the
    // slot. Nothing said so, so substituteSlot cleared exactly one of the ten and
    // a substitute inherited the other nine (measured: 35% of substitutions
    // arrived carrying live state — see 304c68d).
    //
    // As one record, "this slot has a new man" is `runtime[id] = {}`: complete by
    // construction, and it stays complete when the next field is added here. That
    // is the whole reason for the struct — not tidiness.
    struct PlayerRuntime {
        DuelTimers duel;
        LungeDash  lungeDash;
        int    yellowCards = 0;
        // Round-30 (arena audit D5): fouls conceded, used ONLY by the arena
        // repeat-offender damping in resolveTackleFoul (11v11 never reads it).
        int    arenaFouls = 0;
        double firstTouchUntilMs = 0.0;
        double controlStartMs = -1e9;   // Round-37: the tick THIS player last gained control (set in collectBall) — the panic-clear first-touch grace reads it
        double knockAheadCooldownUntil = 0.0;
        double lastTurnoverWinMs = 0.0;
        int    lastReceiveFrom = -1;   // -1 = nobody; initWithSeed used to fill() this
        double lastReceiveMs = 0.0;
        // Law 11 'gaining an advantage': whether THIS SLOT was in an offside
        // position when the current shot was struck. Armed as a whole-squad
        // snapshot at each shot (engine_shot.cpp shootBall / engine_gk.cpp) but stored
        // per slot, because a substitute must not inherit the flag.
        bool   offsideAtShot = false;
    };
    std::array<PlayerRuntime, 22> runtime = {};
    // NOT in the record, deliberately: pStats (below) is per-slot too, but it
    // cannot simply be wiped when a substitute arrives — that would erase the
    // starter's contribution rather than attribute it. substituteSlot hands it to
    // the substitution record first, then clears it. See the note on pStats.


    // Per-SLOT, and a match can put two men in a slot — so substituteSlot hands
    // the departing player's line to SubstitutionRecord::outTally and resets this,
    // and the slot's remaining line is reported under the arrival's name. Before
    // that, seed 151 @90min credited three of its seven goals to the wrong player
    // (H8 Maldini, on at 62', got Neymar's 57' goal; A19 Toure got Robben's 4';
    // A20 Cannavaro got Ronaldo's 50') — the same slot-vs-person root cause as the
    // replay-viewer mislabelling fixed in c117b7a.
    std::array<PlayerTally, 22> pStats = {};
    // Assist chain: who last fed this slot a completed pass, and when.
    // When this player last WON possession off the opponent (intercept/clean
    // tackle). A fresh windfall high up opens the aggressive menu — long pot
    // shot / hard forward drive (owner, seed 111 1:13: Messi intercepted 31m
    // out, feinted backward, was dispossessed 2.3s later).
    // Is this man inside his securing window right now? (Strict `<` so the zero
    // initialiser can never read as "securing" on the kickoff tick.)
    [[nodiscard]] bool securing(int id) const {
        return id >= 0 && id < 22 && state.clockMs < runtime[id].duel.secureUntilMs;
    }
    // Carried-ball control-offset direction memory (seed 437 0:59: the offset
    // swung ~95deg in 3 ticks around the carrier, stepping the glued ball at
    // the full converge cap — a 337px/s phantom that rendered as a teleport
    // around an opponent's body). The offset now rotates at a bounded rate.
    double carryOffDx = 1.0, carryOffDy = 0.0;
    Telemetry telemetry;
    // Law 13-17 double-touch: the restart taker (FK/corner/throw/goal kick/
    // penalty/kickoff) may not touch again until another player has. Enforced
    // by prevention (the engine's referee idiom): set at release, cleared on
    // any other player's touch. -1 = nobody restricted.
    int restartRetouchBlockedId = -1;
    // Law 11 'gaining an advantage': offside snapshot at the SHOT — a teammate
    // in an offside position when the shot was struck may not play the rebound
    // (post/bar/keeper). Mirror of pendingPass.offsideAtPass for shots.
    Team shotTeam = Team::Home;
    bool shotSnapshotLive = false;
    // Locked-body ricochet memory, RESTART ATTRIBUTION ONLY (Law 17 audit: a
    // real ricochet off a contest-locked defender's legs that ran behind his
    // own line restarted as a goal kick because lastToucher deliberately isn't
    // updated there). Never consulted for possession or offside.
    Team lastRicochetTeam = Team::Home;
    double lastRicochetMs = -1e9;
    // Law 12 back-pass: the keeper holding a ball deliberately KICKED to him
    // by a teammate is feet-only — no protected hold, no hold choreography,
    // no from-hands punt. Set at collect, cleared at release/next collect.
    bool gkHoldFeetOnly = false;
    // Carry touch texture (micro audit #1: the dribbled ball sat at a
    // mathematically constant offset — welded to the foot, zero touches).
    // Tracks distance traveled since the last knock so the control offset
    // breathes: push ahead at each stride-touch, close up in between.
    int    carryTouchCarrier = -1;
    double carryTouchTravel = 0.0, carryLastPx = 0.0, carryLastPy = 0.0;
    // Keeper-distribution choreography latch (set per tick in fixedUpdate):
    // while a GK holds the ball in his box, goal-kick shapes own everyone's
    // targets and executeAction defers (see the anti-swarm tombstone).
    bool keeperHoldChoreo = false;
    // Own-corner-concession census: last DELIBERATE outfield kick (pass/clear),
    // so awardCorner can flag a corner gifted by the conceder's own boot.
    double lastDeliberateKickMs = -1e9;
    int lastDeliberateKickToucher = -1;
    // Goal-source tagging: the most recent restart RELEASE (kick actually taken).
    double lastRestartReleaseMs = -1e9;
    SetPiece lastRestartReleaseType = SetPiece::None;
    void creditGoal(int scorerId);
    SetPieceState setPiece;
    AdvantageState advantage;

    double prevBallX = 525, prevBallY = 340;
    double prevBallVx = 0, prevBallVy = 0;
    int prevControllerId = -1;
    int ballImpulseGraceTicks = 0;
    // Quick-transition window: for ~400ms after a LIVE turnover the defence is
    // unset, so reward fast vertical passes + forward runs to manufacture
    // counters and 1v1s (end-to-end excitement; breakaway finishes also feed the
    // first-touch keeper wrong-foot). Pure clock+controller function — no rng.
    double transitionUntilMs = 0.0;
    Team transitionLastCtrlTeam = Team::Home;
    bool transitionHadCtrl = false;
    ShotTracking shot;
    PendingSave pendingSave;
    void resolvePendingSave();
    void applySaveOutcome(Player& gk, int shooterId, double reach);
    // Keeper claims an aerial cross in his box: catch / punch / tip-for-corner,
    // keyed on handling. claimD is the slant distance (incl. z) at commit.
    void resolveCrossClaim(Player& gk, double claimD);
    // USERWATCH B: situational keeper distribution tempo — the hold time before the keeper
    // releases, keyed on score + clock + pressure (rush chasing/late, hold leading/seeing-out/
    // unpressured) instead of the old uniform GK_DISTRIBUTE_MS.
    double gkDistributeMs(const Player& gk) const;
    // Gaylord seam (16:48): engine id of the designated taker for this set-piece type on this
    // team (fk/corner/pen/long_throw_taker directive), or -1 => default position-based pick.
    int designatedTakerFor(SetPiece type, Team team);
    GKMonitor goalKickMonitor;
    bool renderFacingInit = false;
    // First touch: after gaining a moving ball an outfielder must settle it
    // before he can play a deliberate pass — without this, ~1/3 of passes
    // were instant one-touch redirects of near-shot-speed balls into measured
    // passes, which reads as physically impossible. Scales with incoming pace.
    [[nodiscard]] bool inFirstTouch(int id) const {
        return id >= 0 && id < 22 && runtime[id].firstTouchUntilMs > state.clockMs;
    }
    // Authoritative per-tick velocity: positions are sampled before any
    // movement, and every player's vx/vy is recomputed from true displacement
    // AFTER all movement phases (separation, carrier, GK). Mid-tick writers
    // left stationary/separated players reporting full-sprint velocity, which
    // drove on-screen moonwalk and 180-degree facing snaps.
    std::array<double, 22> velSampleX = {};
    std::array<double, 22> velSampleY = {};
    void sampleVelocityOrigins() { for (auto& p : state.players) { velSampleX[p.id] = p.x; velSampleY[p.id] = p.y; } }
    void finalizeVelocities(double secs) {
        if (secs < 1e-4) return;
        for (auto& p : state.players) {
            // Round-23 (carrier burst): a lunge-dash player is moved by the
            // fixedUpdate dash loop BEFORE velocity origins are sampled, so his
            // dash displacement is invisible here and would finalize to 0 (the
            // "velocity reads 0 all burst" bug). The dash loop already wrote his
            // truthful per-tick velocity — keep it.
            if (runtime[p.id].lungeDash.remainPx > 0.0 || runtime[p.id].lungeDash.doneMs == state.clockMs) continue;
            p.vx = (p.x - velSampleX[p.id]) / secs; p.vy = (p.y - velSampleY[p.id]) / secs;
        }
    }
    int receiverShieldTargetId = -1, receiverShieldedPlayerId = -1;
    double receiverShieldUntil = 0;
    double activeShieldUntil[22] = {0};   // carrier actively shielding + working a pass angle: tackle RESISTANCE (not the receive-grace immunity)
    PendingPass pendingPass;
    ActiveKnockAhead activeKnockAhead;
    LooseOrigin lastLooseOrigin = LooseOrigin::None;
    int woodworkCooldown = 0;   // W1: ticks to skip the woodwork check after a hit so the rebound clears the band (no re-collision / stick)
    std::vector<VisualEvent> visualEvents;
    RecentPass qRecentPassVal;
    RecentPass* qRecentPass() { return &qRecentPassVal; }
    [[nodiscard]] Team teamInPossession() const { return state.ball.lastTouchTeam; }
    std::array<ConfigDelta, 2> dialOverride{};
    std::array<TeamTactics, 2> teamTactics{};
    [[nodiscard]] Config configFor(Team team) const {
        Config c = baseConfig[teamIndex(team)];
        const ConfigDelta& dv = dialOverride[team==Team::Home ? 0 : 1];
        c.aggression += dv.aggression; c.passingDirectness += dv.passingDirectness;
        c.overlapFrequency += dv.overlapFrequency; c.midfieldFreedom += dv.midfieldFreedom;
        c.defensiveLineHeight += dv.defensiveLineHeight;
        // Score-state tactics: a side chasing the game late pushes — higher
        // line, more aggression, more directness; a side protecting a lead
        // drops off. Pure function of score+clock, so determinism holds.
        int diff = team==Team::Home ? state.homeScore - state.awayScore : state.awayScore - state.homeScore;
        double minLeft = (matchDurationMs - state.clockMs) / 60000.0;
        if (diff < 0 && minLeft < 20.0) {
            double urgency = clamp((20.0 - minLeft) / 20.0, 0.0, 1.0) * std::min(-diff, 2);
            c.aggression += 14.0 * urgency;
            c.defensiveLineHeight += 12.0 * urgency;
            c.passingDirectness += 13.0 * urgency;
        } else if (diff > 0 && minLeft < 22.0) {
            // E4 (game-state realism): a side protecting a lead drops off EARLIER and deeper as the
            // lead grows + the clock runs down — was a FLAT -8/-12 only inside 15min, so a 1-0 side
            // at 70' sat neutral and invited the comeback. Scaled like the chasing push but gentler
            // (a winning team manages the game, it doesn't panic). Pure score+clock, determinism holds.
            double protect = clamp((22.0 - minLeft) / 22.0, 0.0, 1.0) * (0.7 + 0.3 * clamp((double)(diff - 1), 0.0, 2.0));
            c.aggression -= 12.0 * protect;
            c.defensiveLineHeight -= 16.0 * protect;
            c.passingDirectness -= 7.0 * protect;
        }
        c.aggression = clamp(c.aggression, 0.0, 100.0);
        c.passingDirectness = clamp(c.passingDirectness, 0.0, 100.0);
        c.overlapFrequency = clamp(c.overlapFrequency, 0.0, 100.0);
        c.midfieldFreedom = clamp(c.midfieldFreedom, 0.0, 100.0);
        c.defensiveLineHeight = clamp(c.defensiveLineHeight, 0.0, 100.0);
        return c;
    }
    [[nodiscard]] double offsideLineFor(Team t) const;
    [[nodiscard]] double midlineFor(Team t) const;   // opp central-midfield avg x (top of the pocket; drift_into_pocket)
    [[nodiscard]] bool checkOffside(const Player& receiver, const Player& passer) const;
    void awardOffsideFreeKick(Team defTeam, const Player& offsidePlayer);
    [[nodiscard]] bool isOffsideTarget(const Player& passer, const Player& receiver) const;
    [[nodiscard]] bool isOffsideTargetPerceived(const Player& passer, const Player& receiver) const;
    std::array<AgentTeamAssignment, 22> assignmentByPlayer = {};
    std::array<AssignLock, 22> assignLock = {};
    [[nodiscard]] AgentTeamAssignment* assignmentFor(int playerId) {
        if (playerId < 0 || playerId >= 22 || assignmentByPlayer[playerId].role == DefensiveTask::None) return nullptr;
        return &assignmentByPlayer[playerId];
    }
    [[nodiscard]] const AgentTeamAssignment* assignmentFor(int playerId) const {
        if (playerId < 0 || playerId >= 22 || assignmentByPlayer[playerId].role == DefensiveTask::None) return nullptr;
        return &assignmentByPlayer[playerId];
    }
    [[nodiscard]] PlayerAI* agentFor(const Player& p);
    [[nodiscard]] const PlayerAI* agentFor(const Player& p) const;
    [[nodiscard]] Player* findGK(Team team);
    [[nodiscard]] const Player* findGK(Team team) const;
    [[nodiscard]] SmallVector<Player*, 11> nearPlayers(Player& p, double range);
    [[nodiscard]] Player* findNearestOutfieldPlayer(Team team, double x, double y);
    [[nodiscard]] bool isCarrierShielded(int playerId) const { return receiverShieldedPlayerId==playerId&&state.clockMs<receiverShieldUntil; }
    [[nodiscard]] bool isActiveShield(int playerId) const { return playerId>=0&&playerId<22&&state.clockMs<activeShieldUntil[playerId]; }
    void markActiveShield(int playerId){ if(playerId>=0&&playerId<22) activeShieldUntil[playerId]=state.clockMs+220.0; }
    bool canContestBall(Player& player);
    // True if an active outfield opponent is within `radius` of the keeper —
    // a crowded keeper is likelier to punch/parry than gather cleanly.
    [[nodiscard]] bool gkUnderPressure(const Player& gk, double radius) const;
    [[nodiscard]] bool canKnockBallAhead(int playerId) const {
        return !activeKnockAhead.active && runtime[playerId].knockAheadCooldownUntil <= state.clockMs;
    }
    [[nodiscard]] bool isActiveKnockAheadRunner(int playerId) const { return activeKnockAhead.active&&activeKnockAhead.playerId==playerId; }

    // ── Actions ──

    bool knockBallAhead(Player&, double, double);
    void resolveKnockAhead(Player* collector, const std::string& stopped = "");
    void emitEvent(const std::string&, double, double, int=-1, int=-1, bool traceOnly=false, bool ownGoal=false,
                   const std::string& outName={}, const std::string& inName={});
    [[nodiscard]] NearestOpp nearestOpponentTo(const Player& c) const;
    // The one way a dead ball leaves the taker's foot — see engine_setpiece.cpp.
    void releaseRestartBall(Player& holder, double dx, double dy, double d,
                            double speed, double lift, double reboundBlockMs = 600.0);
    void blockReboundFor(int playerId, double ms);
    void recordBallImpulse();
    void beginTrackedPass(Player& from, Player& to, bool isCross = false, bool isThrough = false, bool isCutback = false, bool isClear = false);
    bool resolvePendingPass(Player& receiver);
    // resolvePendingPass pipeline helpers — the two halves of its header branch
    // and the ledger tail. Each is internal to that resolution; nothing else in
    // the engine may call them.
    bool resolveHeaderClearance(Player& receiver, double deliverySpeed);
    bool resolveAttackingHeader(Player& receiver, double fd, double gx, double shotDistance);
    void recordPassOutcome(Player& receiver);
    void auditStuckCarrier(double sdt);
    // FOOTY_BLOBDEBUG=1: stderr-log each 6+-players-in-50px knot with every
    // member's chosen action/purpose — the attribution the crowding ticket
    // needs (blob probe showed balanced 3v3 knots; WHY each man is there is
    // invisible in traces). Env-gated; default off = byte-identical.
    void auditBlobPurposes();
    // Carry-glue convergence bookkeeping: updateControlledBall runs 2-3x per
    // tick (phase glue + intra-move re-anchors) — the capped step toward the
    // control offset must apply ONCE per tick or receptions double-step.
    double glueStepDoneMs = -1;
    void updateTeamAssignments();
    void assignDefensiveRoles(Team team, Player& carrier);
    // Wake the in-possession team's off-ball runners: designate up to 3 attacking
    // roles (RunAhead/InsideRun/Overlap/AdvanceMidfield) so the dormant assignment-
    // gated pass bonuses + run-target overrides fire. Pure geometry, no rng (except
    // the passer's misjudgement of a run in behind, below).
    void assignAttackingRoles(Team team, Player& carrier);
    // Round-57: a forward sprinting off the last defender's shoulder, one per side at a time.
    struct BreakRun {
        int runnerId = -1;
        double endMs = 0.0;       // he gives it up at this time
        double nextMs = 0.0;      // no new run before this
        double y = 0.0;           // the hole he runs through
        double misjudge = 0.0;    // how far the passer's eye is out on this one (+: he looks more onside than he is)
        int count = 0;
    };
    std::array<BreakRun, 2> breakRun{};
    [[nodiscard]] bool isBreaking(int id) const {
        return id >= 0 && (breakRun[0].runnerId == id || breakRun[1].runnerId == id);
    }
    void updateBreakRun(Team team, const Player& carrier, double line);
    void setAssignment(Player& player, DefensiveTask role, double x, double y, int opponentId=-1);
    SmallVector<DefenseContext::Rated, 12> rankDefenders(Team team, Player& carrier);
    void assignPrimaryPress(DefenseContext& ctx, Player& carrier);
    void assignSecondaryPress(DefenseContext& ctx, Player& carrier);
    void assignShotLane(DefenseContext& ctx, Player& carrier);
    void assignCrossLane(DefenseContext& ctx, Player& carrier);
    void assignCoverRoles(DefenseContext& ctx, Player& carrier);
    void assignMidfieldScreen(DefenseContext& ctx, Player& carrier);
    void assignCloseDown(DefenseContext& ctx, Player& carrier);
    SmallVector<DefenseContext::Threat, 12> identifyThreats(DefenseContext& ctx, Player& carrier);
    void assignThreatMarking(DefenseContext& ctx, Player& carrier);
    void assignBoxProtection(DefenseContext& ctx, Player& carrier);
    void assignDefensiveLine(DefenseContext& ctx, Player& carrier);
    void auditTacticalCoverage(Player& carrier);
    void auditCredibleShotWindow(const Player& player, double distance, double angleDeg,
                                 int pressureCount, const std::string& choiceType);

    [[nodiscard]] double goalOpeningAngleDeg(double x, double y, double gx) const;
    // Round-48: who stands on the shooter's line to goal within SHOT_LANE_NEAR_PX?
    // 0 = nobody, 1 = a team-mate, 2 = an opponent (keepers excluded: saving it is their job).
    [[nodiscard]] int shotLaneBody(const Player& shooter) const;

    void placeBallForRelease(Player& kicker, double dx, double dy, double maxOffset=CONTROL_DIST+BALL_R+4.0);
    void passBallTo(Player& f, Player& t);
    void applyWhipDelivery(double dist, double speed, double goalX, double curlMin, double curlRange, const Player* crosser = nullptr, double flightS = 0.0);
    bool passBallTo(Player& f, Player& t, bool throughBall, bool lob, const PassSelectionAudit* selectionAudit, bool secure = false);
    void forcePassTo(Player& f, Player& t, const PassSelectionAudit*);
    // Round-29: one pass grader for every forced-release exit path (and the
    // resolveChoice floor). See the rubric comment at the definition.
    [[nodiscard]] double gradePass(const Player& f, const Player& t, double* pCompleteOut = nullptr) const;
    Player* bestGradedReceiver(const Player& f, double maxDist, double floor, double* gradeOut = nullptr);
    void hoofClearToSpace(Player& f);
    bool attemptTackle(Player& tackler, Player& carrier, double extraReach = 0.0);
    void resolveTackleFoul(Player& tackler, Player& carrier, bool fromBehind, bool cynical, double boxFoulScale);
    // attemptTackle pipeline helpers. Its 60-line geometry prologue has NO clean
    // seam — every local it builds stays live to the end (cuts.py: no
    // function-scope cut under 10 live locals) — so only the phases that own
    // their state came out: the commit threshold, the lunge step, and the two
    // terminal outcomes.
    [[nodiscard]] double tackleCommitBar(const Player& tackler, const Player& carrier) const;
    void commitLungeDash(Player& tackler);
    void completeTackleWin(Player& tackler, Player& carrier);
    void spillTackleLoose(Player& tackler, Player& carrier, double angle,
                          double outcomeRoll, double carrierSpeed);
    // headerFinish / firstTimeFinish describe HOW this shot is being struck, and
    // are the ONLY source of that truth. Round-31: they used to be inferred from
    // the decaying Player::crossCollected / Player::firstTouchFinish markers,
    // which overloaded "this man just collected a cross" with "this shot is a
    // header" — see the tombstone in shootBall().
    void shootBall(Player& s, const ShotSelectionAudit* selectionAudit,
                   bool headerFinish = false, bool firstTimeFinish = false);
    bool collectBall(Player& c, const std::string&, double allowedDist);
    // Round-36: cache the direction a fresh possession-winner should settle into
    // for `windowMs` (see secureDirX/Y above). `beatenId` is the man he took it
    // off — the tackled carrier, or the last opposing toucher on an interception
    // / loose-ball recovery. Inert in arenaMode by design.
    //
    // TOMBSTONE — do NOT re-tread the density-GRADIENT variant. It was built and
    // falsified: aiming the secure direction down the local density gradient hit
    // its own target exactly (grad-alignment 54.6% -> 85.1%) and still moved
    // nothing that matters — density around the ball at +700ms unchanged (1.44),
    // re-loss within 2s on tackle wins got WORSE (22.3% -> 25.8%), and tackle
    // attempts breached the 640/90 ceiling at 647.6/90. Away-from-beaten (below)
    // is the form that survived every constraint.
    void noteRegain(const Player& winner, int beatenId, double windowMs);

    // ── Quality flag logging ──
    template<typename...A> void logQualityFlag(QualityFlag flag, A&&...) { stats.recordQualityFlag(flag); }
    template<typename...A> void logQualityFlag(const std::string& tag, A&&...) { stats.recordQualityFlag(qualityFlagFromStr(tag)); }
    template<typename...A> void captureDecisionMoment(const std::string&, A&&...) { stats.recordDecisionMoment(); }
    template<typename...A> void logPlayerDecision(A&&...) { stats.recordPlayerDecision(); }
    void notePreventedStaleGrab(Player&) { stats.recordStaleGrabPrevented(); }
    void noteTaskSelection(Player&, DefensiveTask role) { stats.recordTaskSelection(role); }
    std::array<DirectiveBias, 22> directiveBias = {};
    size_t directiveTimelineIdx = 0;
    // get_forward/sit_deep relocate a player's formation ANCHOR (homeX) up or
    // down the pitch — every positioning candidate keys off homeX, so the whole
    // shape (attacking base AND defensive station) moves coherently. We snapshot
    // the kickoff anchors once, then each tick rebuild homeX = base + fd*shift so
    // dropping a directive restores the original station. Pure clock function.
    // homeX = forward/back anchor (get_forward/sit_deep); homeY = lateral anchor
    // (stay_wide/come_inside/stay_central). Both snapshotted once, rebuilt each
    // tick from the base so a lapsed directive springs back to station.
    std::array<double, 22> baseHomeX = {};
    std::array<double, 22> baseHomeY = {};
    bool baseHomeXCaptured = false;
    void applyDirectives();
    // Do this directive's time window and score condition hold for that side now?
    [[nodiscard]] bool directiveInForce(const Directive& d, Team team) const;

    void createHomeTeam();
    void createAwayTeam();
    void buildTeam(Team team, const RosterOverride& ro, const double* defHX);
    Player mkPlayer(int id, Team t, Role r, double hx, double hy);
    void reassignAgent(Player& p, Role r);   // mid-match role change: swap the player's role-AI
    void update(double dM);
    void fixedUpdate(double sdt);
    void fixedUpdateTick(double sdt);   // the tick proper; fixedUpdate wraps it (see updateRenderFacing)
    void updateRenderFacing();          // render-only facing low-pass; every tick, every phase
    void tickAgents(double sdt, bool ic);
    bool initialized_ = false;   // one-shot guard: GameEngine is one-match-per-instance (initWithSeed)
    void cacheBallState();
    void updatePlayerAnimations(double sdt);
    void updatePossessionTracking(double sdt);
    void trackCarrierPossession(Player* c, double sdt);
    // Round-43: the id of the opponent who has this carrier jockey-locked, or -1.
    [[nodiscard]] int jockeyLockEscort(const Player& carrier) const;
    void detectSimulationFreeze(double sdt);
    void updateSetPiecePhase(double sdt, double sec);
    void capRestartMovement(double sdt);
    int restartCappedLastTick = 0;   // Round-44: how many men capRestartMovement had to hold back on the previous tick
    // The restart-choreography half of updateSetPiecePhase: walk the taker in,
    // arrange wall and support, fire the release.
    void runSetPieceChoreography(Team spTeam, double sdt, double sec);
    void placeTakerForRestart(Player& taker, bool releaseSpot, double sdt);
    void enforceRestartDistance(double sdt);
    void driveRestartApproach(double sdt, double sec);
    void populateThrowInSupport(Team spTeam);
    void updateKickoffPhase(double sdt);
    int  stageKickoffFormation(Team t);   // position-only staging; returns the taker's id
    void halfTimeWalk(double sdt);        // scripted, rng-free stroll to the H2 spots
    void updateOpenPlayPhase(double sdt, double sec);
    void kickoffTap();
    void releaseSetPiece();
    void releaseGoalKick(Player& holder);
    void releaseGoalkeeperDistribution(Player& holder);
    void releaseCornerKick(Player& holder);
    void releaseThrowIn(Player& holder);

    // ── Physics ──
    void applyBallPhysics(double s);
    void clampBallPosition();
    // Chase aid: forward-simulate the ball (drag/gravity/bounce, no bodies) to
    // where it will actually be tAhead seconds out — see engine_physics.cpp.
    void predictBallPos(double tAhead, double& outX, double& outY) const;
    // Round-60: where the man a pass is meant for takes it (engine_physics.cpp).
    void receptionPoint(const Player& r, double& outX, double& outY);
    struct Reception { int toId = -1, fromId = -1; double aimX = 0.0, aimY = 0.0; } reception;
    // Round-61: the last pass, and how many in a row before it went straight back between the same two.
    struct Rally { int fromId = -1, toId = -1, returns = 0; } rally, rallyBefore;   // rallyBefore: without the pass now on its way
    void countRally(int fromId, int toId);
    void flagOddities(double jumpDist, double flightDist);
    std::array<double, 22> forwardPastLineMs = {};   // Round-62: how long each forward has stood beyond the last defender
    int kickoffPassTo = -1;                          // Round-62: whom the kick-off is meant for, until somebody has it
    void flagStaticCorner(const Player& taker);
    double longCarry(int id) const;   // Round-60: 0..1, how overdue the man on the ball is
    struct PossessionSpell { bool active = false, won = false; Team team = Team::Home; double sinceMs = 0.0; } possessionSpell;
    bool checkGoal();
    bool checkWoodwork();
    bool checkOutOfPlay();
    bool tryCutbackFirstTimeFinish(double bs);
    bool tryKeeperLooseGather(double bs);
    bool tryKeeperCrossClaim();
    Player* findBallContact(double sec, double& contactRadius);
    void resolveBallContact(double sec);
    bool tryIntendedReceiverMeet(double bs);
    void checkBallPlayerCollision(double);
    void collectBall(Player& c);
    void updateControlledBall(double secs);
    void moveBallCarrier(double sdt);
    void separateTeammates(double sdt);
    void updateGK(double sdt);
    void updateOneGK(Player& gk, double secs);
    void tryGKSave();
    void awardThrowIn(Team lastTouchTeam, double y);
    void awardSetPiece(SetPiece t, Team tm);
    void awardCorner(Team attackingTeam, bool atHomeEnd, double y);
    void updateGoalKickMonitor();
    // Round-49: which team the OFF-BALL SHAPE treats as in possession. Lags the raw
    // controller flag by SHAPE_POSSESSION_SETTLE_MS; ignores loose balls; immediate
    // on restarts and keeper control. Read only by scorePositioning — tackling,
    // chasing and pressing keep reacting to the raw flag.
    Team shapePossession = Team::Home;
    Team shapeCandidate = Team::Home;
    double shapeCandidateSinceMs = 0.0;
    void updateShapePossession();

};
