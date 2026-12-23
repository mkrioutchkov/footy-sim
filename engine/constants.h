#pragma once
#include <cmath>
#include <string_view>
#include <array>
#include "types.h"

// ── Pi ──
inline constexpr double PI = 3.141592653589793;

// ── Pitch geometry ──
inline constexpr double PITCH_W   = 1050.0;
inline constexpr double PITCH_H   = 680.0;
inline constexpr double GOAL_W    = 73.0;
inline constexpr double GOAL_H    = 24.0;
inline constexpr double HOME_GOAL_X = 0.0;
inline constexpr double AWAY_GOAL_X = PITCH_W;
inline constexpr double HALF_X    = PITCH_W / 2.0;

// ── Entity radii ──
inline constexpr double PLAYER_R  = 12.0;
inline constexpr double BALL_R    = 4.5;

// ── Speed ──
inline constexpr double SPEED_RUN     = 52.0;
inline constexpr double SPEED_SPRINT  = 68.0;
inline constexpr double MAX_PLAYER_SPEED = 50.0;
// ── Approach-damping ceilings (agent_movement.cpp) ────────────────────────────
// The commanded speed is baseSpeed * df, where df is the distance term: it damps
// the last stride into a target and OVERRUNS when the target is far. Round-34
// found the two ceilings were never compared: committed pursuit was pinned at
// df = 1.0 while an off-ball mover with a target > 180px away got 1.5, so
// SPEED_SPRINT * 1.0 = 68 lost to SPEED_RUN * 1.5 = 78 — committing to a chase
// made you 13% SLOWER than a team-mate ambling toward a far spot. Name both
// ceilings and assert the gear ordering at compile time so it cannot silently
// invert again when either constant is retuned.
// The pursuit ceiling is 1.25, not the off-ball 1.5, and the number is measured
// rather than assumed. Handing pursuit the full 1.5 overrun DOES fix the
// ordering (sprint-gear commanded p95 49.8 -> 69.3 px/s, 24 seeds x 90 min) but
// it puts 8.74% of open-play frames above 5.5 m/s against a real 4-6%, with the
// >7 m/s band up 0.13 -> 1.43%: that is not a sprint, that is a rocket. At 1.25
// the band lands at 6.4% with the >7 m/s tail FLAT (0.13 -> 0.16%), i.e. the
// growth is entirely players sprinting rather than flying. The floor cannot go
// much lower: at 1.15 the two gears tie and the per-seed ordering invariant is
// violated on 7 of 8 seeds.
inline constexpr double MOVE_DF_MAX_OFFBALL = 1.5;
// Round-52: the same ceiling while his side has the ball. With men who can no longer stop dead on
// a run, 1.5 had attackers arriving in the box faster than defenders could turn: shots +5.3 a match
// over 24x30min, against +1.0 at 1.1.
inline constexpr double MOVE_DF_MAX_ATTACK  = 1.1;
inline constexpr double MOVE_DF_MAX_PURSUIT = 1.25;
static_assert(SPEED_SPRINT * MOVE_DF_MAX_PURSUIT >= SPEED_RUN * MOVE_DF_MAX_OFFBALL,
              "gear inversion: a committed pursuer must never command less pace "
              "than an off-ball mover running to a distant target");
// Round-34: ceiling on the post-goal walk-in step (engine.cpp updateKickoffPhase).
// The lerp-to-arrive opens at distance/hold, so the far dot glided at 49 km/h for
// nearly the whole hold. SPEED_RUN is the engine's own run gear and sits strictly
// below the 5.5 m/s line the restart-phase speed census is judged on.
inline constexpr double KICKOFF_WALK_SPEED = SPEED_RUN;
// Post-goal hold. Widened 9s -> 17s alongside the cap above: the measured 99th
// percentile distance-to-spot is 750px and the observed max 881px, so a capped
// walk needs >= 17s to still arrive at KICKOFF_WALK_SPEED and leave the terminal
// snap a no-op (that snap was an 80px teleport before the walk-in was
// introduced). 52 x 17 = 884px of reach; anything beyond it is handled by the
// per-dot pace floor in GameEngine::kickoff, so arrival is guaranteed either way.
// Precedent: round-23 grew the arena hold 3s -> 6s for exactly this reason when
// the walk was added. Arena keeps its ARENA_RESTART_SCALE.
inline constexpr double POST_GOAL_HOLD_MS = 17000.0;
// ── Round-52: momentum v4 (agent_movement.cpp applyMovement, engine_carry.cpp moveBallCarrier) ──
// Every man's velocity follows his command under an acceleration limit: committed, idle, or on the
// ball. Off the ball a man in pursuit is a little sharper than one holding shape. The numbers are
// above a real sprinter's (6-8 m/s2) because an agent re-plans several times a second.
inline constexpr double MOVE_ACCEL_PURSUIT  = 160.0;   // px/s2: chase, press, tackle, recovery sprint, box burst
inline constexpr double MOVE_ACCEL_SHAPE    = 140.0;   // px/s2: everyone else off the ball
inline constexpr double MOVE_BRAKE_MUL      = 1.5;     // slowing down is quicker than speeding up
inline constexpr double MOVE_ARRIVE_BRAKE   = 0.8;     // share of the accel he plans to brake with on arrival
inline constexpr double MOVE_ARRIVED_PX     = 2.0;     // this near, and slower than MOVE_ARRIVED_SPEED, he has arrived
inline constexpr double MOVE_ARRIVED_SPEED  = 14.0;
inline constexpr double MOVE_TRACK_JUMP_PX  = 3.0;     // a target that moves further than this in a tick was re-chosen, not followed
inline constexpr double MOVE_TRACK_SMOOTH   = 0.2;     // per tick, on the measured speed of the target he follows
inline constexpr double CARRY_ACCEL         = 140.0;   // px/s2: the man on the ball, and his turn (rate <= accel / speed)
inline constexpr double CARRY_BRAKE_MUL     = 1.8;
inline constexpr double CARRY_ENTRY_SPEED_MAX = SPEED_SPRINT * 1.25;   // Round-55: momentum brought into a carry. A velocity read back off a position correction (a man clamped back inside the touchline: 29 m/s) is not one he ran at
inline constexpr double CARRY_TURN_BACK_MIN = 0.35;    // share of his pace kept while he turns right round
// Tackle lunge dash pace: the committed closing step toward the ball plays out
// at this speed instead of the old single-tick snap (~900px/s, seed 305 0:09).
// 170 -> 120 (seed 111 0:56 + 13:10: 2.5x sprint still read as "an unrealistic
// rapid burst of speed to win the ball" — 120 is a hard step, not a teleport).
inline constexpr double LUNGE_DASH_SPEED = 120.0;

// ── Free-kick RUN-UP (owner: "free kicks especially shot ones should have run ups") ──
// The old choreography stood the taker ~14px off the ball for the WHOLE hold and
// then launched the kick the instant the timer hit 0 — a standing-start poke, no
// approach. Now he waits a few steps BEHIND the ball along the strike axis for the
// bulk of the hold, then in the last RUNUP_LEAD_MS he accelerates THROUGH it and
// the kick releases the moment he arrives ("strikes as he arrives"). Pace is
// explosive-but-human, well under the 250px/s OffBallOverspeed line.
inline constexpr double RUNUP_LEAD_MS     = 900.0;  // window (before the scheduled release) when the approach begins
inline constexpr double RUNUP_DASH_SPEED  = 80.0;   // Round-55: 132 -> 80 (13 m/s was visible as a slide; 8 still covers the longest run-up inside RUNUP_LEAD_MS). Approach pace, px/s — was an explosive burst (above the LUNGE_DASH_SPEED=120 tackle-dash, but capped at the RUNUP_STRIKE_MAX strike ceiling below)
inline constexpr double RUNUP_STRIKE_MAX   = 180.0;  // hard ceiling on the run-up strike-tick step (px/s) — a human stride into the ball, never a sprint-teleport onto it
inline constexpr double RUNUP_DIST_SHOT   = 52.0;   // ~4-5 steps back for a direct-shot free kick
inline constexpr double RUNUP_DIST_PASS   = 30.0;   // compact ~2-step approach for a short-pass free kick
inline constexpr double RUNUP_SIDE_OFFSET = 18.0;   // lateral offset of a SHOOTING run-up — the angled curler's approach
inline constexpr double RUNUP_OVERRUN     = 10.0;   // the dash target sits just BEYOND the ball so he strikes through it
inline constexpr double RUNUP_STRIKE_DIST = 8.0;    // he's "on the ball" — bring the release forward to this moment

// ── Short corner (owner, seed-111 replay @1:47: "5 is completely free [near the
// corner]... really a blue player perhaps 11 should be coming closer but as is i
// think more likely a short corner would be taken here") ──
// The taker plays the SHORT ball infield instead of the whip ONLY when a teammate
// is GENUINELY FREE by the flag (geometry gates below), and even then only a
// MINORITY of the time — the whipped delivery stays the norm. See releaseCornerKick
// (engine_setpiece.cpp) for the attack side and setPiecePositioning's defending
// Corner branch (agent_setpiece.cpp) for the short-lane cover.
inline constexpr double SHORT_CORNER_NEAR_R    = 130.0;  // a short option must stand within this of the corner spot
inline constexpr double SHORT_CORNER_MIN_R     = 40.0;   // ...but not on top of the taker (min radius from the flag)
inline constexpr double SHORT_CORNER_FREE_D    = 60.0;   // "genuinely free": his nearest defender must be beyond this
inline constexpr double SHORT_CORNER_PROB      = 0.55;   // minority tie-break AMONG free-man corners (whip stays the norm)
inline constexpr double SHORT_CORNER_LURK_R    = 140.0;  // defence: attackers this close to the spot are lurking a short option
inline constexpr double SHORT_CORNER_COVER_R   = 101.5;  // defence: cover sits here on the lane — JUST outside the 91.5px ring (LAW)
inline constexpr double SHORT_CORNER_COMMIT_R  = 120.0;  // defence: only a spare mid ALREADY this near the short RECEIVER can step across to
                                                         // mark him — no marker at hand ⇒ that corner goes uncovered and the short stays
                                                         // live. Probe-tuned (seeds 101-116, 25min): 130px→3.7%, 120px→13.2%, 110px→20.4%.

// ── Ball speed / physics ──
// 2026-07-02 audit ("passes look weird"): base 136/slope 0.105 makes launch
// speed near-UNIFORM — an 18px tap leaves the boot at 96% the speed of a
// 200px ball, so short passes zip and arrive hot (0.03-0.4s flights). A real
// gradient (92 + d*0.28, long-pass-anchored) was A/B'd at 48 paired seeds and
// HARD-FAILED: pass% 83.7->77.9, intercepts +43% — the completion calibration
// (lane-intercept reach `perp < 16+55t`, slow-collect gates) is anchored to
// THIS speed profile; slower rolls live too long under those radii. Fixing
// the zip needs a COUPLED re-anchor of speed + intercept/collect geometry —
// don't touch these two alone.
inline constexpr double PASS_SPEED_BASE = 136.0;
inline constexpr double PASS_SPEED_DIST = 0.105;
inline constexpr double SHOT_SPEED_BASE = 285.0;
// Out-of-bounds restarts: the ball keeps rolling out for up to this long
// before being placed at the spot (corner arc / touchline / goal-kick spot) —
// it used to teleport mid-flight the tick it crossed the line.
inline constexpr double OUT_BALL_GLIDE_MS = 700.0;
inline constexpr double BALL_FRICTION  = 0.70;
// Airborne drag base — MUCH lighter than rolling friction. The single 0.70
// constant doubled as air drag, shedding 30%/s of an airborne ball's pace
// (real air drag at cross pace loses ~20% over a whole second and collapses
// as speed drops). That constant-rate decay while vz stayed perfectly
// ballistic made every arc steepen and "stall and sink at a certain position"
// (watched replay: lofted balls "sink a fair bit"). 0.93/s ~= the real
// end-of-flight drag rate.
inline constexpr double BALL_AIR_DRAG  = 0.93;
inline constexpr double GRAVITY        = 500.0;
// §weather v2 WIND: a seed-derived per-match wind vector accelerates AIRBORNE balls laterally.
// Height-gated (h = min(z/WIND_HEIGHT_REF, 1)) so ground passes are immune -> passPct protected.
// t^2-scaling is emergent + free: a 2.5s long ball drifts ~12x a 0.7s cross. Tune via a paired agg.
inline constexpr double WIND_ACCEL_BASE   = 6.0;   // min per-match wind accel (units/s^2) — dialed back from 10 (adversarial review: 16-seed onTarget +25% breached the >20% "too strong" line)
inline constexpr double WIND_ACCEL_RANGE  = 5.0;   // +0..range (seed-derived) -> mag 6..11 (subtler; holds passPct, pulls the onTarget swing under threshold)
inline constexpr double WIND_HEIGHT_REF   = 24.0;  // z (= GOAL_H) at/above which wind is full

// ── Interaction distances ──
inline constexpr double TACKLE_RANGE   = 24.0;
inline constexpr double OFFSIDE_TOLERANCE = 1.0;
inline constexpr double COLLECT_DIST   = 8.0;
inline constexpr double INTENDED_COLLECT_DIST = 26.0;
inline constexpr double CONTROL_DIST   = 12.0;
// Max distance the ball may be repositioned in one tick at kick release;
// keeps release placement from reading as a teleport across the kicker's body.
inline constexpr double BALL_RELEASE_MAX_STEP = 6.0;   // was 14: every launch popped ~1m off the boot (micro audit #2 — median 9.7px overshoot, clustering at the 14px cap)
inline constexpr double PLAYER_AWARE_RANGE = 120.0;
inline constexpr double SHOOT_MIN_DIST = 100.0;
inline constexpr double SHOOT_MAX_DIST = 340.0;
inline constexpr double PENALTY_AREA_W = 165.0;
inline constexpr double PENALTY_AREA_H = 403.0;
inline constexpr double GK_RUSH_DIST   = 200.0;
inline constexpr double GK_LOOSE_COLLECT_DIST = 34.0;
inline constexpr double GK_LOOSE_COLLECT_FAST_DIST = 24.0;
inline constexpr double SEPARATION_DIST = 38.0;

// ── Timing ──
inline constexpr double FIXED_DT       = 16.667;
inline constexpr double MATCH_DURATION  = 90.0 * 60.0 * 1000.0;
inline constexpr double HALF_DURATION   = 45.0 * 60.0 * 1000.0;
inline constexpr double THIRD_1         = PITCH_W / 3.0;       // 350
inline constexpr double THIRD_2         = 2.0 * PITCH_W / 3.0; // 700

// A LOOSE ball left uncollected (nobody assigned to chase it — e.g. parked in a
// corner) otherwise sits dead forever: the half-end whistle needs the ball OUT
// of the final third, so a dead ball in a final third hangs the match to the
// +5:00 hard cap (some matches never even reach half-time). detectSimulationFreeze
// watches a stationary loose ball and, after this long, hands it to the nearest player.
inline constexpr double LOOSE_BALL_STALL_MS    = 3000.0;
inline constexpr double LOOSE_BALL_STALL_SPEED = 24.0;   // px/s below which a loose ball counts as 'at rest'
// How much closer the nearest OUTFIELDER has to get before the watch re-arms —
// the "somebody is actually coming for it" test. Was a bare 5.0 in engine_audit.
inline constexpr double LOOSE_BALL_CLOSING_EPS = 5.0;    // px of approach that counts as a live chase
// Round-21 (take-on audit) COMMIT 4b: a defender beaten by a take-on is off-balance
// for this long — a two-stage stun applied to his pursuit pace (see agent_movement).
inline constexpr double BEATEN_SLOW_TOTAL_MS = 1100.0;   // total off-balance window
inline constexpr double BEATEN_SLOW_HARD_MS  = 250.0;    // first stage (planted/wrong-footed, 0.25x); then 0.55x
// A half must not overrun announced added time indefinitely — a persistent
// final-third camp would otherwise starve the !inFinalThird whistle. Blow the
// whistle this far past announced added time regardless of where the ball is.
inline constexpr double ADDED_TIME_MAX_OVERRUN_MS = 120000.0;

// ── Utility ──
constexpr auto clamp(double v, double lo, double hi) -> double { return v < lo ? lo : v > hi ? hi : v; }
constexpr auto clampRange(double v, double a, double b) -> double { return clamp(v, std::min(a, b), std::max(a, b)); }
constexpr auto lerp(double a, double b, double t) -> double { return a + (b - a) * t; }
constexpr auto clampToPitchX(double x, double margin = 5.0) -> double { return clamp(x, margin, PITCH_W - margin); }
constexpr auto clampToPitchY(double y, double margin = 5.0) -> double { return clamp(y, margin, PITCH_H - margin); }
inline auto dist(double ax, double ay, double bx, double by) -> double {
    double dx = ax - bx, dy = ay - by;
    return std::sqrt(dx * dx + dy * dy);
}
constexpr auto attrFactor(double attr) -> double { return attr / 100.0; }
// staminaFrac: current/max stamina in [0,1]. 1.0 = fresh (decision gates are a
// no-op at kickoff), falls as the tank empties so late-game execution degrades
// (pass/shot/foul accuracy + first-touch settle). Deterministic scalar — adds
// NO rng; the gates multiply existing values so the RNG stream is byte-identical.
constexpr auto staminaFrac(double stamina) -> double { return clamp(stamina / 100.0, 0.0, 1.0); }
constexpr auto fdFor(Team team) -> double { return team == Team::Home ? 1.0 : -1.0; }
inline double goalXFor(Team team) { return team == Team::Home ? AWAY_GOAL_X : HOME_GOAL_X; }
inline double ownGoalXFor(Team team) { return team == Team::Home ? HOME_GOAL_X : AWAY_GOAL_X; }

// ── Stamina ──
inline constexpr double STAMINA_DRAIN_SPRINT  = 0.014;
inline constexpr double STAMINA_DRAIN_MOVE    = 0.020;    // base match-fatigue rate: a working player tires TOWARD the floor (FATIGUE_FINDING)
inline constexpr double STAMINA_MATCH_FLOOR   = 50.0;    // a working player never drains below this in-match (above the 0.35 speed-threshold) → no crash, speed stays dormant, only the decision gates bite; a fitter player floors higher
inline constexpr double STAMINA_RECOVER       = 0.012;
inline constexpr double STAMINA_SLOW_THRESHOLD = 0.35;

// ── Dribble speed tiers ──
inline constexpr double DRIBBLE_CLOSE_SPEED  = SPEED_SPRINT * 0.58;
inline constexpr double DRIBBLE_MEDIUM_SPEED = SPEED_RUN;
inline constexpr double DRIBBLE_FAST_SPEED   = SPEED_SPRINT * 0.95;
inline constexpr double DRIBBLE_KNOCK_SPEED_ADVANTAGE = -25.0;
inline constexpr double DRIBBLE_KNOCK_OFFSET = CONTROL_DIST + BALL_R + 5.0;
// The opener off a kickoff is a controlled carry for this window — never a
// blind knock-ahead into the man in front (Round-23 "kickoff mugging").
inline constexpr double POST_KICKOFF_CARRY_MS = 1500.0;

// ── Collect ──
inline constexpr double COLLECT_SPEED_MAX       = 80.0;
inline constexpr double INTENDED_COLLECT_BONUS   = 1.8;

// ── Pressure / detection ──
inline constexpr double PRESSURE_RANGE          = 58.0;
inline constexpr double STUCK_CARRIER_MOVE_THRESHOLD = 42.0;
inline constexpr double STUCK_CARRIER_TIMEOUT_MS = 4200.0;
// Defense goes to full protection (max marking, box guards, post guards)
// well before the box — 240 only triggered once the line was already beaten.
inline constexpr double DANGER_ZONE_DIST        = 330.0;
inline constexpr double PRESS_COMMIT_MAX_DIST   = 145.0;

// ── Pass scoring ──
// (old pass-completion-probability / turnover / pass-scoring weight constants
//  removed — dead after the pass-decision rework; the live pass geometry below stays.)
inline constexpr double PASS_MIN_DISTANCE       = 58.0;   // Round-20: 42 -> 58 (4.2m -> 5.8m) to cut the sub-6m ping-pong that inflated pass volume
inline constexpr double PASS_MAX_DISTANCE       = 550.0;
inline constexpr double PASS_MAX_DISTANCE_KEEPER = 455.0;
inline constexpr double PASS_DIST_NORMALIZATION = 850.0;
inline constexpr double PASS_BLOCKER_PERP       = 36.0;
inline constexpr double PASS_BLOCKER_PERP_OUTLET = 34.0;
inline constexpr double PASS_RECEIVER_PRESS_MAX = 45.0;
inline constexpr double PASS_TOUCHLINE_TRAPPED  = 90.0;
inline constexpr double BLOCKER_PERP_FREEKICK   = 42.0;
inline constexpr double BLOCKER_PERP_THROWIN     = 32.0;
inline constexpr double BLOCKER_PERP_GK_DIST     = 44.0;
inline constexpr double CARRIER_PRESSURE_RANGE   = 70.0;
inline constexpr double CARRIER_PRESSURE_COUNT_DIST = 48.0;

// ── Shot scoring ──
// (old shot-floor + shot-distance-band scoring constants removed — dead after the
//  shot-quality rework; the live acute-angle thresholds below stay.)
inline constexpr double SHOT_ANGLE_ACUTE_THRESH  = 7.5;
inline constexpr double SHOT_ACUTE_SOFT_THRESH   = 8.0;
inline constexpr double SHOT_ACUTE_HARD_THRESH    = 7.0;

// ── Chase ──
inline constexpr double PRE_CONTACT_CHASE_REACH = 36.4;

// ── Whipped deliveries (deliberate crosses + corners) ──
// These are the dials calibrated 2026-06-12: cut-out/misjudge govern how
// often a whip survives the box, the speed pair governs how it looks.
// User (watching fixture 2241): "crosses fly in too fast." 10px=1m, so 360-560 px/s was 36-56 m/s
// — a real driven cross is ~25-35 m/s and 56 m/s was absurd. Pulled to ~30-42 m/s (300-420 px/s).
// Calibrated to real cross pace (1 px/s = 0.36 km/h). Box deliveries were
// launching at 103-137 km/h — hard-SHOT speed; real crosses are 50-80 km/h,
// the hardest driven ~90. These land box crosses at ~88-108 km/h (top of the
// driven band, ~20% slower than before) rather than one-stepping to the
// floated band, which history says craters headed-goal output.
inline constexpr double CROSS_DRIVE_SPEED_BASE   = 220.0;
inline constexpr double CROSS_DRIVE_SPEED_PER_PX = 0.32;
inline constexpr double CROSS_DRIVE_SPEED_MIN    = 245.0;
inline constexpr double CROSS_DRIVE_SPEED_MAX    = 320.0;
inline constexpr double CROSS_DIP_TARGET_Z       = 18.0;  // ball height at arrival
inline constexpr double CROSS_CURL_MIN           = 0.27;  // rad/s — more visible whip on crosses + FK-crosses (was 0.20)
inline constexpr double CROSS_CURL_RANGE         = 0.21;  // (was 0.17). Pre-rot scales with curl -> aim preserved.
// ── Round-31: the aerial long ball ──
// A pass struck at least this far, that is not a cross, is a genuine LOFTED
// delivery: it must be contested in the AIR (aerial duel + second ball) rather
// than sailing untouchable over everyone to be collected off the deck.
// Distance-selective by construction, which is what keeps it clear of the
// r24/r25 quadratic-trim tombstone — short and medium passing is not touched.
inline constexpr double AERIAL_LONG_BALL_DIST = 300.0;
// The cut-out duel used to arm only above 300px/s. A corner arrives at ~250,
// so EVERY corner delivery was cut out deterministically by the first defender
// on the flight line (17 of 21 aerial first contacts won by a defender) and
// corner conversion collapsed to ~0%. Arm the duel at any genuine delivery
// pace; the pace PENALTY below still keeps a driven ball harder to cut out.
inline constexpr double CROSS_CUTOUT_MIN_SPEED = 210.0;
inline constexpr double CROSS_CUTOUT_PACE_REF  = 300.0;  // pace above which cutting out gets harder
inline constexpr double CROSS_CUTOUT_BASE        = 0.40;  // defender cut-out duel (0.28 -> 0.40: real defenses win first contact on ~50% of crosses. 0.48 was A/B'd and REJECTED: harder cut-outs just feed loose-ball box chaos — goals ROSE to 3.30 and headed share bounced back)
inline constexpr double CROSS_CUTOUT_SKILL       = 0.28;
inline constexpr double CROSS_MEET_BASE          = 0.55;  // runner timing roll
inline constexpr double CROSS_MEET_SKILL         = 0.30;

// ── Penalties ──
inline constexpr double PENALTY_SPOT_FROM_GOAL   = 110.0;
inline constexpr double PENALTY_SAVE_BASE        = 0.16;  // keeper is guessing
inline constexpr double PENALTY_SAVE_SKILL       = 0.10;
inline constexpr double PENALTY_SCOOP_CHANCE     = 0.10;
// A shot that beat the save roll but passes within arm's reach of him. Round-52: 0.80 -> 0.20. At
// 0.80 this WAS the keeper: the roll sat on its floor at every range (see tryGKSave) and he made
// four saves in five here, as likely from 8m as from 25m.
inline constexpr double SHOT_SCOOP_CHANCE        = 0.20;

// ── GK save-roll bounds ──
// The old computed save-model inputs (MIN_SPEED, MAX_GOAL_DIST, SKILL_*,
// REACTION_*, PLACEMENT_*, SPEED_*, BASE) were removed: dead since the keeper
// became a physical tracker (he saves by reaching/collecting, not a placement
// roll). Only the final clamp(roll, MIN, MAX) survives in engine_gk.
inline constexpr double GK_SAVE_MIN             = 0.09;   // 0.05->0.09: even a wrong-footed keeper gets a boot/fingertip to some
// Save-ROLL ceiling. NOTE: measured a near-no-op on goal rate — the keeper saves
// mostly by physically COLLECTING the ball (the tracker), not this roll, so this
// is NOT the scoring throttle. Kept named (was a stray 0.84 literal in engine_gk).
inline constexpr double GK_SAVE_MAX             = 0.94;   // Round-54: 0.90 -> 0.94. Round-52: 0.76 -> 0.90, now that only a set keeper with time to react gets near it
// ── Round-52: what he can reach ── saveChance = sqrt(cover) * (GK_SAVE_COVER_W + GK_SAVE_REACT_W * react).
// cover: how much of his reach is left over once he is at the ball, measured where it PASSES HIM.
// react: 0 with GK_REACT_T0 seconds of flight, 1 with GK_REACT_T1; it also rations the dive.
inline constexpr double GK_REACT_T0             = 0.08;
inline constexpr double GK_REACT_T1             = 0.50;
inline constexpr double GK_SAVE_COVER_W         = 0.86;   // Round-54: 0.72 -> 0.86. Shots straight at him from ~10m were saved 46% of the time. 1.0 was A/B'd too and changes nothing more: reach, not this weight, decides the rest
inline constexpr double GK_SAVE_REACT_W         = 0.75;
// ── Round-52: where he stands ── (engine_gk.cpp updateOneGK)
inline constexpr double GK_STAND_DEPTH_FRAC     = 0.24;   // off his line, as a share of the ball's distance: 4m out for a 16m shot (was 0.52: 8-9m)
inline constexpr double GK_STAND_DEPTH_MIN      = 12.0;
inline constexpr double GK_STAND_LATERAL_MAX    = 30.0;   // a wide ball draws him in towards his line, never outside his posts (half a goal is 36.6)
inline constexpr double GK_SET_SPEED            = 62.0;   // px/s, times his speed attribute: he moves his feet when he is out of position
inline constexpr double GK_SET_RANGE            = 300.0;  // ...with the ball this near his goal
inline constexpr double GK_RUSH_STRIDE          = 25.0;   // coming out for a man, he aims this far ahead along the shot line
inline constexpr double GK_RUSH_CLAIM_DIST      = 45.0;   // this near a loose ball he goes straight at it
inline constexpr double GK_RUSH_LOOKAHEAD_S     = 0.35;
inline constexpr double GK_RUSH_RACE_MARGIN_S   = 0.10;   // he goes for a ball unless an opponent is this much nearer to it in time
inline constexpr double GK_RACE_OPPONENT_SPEED  = 60.0;
// "He should have saved that" — the saveChance gate on shot.preventable, as a
// FRACTION of the roll ceiling rather than an absolute. The test in engine_gk
// used to read `saveChance >= 0.90`, an absolute written against an implicit
// [0,1] scale; saveChance is clamp()ed to [GK_SAVE_MIN, GK_SAVE_MAX] just above
// the test and the only later write (the penalty path) LOWERS it, so 0.90 was
// structurally unreachable and preventableGoals reported 0 for every match ever
// simulated. Keyed off the ceiling it survives a re-tune of GK_SAVE_MAX.
// 0.95 measured, not guessed: over 30 matches @90min (seeds 101-130, 498 save
// rolls) 16 rolls passed the other three clauses, and their saveChance splits
// into a top group of 3 (0.730/0.760/0.760 — all at 185px/s, a shot speed one
// unit off the census minimum, with 1.1-1.8s of flight: gentle balls at him)
// and a body from 0.366 to 0.608. GK_SAVE_MAX*0.95 = 0.722 lands in the widest
// gap in that distribution and selects exactly the unambiguous group. Expect a
// rare flag (~0.03/match at 90min) — a genuine howler should be rare.
inline constexpr double GK_PREVENTABLE_SAVE_FRAC = 0.95;
inline constexpr double GK_CATCH_HANDLING_BASE  = 0.22;
// ── Realistic reach envelope (10px = 1m) ── replaces the flat isotropic circle.
// A keeper has a short STANDING reach but can EXTEND into a dive; a dive covers
// ground over TIME, so a fast shot far from his set line beats him, and a lofted
// ball adds a vertical cost he often can't pay. Centre/slow shots stay easy.
inline constexpr double GK_STAND_REACH    = PLAYER_R + BALL_R + 7.0;  // ~23.5px standing arm reach
// Dive reach re-based (13/13 -> 17/16): at 13+13·hand the keeper's total
// envelope (stand 23.5 + dive ≤26) barely covered typical shot placement
// (34-44px off his line), so `reachCover` sat near zero and saveChance hit the
// clamp FLOOR on most dive rolls — the save model's coefficients were dead
// dials (a +0.05 base buff changed literally nothing across 20 matches). Real
// keepers cover ~3m of lateral dive; 17+16·hand ≈ 25-33px dive + 23.5 stand.
inline constexpr double GK_MAX_DIVE_BASE  = 17.0;   // full lateral dive (base). NOTE round-7: 17->20 (+18->skill)
                                                    // was A/B'd as a volume compensator and measured INERT on
                                                    // goals (6.30 vs 6.38/90) — marginal reach doesn't reclaim
                                                    // clean corner strikes. The volume lever must be upstream.
inline constexpr double GK_MAX_DIVE_SKILL = 16.0;   // ...+ up to this with handling
inline constexpr double GK_STAND_Z        = 8.0;    // free vertical reach (px) before height costs him
inline constexpr double GK_Z_WEIGHT       = 1.35;   // going UP is slow/expensive vs going sideways
inline constexpr double GK_CATCH_HANDLING_WEIGHT = 0.38;
// (old GK_CATCH_SPEED_* and GK_PARRY_SPEED_* model constants removed — dead since
//  the catch/parry outcome became handling-keyed in the keeper rework.)
// Hold after a clean catch before distributing — 250ms read as a pinball, and
// 950ms was still a hot-potato keeper. Real keepers hold 3-6s (bounce, scan,
// step up); 2000ms base × the game-state multipliers in gkDistributeMs lands
// 0.9-4.2s. Part of the restart-pacing pass toward realistic in-play time.
inline constexpr double GK_DISTRIBUTE_MS        = 2000.0;
// Max time the keeper will HOLD waiting for a clean lane before he stops
// stalling and just plays the best ball he has (or hoofs it). Sits well under
// the stuck-carrier watchdog (STUCK_CARRIER_TIMEOUT_MS*0.65 = 2730ms) so the
// keeper distributes himself instead of being force-passed as a "stuck carrier".
inline constexpr double GK_MAX_HOLD_MS          = 1800.0;

// Round-21 (arena audit): a 2-a-side duel doesn't need 11v11's restart-hold
// budgets (wall setup, box crowds forming) — those hold two players still for
// seconds and left even freeze-free arena matches ~40% non-action. Scale the
// set-piece action-timer budgets DOWN in arenaMode only (FK 7s->~2.5s, corner
// 4s->~1.4s, throw 4s->~1.4s). 11v11 is untouched (the factor is exactly 1.0).
inline constexpr double ARENA_RESTART_SCALE     = 0.35;

// Round-30 (arena generality): the largest small-sided side the arena can
// field — outfielders PER SIDE, so 10 is a full 11-a-side team. The engine
// keeps a real shape for every value in [1, ARENA_MAX_OUTFIELDERS]; anything
// outside it is rejected at the command line instead of silently collapsing
// to a 1v1 (the pre-round-30 parser accepted only the single characters
// '1'..'3' and ran "--arena 7" as a 1v1 with no diagnostic).
inline constexpr int    ARENA_MAX_OUTFIELDERS   = 10;

// Round-30 (arena audit D3): the arena keeper's punt is aimed at the outlet's
// LED position, but it is still a long ball played into space, not a pass to
// feet — dropped exactly on the receiver it becomes a 50/50 with his marker on
// the spot (measured at 1v1: fouls 46->124/90, tackles 372->1198/90). Land it
// this far BEYOND the lead point so the receiver runs onto it with a head
// start. The pre-round-30 launch was effectively a fixed ~575px carry, i.e. an
// uncontrollable ~275px overshoot; this is the calibrated version of that idea.
inline constexpr double ARENA_PUNT_RUN_ON       = 120.0;
// ...and it is still a CLEARANCE: a keeper does not roll it 250px into his own
// half to a man with a marker on his shoulder. Solving the range exactly did
// that (1v1 corners 6.8->63/90 — the short punt was turned over on the edge of
// the box, over and over). Never launch it shorter than this.
inline constexpr double ARENA_PUNT_MIN_RANGE    = 420.0;
// Lateral offset of the arena punt target, off the punt axis and away from the
// receiver's nearest opponent — the ball is played into space beside him, not
// onto his toes, and the delivery stops tracing one centre-line corridor.
inline constexpr double ARENA_PUNT_SPACE        = 90.0;

// ── Goal-kick long-distribution mix ── even a possession side mixes in a
// longer distribution to a target man rather than ALWAYS playing out short
// (watched replay seed 105: goal kicks were taken short unrealistically
// often). When a real advanced outlet exists and the keeper isn't being
// pressed into a rushed short escape, launch it long this fraction of the
// time. A genuine mix, not every kick.
inline constexpr double GK_LONG_MIX_PROB        = 0.30;
inline constexpr double GK_LONG_TARGET_MIN_PROG = 470.0; // outlet past halfway

// ── GK cross-claim (keeper commands his box) ──
// A claim is a save of the DELIVERY: the keeper attacks an aerial cross that
// nobody won in his 6-yard zone. Reuses catch/punch/tip physics — there is NO
// central live drop (a reverted "spill" scored less than the wide parry it
// replaced, because defenders mop up central drops). The z-band spans the full
// aerial range [AERIAL_HEIGHT, HEADER_MAX_HEIGHT]; below it, low/ground balls
// stay with the scoop/first-touch paths. The striker still gets first refusal
// (the intended-receiver/dueler block runs before the claim gate).
inline constexpr double GK_CLAIM_DEPTH       = 78.0;   // max |ball.x - ownGoalX| (~6-yd box +a touch)
inline constexpr double GK_CLAIM_HALF_W      = 95.0;   // max |ball.y - PITCH_H/2| (goal corridor)
inline constexpr double GK_CLAIM_MIN_Z       = 20.0;   // floor: at AERIAL_HEIGHT
inline constexpr double GK_CLAIM_MAX_Z       = 64.0;   // ceiling: full aerial range (= HEADER_MAX_HEIGHT)
inline constexpr double GK_CLAIM_REACH_Z     = 34.0;   // jump-and-hands reach height
inline constexpr double GK_CLAIM_RADIUS      = 44.0;   // slant commit reach (incl. z) — a keeper reaching/jumping
inline constexpr double GK_CLAIM_BASE        = 0.36;   // catch base
inline constexpr double GK_CLAIM_SKILL       = 0.40;   // handling weight
inline constexpr double GK_CLAIM_REACH_BONUS = 0.18;   // got-there-early comfort weight
inline constexpr double GK_CLAIM_CROWD_PEN   = 0.22;   // pressure penalty
inline constexpr double GK_CLAIM_PACE_FALL   = 560.0;  // pace penalty divisor
inline constexpr double GK_CLAIM_MIN         = 0.10;
inline constexpr double GK_CLAIM_MAX         = 0.88;
inline constexpr double GK_CLAIM_CROWD_DIST  = 40.0;   // opponent-in-airspace radius
inline constexpr double GK_CLAIM_PACE_PUNCH  = 320.0;  // above this, force a punch over a finesse hold

// ── Tackle ── (the old tackle-outcome model — TACKLE_BASE/SKILL_WEIGHT/
// CARRIER_CONTROL/CONTROL_BASE/CONTROL_MAX — was removed as dead after the rework;
// only the live foul-probability constants remain.)
inline constexpr double TACKLE_FOUL_FROM_BEHIND = 0.265;  // Round-57: 0.32 -> 0.265, men hold the ball longer and tackles rose a third. Round-53: 0.19 -> 0.32, tackles fell from ~426 to ~286 once pressed men could pass. Round-51: 0.11 -> 0.19. Set when committed tackles ran ~700-830/90; Rounds 24-39 cut them to ~415 and fouls fell with them to ~11.6/match (real ~21)
inline constexpr double TACKLE_FOUL_NORMAL      = 0.12;   // Round-57: 0.145 -> 0.12, the same re-anchoring. Round-53: 0.085 -> 0.145, the same re-anchoring. Round-51: 0.048 -> 0.085, re-anchored to the post-Round-39 tackle volume (see FROM_BEHIND)
// Deliberate (cynical) foul: the last man, beaten on a transition break OUTSIDE
// the box, hauls the carrier down to stop the counter — a yellow, never a
// penalty (the band starts beyond the box, so the award path is always a free
// kick). Folds into the existing foul/card draws (no new rng call site).
inline constexpr double CYNICAL_FOUL_DRIVE      = 0.50;   // carrier breaking clearly toward our goal
inline constexpr double CYNICAL_BAND_NEAR       = PENALTY_AREA_W * 1.2;  // never in/near the box (penalty guard)
inline constexpr double CYNICAL_BAND_FAR        = 375.0;  // a genuine break in the approach band, not from deep
inline constexpr double CYNICAL_MIN_SPEED       = 18.0;   // moving with it, not a standing duel
inline constexpr double CYNICAL_LASTMAN_LATERAL = 175.0;  // truly the last man (cover lane → goalSideCover==0 ~ a clear break)
inline constexpr double CYNICAL_FOUL_PROB       = 0.80;   // a committed cynical challenge is a deliberate foul
inline constexpr double CYNICAL_CARD            = 0.55;   // a professional foul is usually bookable

// ── Aerial / collision ──
inline constexpr double AERIAL_HEIGHT           = 20.0;
inline constexpr double HEADER_MIN_HEIGHT       = 16.0;
inline constexpr double HEADER_MAX_HEIGHT       = 64.0;
inline constexpr double HEADER_MIN_DELIVERY_DIST = 115.0;
inline constexpr double HEADER_MIN_SPEED        = 75.0;
// Aerial meet as a z-aware reach SPHERE (not a horizontal cylinder). A header
// reaches up to ~2.2m of contact height and ~2.0m horizontally; a low control
// reaches the floor at ~1.8m. The old flat cylinder let a runner "head" a
// cross from ~3-4m / chest height — the ghost mid-air deflection.
inline constexpr double HEADER_REACH_Z          = 22.0;  // leap contact height (~2.2m)
inline constexpr double MEET_REACH_HEAD         = 20.0;  // horizontal head-meet reach (~2.0m)
inline constexpr double MEET_REACH_GROUND       = 18.0;  // horizontal low/ground control reach (~1.8m)
inline constexpr double GROUND_MEET_MAX_Z       = 12.0;  // a ground control needs the ball at/below shin-knee

// ── Ball-player collision ──
inline constexpr double COLLISION_DAMP_SAME_TEAM  = 0.18;
inline constexpr double COLLISION_DAMP_OPPONENT   = 0.36;
inline constexpr double COLLISION_GLANCE_SAME     = 0.02;
inline constexpr double COLLISION_GLANCE_OPPONENT = 0.045;
inline constexpr double COLLISION_REFLECT_FACTOR  = 1.3;
inline constexpr double COLLISION_SPEED_THRESH    = 130.0;
inline constexpr double COLLISION_FAST_CONTACT    = 80.0;
// A fast loose ball driven through an opponent's body is a reaction duel:
// block chance falls off with pace so a hard ball can still beat a defender.
inline constexpr double LOOSE_BLOCK_BASE          = 0.52;
inline constexpr double LOOSE_BLOCK_SKILL         = 0.30;
inline constexpr double LOOSE_BLOCK_SPEED_FALLOFF = 480.0;
inline constexpr double INTENDED_NEARBY_DIST      = 70.0;
inline constexpr double INTENDED_PASS_SPEED_LIMIT = 220.0;
inline constexpr double PING_PONG_WINDOW_MS       = 300.0;

// ── Shot error ──
inline constexpr double SHOT_ERROR_FLOOR        = 12.0;
inline constexpr double SHOT_ERROR_BASE         = 11.0;
inline constexpr double SHOT_ERROR_SKILL        = 44.0;
inline constexpr double SHOT_ERROR_CLOSE_PRESSURE_NORMAL = 28.0;
inline constexpr double SHOT_ERROR_PRESSURE_NORMAL = 34.0;
inline constexpr double SHOT_ERROR_ANGLE        = 40.0;
inline constexpr double SHOT_ERROR_DISTANCE     = 26.0;
inline constexpr double SHOT_ERROR_LONG_RANGE   = 58.0;
inline constexpr double SHOT_ERROR_LANE_CROSS   = 52.0;
inline constexpr double SHOT_ERROR_LANE_NORMAL  = 58.0;
inline constexpr double SHOT_ERROR_PRESSURE_CROSS = 38.0;
inline constexpr double SHOT_ERROR_CLOSE_PRESSURE_CROSS = 30.0;
// Round-31: the crowd terms above (pressure + close-pressure + lane blockers)
// used to sum LINEARLY and without a ceiling. SHOT_ERROR_CROWD_SAT is the
// asymptote of their saturating sum — one defender still costs nearly the raw
// price, the fourth costs almost nothing extra. SHOT_ERROR_CAP_CLOSE/FAR bound
// the TOTAL spread by range (ramped over 60→220px): the accuracy floor that
// keeps a six-yard chance in traffic finishable. FAR is deliberately loose
// enough to be inert on genuine long shots — this is a box fix, not a
// long-range buff.
inline constexpr double SHOT_ERROR_CROWD_SAT   = 85.0;
inline constexpr double SHOT_ERROR_CAP_CLOSE   = 62.0;
inline constexpr double SHOT_ERROR_CAP_FAR     = 270.0;

// ── Perception ──
inline constexpr double PERCEPTION_CONE_NEAR    = PI / 3.0;
inline constexpr double PERCEPTION_CONE_DEFENDER = PI / 2.0;
// Cone-test guard bands (perceive). The test `nd < CONE` is decided on cos(nd)
// instead of nd, because cos is strictly decreasing on [0, PI]: cos(nd) above
// cos(CONE - SLACK) proves nd < CONE, and cos(nd) below cos(CONE + SLACK)
// proves nd >= CONE. cos(nd) is the unit dot product, which costs three flops
// against an atan2 call. SLACK is 1e-7 rad — eight orders of magnitude above
// the ~1e-15 error in either the dot product or the atan2, and the resulting
// gap in cosine (sin(CONE) * SLACK/2, i.e. >= 4e-8) dwarfs it just as far — so
// a candidate inside a band CANNOT be one the atan2 would have decided the
// other way. A candidate that survives BOTH bands (within 1e-7 rad of the cone
// edge) falls through to the original atan2 expression, so wherever the two
// formulations could conceivably disagree the atan2 still arbitrates.
inline constexpr double PERCEPTION_CONE_SLACK   = 1e-7;
inline const double PERCEPTION_COS_NEAR_IN      = std::cos(PERCEPTION_CONE_NEAR - PERCEPTION_CONE_SLACK);
inline const double PERCEPTION_COS_NEAR_OUT     = std::cos(PERCEPTION_CONE_NEAR + PERCEPTION_CONE_SLACK);
inline const double PERCEPTION_COS_DEFENDER_IN  = std::cos(PERCEPTION_CONE_DEFENDER - PERCEPTION_CONE_SLACK);
inline const double PERCEPTION_COS_DEFENDER_OUT = std::cos(PERCEPTION_CONE_DEFENDER + PERCEPTION_CONE_SLACK);
inline constexpr double PERCEPTION_NEAR_BALL    = 40.0;
inline constexpr double PERCEPTION_PRESSURE_DIST = 60.0;

// Panic-clearance side tests (considerPanicClearance): how far BEHIND the
// facing half-plane a body may sit and still count as pressure — a shoulder
// at his hip is pressure; a trail chaser a metre further back is not.
inline constexpr double PANIC_REAR_SHOULDER_PX = 12.0;

// Same discipline for updateFacing's "am I turning INTO my run line?" test,
// which compares two |wrap(facing - moveAngle)| values and reads neither. It
// is decided on the two facings' projections onto the velocity (the cosines
// of the same two angles, scaled by the speed), and the shortcut only fires
// when those projections are separated by more than this fraction of the
// speed — six orders above the ~1e-15 rounding on either side of the
// comparison. Anything closer falls back to the original atan2 pair.
inline constexpr double FACING_PROJ_SLACK       = 1e-9;

// ── Agent decision thresholds ──
inline constexpr double MIN_FALLBACK_SCORE      = 0.15;

// ── Carrier support (movement) ──
inline constexpr double SUPPORT_CARRIER_CLEAR_DIST   = 58.0;
inline constexpr double SUPPORT_CARRIER_PUSH_FORCE   = 70.0;
inline constexpr double SUPPORT_CARRIER_FORWARD_BIAS = 12.0;
inline constexpr double SUPPORT_CARRIER_LANE_BIAS    = 18.0;

// ── Ball speed thresholds for chase/recovery ──
inline constexpr double RECOVERY_BALL_SPEED_MAX  = 95.0;
inline constexpr double SELF_LOOSE_TOUCH_SPEED   = 90.0;
inline constexpr double SELF_LOOSE_TOUCH_DIST    = 85.0;

// ── Tackle proximity ──
inline constexpr double TACKLE_CLOSE_BOOST_RANGE = TACKLE_RANGE + 10.0;
inline constexpr double TACKLE_ZONE_MAX          = TACKLE_RANGE + 30.0;

// ── Goal proximity zones ──
inline constexpr double NEAR_GOAL_DIST           = 220.0;
inline constexpr double CLOSE_GOAL_DIST          = 120.0;
inline constexpr double PERIMETER_GOAL_DIST      = 150.0;
inline constexpr double WIDE_DANGER_DIST         = 250.0;
inline constexpr double EMERGENCY_BOX_DIST       = 230.0;

// ── Touchline proximity ──
inline constexpr double TOUCHLINE_PROXIMITY      = 85.0;

// ── Dribble behaviour ──
inline constexpr double DRIBBLE_DENSITY_RADIUS   = 80.0;
inline constexpr double DRIBBLE_EDGE_MARGIN      = 60.0;
inline constexpr double DRIBBLE_EVADE_DIST       = 50.0;
inline constexpr double DRIBBLE_SPACE_BONUS_DIST = 100.0;
inline constexpr double DRIBBLE_TIGHT_DIST       = 30.0;
inline constexpr int DRIBBLE_STUCK_HOLD_TICKS = 60;
inline constexpr int DRIBBLE_STUCK_SEVERE     = 180;

// ── Positioning ball distance zones ──
inline constexpr double POS_BALL_FAR_DIST        = 150.0;
inline constexpr double POS_BALL_VERY_FAR_DIST   = 250.0;
inline constexpr double POS_RECENT_PASS_DIST     = 250.0;
inline constexpr double POS_OPPONENT_TRACK_DIST  = 200.0;

// ── Timing / cooldowns ──
inline constexpr double GK_SAVE_MIN_BALL_SPEED  = 100.0;

// ── Round-42: protection must outlast the decision lock ──
// A man who has just taken the ball is briefly unable to act (gather / settle
// stun) and briefly protected from challenge (receiver shield). The two were set
// independently and the lock was the longer, so every adjacent opponent's
// challenge was in effect queued and landed on the first tick the shield lapsed,
// before the man on the ball had been allowed a decision.
inline constexpr double REGAIN_SHIELD_MS         = 450.0;  // interception / loose ball won off the opposition: parity with the Round-39 tackle-win shield
inline constexpr double TACKLE_WIN_SHIELD_MS     = 600.0;  // the 400ms tackle-win gather + one release window (was 450: 50ms of free decision under protection)
inline constexpr double REGAIN_MARKER_DIST       = 45.0;   // an opponent this close to a regain means the first decision comes now, not after the calm settle
inline constexpr double DEEP_RECEIVE_PROGRESS    = PITCH_W * 0.36;   // own territory where being robbed on the first touch is a shot (the keeper-recycle zone)
inline constexpr double DEEP_RECEIVE_MARKER_DIST = 60.0;   // a marker within 6m of a deep reception: hurry the touch and cover it
inline constexpr int    HURRIED_SETTLE_TICKS     = 16;     // ~270ms, the existing press-arriving settle
inline constexpr int    CALM_SETTLE_TICKS        = 45;     // ~750ms, the existing calm settle

// ── Round-43: the jockey lock (engine_audit.cpp jockeyLockEscort, agent_pass_helpers.cpp) ──
// One opponent shadowing the carrier at arm's length, neither closing nor
// tackling. The lock ARMS after a sustained escort — time, not proximity: every
// proximity- or closing-keyed version of "he is pressed" in this codebase either
// never fired for a man who simply holds his distance, or fired permanently.
inline constexpr double JOCKEY_LOCK_RADIUS       = 45.0;   // within this of the carrier = on him (the jockey parks at ~22px; the on-boot test is 42)
inline constexpr double JOCKEY_LOCK_MIN_MS       = 1500.0; // earliest the lock arms: shield, look up, lay it off. 900 was A/B'd and also cured the stand-off but armed on ordinary midfield touches too (passes +13.6% vs +6.7%)
inline constexpr double JOCKEY_LOCK_SPREAD_MS    = 1000.0; // plus up to this, keyed on carrier + carry start, so releases never land on one beat
inline constexpr double JOCKEY_LOCK_MAX_PROGRESS = 40.0;   // px of net forward gain this carry: a carry that is going somewhere is not a stand-off
inline constexpr double JOCKEY_LOCK_OPP_GOAL_MIN = 340.0;  // not in the final third — the same line the marathon release spares, for the same reason (shots are built there)
inline constexpr double JOCKEY_ESCORT_LANE_PERP  = 17.0;   // the escort blocks a lane only if the ball would physically have to pass him: body (12) + ball (4.5), the point-blank veto's own radius

// ── Round-53: who holds the ball, and for how long (agent_pass_helpers.cpp, agent.cpp applyCarrierScoreBias) ──
// It ran backwards: a man with nobody within 7 m released after 1.1 s, a man with an
// opponent inside 2 m kept it for 3.9 s. The presser counted as a blocker on EVERY lane
// (the Round-43 geometry, true of any man that close and not only of a locked escort), so
// under contact 0.2 passes per look survived against 1.2 for a free man.
inline constexpr double PRESSER_ON_BOOT_RADIUS = 34.0;    // this near the passer a man blocks only the lanes the ball would have to pass him on
inline constexpr double PRESSER_LANE_COST      = 0.14;    // completion lost on a lane he is close to but not in, fading out at the blocker radius
inline constexpr int    MIDFIELD_BEAT_TICKS    = 175;     // an ordinary midfield pass waits this long (+-DWELL_JITTER_TICKS): a touch, a look, the ball. Round-57: was 90
inline constexpr double MIDFIELD_BEAT_OPP_DIST = 24.0;    // unless a man is this close
inline constexpr double MIDFIELD_BEAT_PROGRESS = 0.75;    // share of the pitch it applies up to; the final third keeps its own tempo

// ── Round-44: restart repositioning (engine.cpp capRestartMovement) ──
// The most any non-taker may travel in one tick while a set piece is armed, as a
// speed: a flat-out 8.5 m/s. TOMBSTONE: the obvious value, SPEED_SPRINT itself (the
// open-play command ceiling), was A/B'd over 48 paired seeds and cost
// passesIntercepted +19/90 ** and tackles.attempts +23/90 * — with or without the
// arrival wait below, so it was not kicks being taken early; the men walked out of
// a restart zone simply stood nearer the play when it resumed. At x1.25 both are
// noise (+1.5, +3.0) and the slides are still gone.
inline constexpr double RESTART_MOVE_MAX_SPEED = SPEED_SPRINT * 1.25;
// With everyone held to a sprint, a restart can come due before the men being moved have
// arrived. The taker waits for them, up to this long past his scheduled release.
inline constexpr double RESTART_ARRIVAL_MAX_WAIT_MS = 2500.0;

// ── Round-45: keeper distribution under a press (engine_gk_restart.cpp) ──
inline constexpr double GK_OUTLET_DEEP_PROGRESS = 300.0;   // receptions nearer the own goal line than this are the ones a first-touch tackle turns into a shot
inline constexpr double GK_OUTLET_ROLL_SPEED    = 300.0;   // the secure roll's pace, as the outlet ETA has always assumed
inline constexpr double GK_OUTLET_SETTLE_S      = 0.45;    // one settling touch: parity with the regain shield
inline constexpr double GK_RETURN_OPEN_DIST     = 110.0;   // the man who just played it back to the keeper is an outlet again only this free

// ── Round-46: the composure dwell without a metronome (agent.cpp applyTempoBrake) ──
inline constexpr int    DWELL_JITTER_TICKS     = 30;       // the dwell steps and the own-42% hard gate shift by -JITTER..+JITTER per possession
inline constexpr double FRESH_REGAIN_DWELL_MS  = 1500.0;   // a man who has just won it back with an opponent on him plays the outlet, not a composed pass
inline constexpr double FRESH_REGAIN_OPP_DIST  = 55.0;
// ── Round-46: the dribble stuck test (agent_shoot_dribble.cpp) ──
inline constexpr double DRIBBLE_STUCK_RATE     = 20.0;     // px/s of net forward progress over the carry below which a 1s+ carry is "stuck"
inline constexpr double DRIBBLE_SEVERE_RATE    = 25.0;     // ... and below which a 3s+ carry pays the severe tax

// ── Round-47: pass flight and clearance launch (engine_pass_exec.cpp) ──
inline constexpr double LOFT_MIN_FORWARD_GAIN = 60.0;    // a long pass is lofted only if it gains ground (or something is in the lane)
inline constexpr double CLEAR_MIN_VZ          = 230.0;   // every clearance leaves fast enough to clear head height (AERIAL_HEIGHT 20) within ~30px
inline constexpr double CLEAR_MATE_LANE_PERP  = 14.0;    // a team-mate this close to the clearance line, within CLEAR_MATE_LANE_RANGE, is in the way
inline constexpr double CLEAR_MATE_LANE_RANGE = 120.0;

// ── Round-48: the shot lane (engine_shot.cpp shotLaneBody) ──
inline constexpr double SHOT_LANE_NEAR_PX       = 90.0;    // bodies this far along the shot line are the ones the ball cannot get past
inline constexpr double SHOT_LANE_PERP_PX       = 16.0;    // body (12) + ball (4.5)
inline constexpr double SHOT_LANE_OPP_FREE_DIST = 110.0;   // inside this a striker may still hit it through a defender's legs
inline constexpr double FIRST_TIME_FINISH_MAX_RADIAL = 140.0;   // the first-time cut-back finish is a penalty-spot chance, not one from the D

// ── Round-49: settled possession for the off-ball shape (engine.cpp updateShapePossession) ──
inline constexpr double RESTART_JOB_HOLD_MS  = 1500.0;   // Round-52: a man picked up at a restart is held this long before the marking is looked at again
inline constexpr double SHORT_CORNER_COVER_HOLD_MS = 3000.0;   // Round-52: and the short-corner cover stays on his lane
inline constexpr double RESTART_WALK_MAX_MS  = 9000.0;   // Round-52: the taker walks to the ball for up to this long before he is put on it
inline constexpr double SHAPE_POSSESSION_SETTLE_MS = 300.0;   // a team must hold the ball this long before the other ten change shape
inline constexpr double CENTRAL_RUN_BALL_ADVANCE   = 0.62;    // a central carry commits the FB overlap / CM box run only this far up (was 0.45)

// ── Round-57: fewer passes (agent.cpp applyTempoBrake) ──
// A match had ~1,660 passes, a real one ~950. Logged per 90, the ones that skipped the dwell: 340
// because two opponents were within 6 m (most of them jockeying, nobody near the ball), 220 as a
// "line-break outlet" after 0.75 s on the ball, 166 on a fresh regain. The first two now have to earn it.
inline constexpr double TWO_MEN_PRESS_DIST     = 22.0;     // two men around him are a press only if one of them is this close
inline constexpr double TWO_MEN_BACKPASS_DIST  = 26.0;     // ...and the ball back to the keeper is an escape only if one of them is this close
inline constexpr int    LINE_BREAK_LOOK_TICKS  = 100;      // the quick forward ball waits this long too, except right after winning possession
// Round-60: receiving a pass (GameEngine::receptionPoint)
inline constexpr double RECEIVE_REACT_S        = 0.15;     // lost turning before he covers ground
inline constexpr double RECEIVE_REACH          = 14.0;     // the ball counts as reached this close
inline constexpr double RECEIVE_STRIDE_S       = 0.45;     // a man on the run takes it this far into his stride, not where he is
inline constexpr double RECEIVE_HORIZON_S      = 3.0;
inline constexpr double RECEIVE_WAIT_COST      = 22.0;     // px of detour one more second of waiting is worth: he steps to the ball
inline constexpr double RECEIVE_PRESSED_COST   = 75.0;     // ...and attacks it with an opponent near enough to get there first
inline constexpr double RECEIVE_PRESSED_DIST   = 70.0;
inline constexpr double RECEIVE_TASK_SCORE     = 1.15;     // above any shape or loose-ball candidate
// Round-60: calmer possession
inline constexpr double FIRST_TOUCH_PASS_MS    = 300.0;    // nobody passes sooner than this after taking control
inline constexpr double PASS_FLOOR             = 0.56;     // a ball likelier lost than this is not on, short of the final third
inline constexpr double PASS_RISK_COST         = 0.30;     // ...and what remains pays for the chance of losing it
inline constexpr double PRESS_STANDOFF         = 70.0;     // how far off the nearest man holds a carrier who is not running at him
inline constexpr double BLOCK_STANDOFF         = 115.0;    // the same with the ball still in the carrier's own part of the pitch
inline constexpr double BLOCK_END_FRAC         = 0.55;     // of the pitch length: from here on he is met
inline constexpr double BLOCK_BLEND_FRAC       = 0.15;
inline constexpr double BLOCK_HUNTING          = 0.5;
inline constexpr double PRESSER_LANE_DIST      = 70.0;     // a presser this near the passer...
inline constexpr double PRESSER_LANE_PERP      = 20.0;     // ...and this near the line of the pass stops it being on
inline constexpr double PRESSER_LANE_LEAD_S    = 0.5;      // passes lead a runner by about this much of their flight
inline constexpr double PRESS_DRIVE_CLOSE      = 1.2;      // px of standoff given up per px/s he drives at our goal
inline constexpr double BLOCK_DRIVE_FROM       = 15.0;     // the block's extra room is gone once he drives this much...
inline constexpr double BLOCK_DRIVE_BAND       = 25.0;     // ...plus this
inline constexpr double LONG_CARRY_FROM_MS     = 2500.0;   // GameEngine::longCarry: 0 up to here,
inline constexpr double LONG_CARRY_BAND_MS     = 2500.0;   // 1 this much later
inline constexpr double LONG_CARRY_PASS_URGE   = 0.80;
inline constexpr double LONG_CARRY_URGE_FLOOR  = 0.62;     // only a pass at least this likely gets the urge
inline constexpr double LONG_CARRY_DRIBBLE_TAX = 0.60;
inline constexpr double LONG_CARRY_STANDOFF    = 14.0;
inline constexpr double CORNER_POCKET          = 80.0;     // shielding it by the flag is not dawdling
inline constexpr double PASS_FLOOR_LAST_THIRD  = 0.44;
inline constexpr double PRESS_ESCORT_MS        = 3000.0;   // walking beside a man who gets nowhere, before stepping in
inline constexpr double TACKLE_COMMIT_RAISE    = 0.10;
inline constexpr double TACKLE_RIDE_BONUS      = 0.18;
inline constexpr double GK_STRETCH_REACH_COST  = 0.8;      // how much of the way he dived counts as stretch
inline constexpr double GK_GATHER_MS           = 150.0;    // the ball travels from his gloves to his chest
// Round-61: the same two men swapping the ball (GameEngine::Rally)
inline constexpr double RALLY_RETURN_COST      = 0.10;     // giving it straight back
inline constexpr double RALLY_REPEAT_COST      = 0.25;     // ...and for each time it has already come back
inline constexpr int    RALLY_MAX_RETURNS      = 2;        // after A-B-A-B it goes to somebody else
// Round-60 quality flags
inline constexpr double FLAG_JUMP_SLACK        = 20.0;     // px a loose ball may move in a tick beyond what its speed covers (a kick places it 18)
inline constexpr double FLAG_TURN_COS          = 0.90;     // ~25 degrees
inline constexpr double FLAG_TOUCH_DIST        = 30.0;     // a full stretch: nobody further off can have touched it
inline constexpr double FLAG_BACKS_OFF_SPEED   = 20.0;
inline constexpr double FLAG_QUICK_TURNOVER_MS = 3000.0;
inline constexpr double FLAG_PRESSER_CUT_MS    = 700.0;
inline constexpr double FLAG_FORWARD_PAST_LINE = 30.0;     // Round-62: this far beyond the last defender...
inline constexpr double FLAG_FORWARD_LEFT_MS   = 2500.0;   // ...for this long, while they have the ball in his half
inline constexpr double FLAG_CORNER_RUN_SPEED  = 20.0;     // a corner needs FLAG_CORNER_RUNNERS men going at goal this fast when it is kicked
inline constexpr int    FLAG_CORNER_RUNNERS    = 3;
inline constexpr int    DEEP_BEAT_TICKS        = 80;       // own 42%: an ordinary pass waits this long
inline constexpr int    DEEP_BEAT_FREE_TICKS   = 150;      // ...and this long when nobody is within MIDFIELD_BEAT_OPP_DIST

// ── Round-57: runs in behind (engine_defense.cpp updateBreakRun, agent_pass_helpers.cpp) ──
// Offsides ran at 1.8 a match against a real 3-4 because nobody timed a run: the forwards are clamped
// onside and hang off the line, so 8 forward passes in 10 went to a man 6 m or more onside. Now a forward
// on the last defender's shoulder sprints through the widest hole when his passer has his head up, and
// the passer waits for him to reach the line and judges it with an error that a better passer makes smaller.
inline constexpr double BREAK_RUN_MS           = 1600.0;   // how long he keeps going
inline constexpr double BREAK_RUN_WAIT_MS      = 6000.0;   // from the end of one run to the next (plus up to 2.8 s)
inline constexpr double BREAK_RUN_PAST_LINE    = 45.0;     // this far beyond the line with no pass, he gives it up
inline constexpr double BREAK_RUN_REACH        = 170.0;    // he aims this far beyond the line
inline constexpr double BREAK_RUN_MIN_ADVANCE  = 0.36;     // share of the pitch the ball must have travelled...
inline constexpr double BREAK_RUN_MAX_ADVANCE  = 0.82;     // ...and may have, for there to be anything to run into
inline constexpr double BREAK_RUN_MIN_SPACE    = 150.0;    // grass between the line and the goal
inline constexpr double BREAK_RUN_LOOK_MS      = 350.0;    // the passer has had the ball this long
inline constexpr double BREAK_RUN_PASSER_ROOM  = 24.0;     // and nobody is this close to him
inline constexpr double BREAK_RUN_SHOULDER     = 80.0;     // a runner starts within this of the line
inline constexpr double BREAK_RUN_KICKOFF_MS   = 5000.0;   // none straight from a kick-off
inline constexpr double BREAK_RUN_TASK_SCORE   = 1.5;      // once he has gone, nothing else is on his mind
inline constexpr double BREAK_PASS_EARLY       = 10.0;     // the passer holds it while the runner looks further onside than this
inline constexpr double BREAK_PASS_LATE        = 25.0;     // and lets it go if he looks no further off than this
inline constexpr double BREAK_PASS_MISJUDGE    = 35.0;     // widest error in that look, for a passer of 50 (x1.35 at 0, x0.65 at 100)
inline constexpr double BREAK_PASS_HOLD        = 0.6;      // score taken off a ball played before the run is ready
inline constexpr double BREAK_PASS_BONUS       = 0.5;      // score added to the ball that meets it
inline constexpr double BREAK_PASS_MIN_ROOM    = 25.0;     // room from the nearest defender where the ball will arrive
inline constexpr double BREAK_PASS_LOFT_DIST   = 240.0;    // Round-59: from this far passBallTo puts a through ball in the air, over whoever is in mid-lane
inline constexpr double BREAK_PASS_LOFT_FROM   = 0.15;     // the stretch of the lane it clears, as shares of its length:
inline constexpr double BREAK_PASS_LOFT_TO     = 0.80;     // a man on the passer's boot or near the landing still counts
inline constexpr double BREAK_PASS_MIN_CHANCE  = 0.42;     // and the completion chance it needs

// ── Round-50: the flank (agent_shoot_dribble.cpp, engine_defense_helpers.cpp) ──
inline constexpr double TOUCHLINE_SOFT_OUTER = 110.0;   // from here to TOUCHLINE_SOFT_INNER the carry's OUTWARD component fades to nothing
inline constexpr double TOUCHLINE_SOFT_INNER = 45.0;

// ── Round-51: restarts ──
inline constexpr double THROW_IN_HOLD_MIN_MS   = 2800.0;   // throw-in hold varies 2.8-5.2s (was a flat 4.0s on every throw)
inline constexpr double THROW_IN_HOLD_SPREAD_MS = 2400.0;
inline constexpr double THROW_IN_MIN_TARGET    = 60.0;     // no 2-3m hand-offs: a throw goes at least 6m (was 30px)
inline constexpr double THROW_TAKER_FLANK_RANGE = 260.0;   // a same-flank FB/WM within this takes the throw before the merely-nearest man
inline constexpr double CORNER_AIM_ATTACKER_W  = 1.25;     // corner landing spot: weight of "an attacker is near it" against "no defender is near it" (was 0.5)

// ── Round-62: a forward while the other side has the ball (PlayerAI::forwardWaitSpot) ──
// How far the ball is from his own goal -> how far he is. One stays on the last defender's shoulder,
// near halfway, as the way out; the other drops in front of his midfield. Both used to be sent to
// fixed spots 7 and 9.5 m into their half wherever the ball was: behind the last defender, so
// offside, no way out for anybody and not defending either.
struct CurvePoint { double at, value; };
inline constexpr CurvePoint FORWARD_OUTLET_CURVE[]  = {{0.0, 440.0}, {350.0, 510.0}, {525.0, 530.0}, {700.0, 610.0}, {1050.0, 610.0}};
inline constexpr CurvePoint FORWARD_PARTNER_CURVE[] = {{0.0, 290.0}, {200.0, 300.0}, {525.0, 480.0}, {700.0, 580.0}, {1050.0, 600.0}};
inline constexpr double FORWARD_ONSIDE_GAP   = 6.0;
inline constexpr double FORWARD_OUTLET_SHIFT = 0.20;     // how far across he goes with the ball
inline constexpr double FORWARD_PARTNER_SHIFT = 0.40;
inline constexpr double FORWARD_WAIT_SCORE   = 0.70;     // under his defensive duties (0.72 and up), over any other position
inline constexpr double BACK_LINE_MAX_GAP    = 260.0;    // a runner takes the back line down with him to this far behind the ball, no further (danger apart)

// ── Round-62: the kick-off (engine.cpp stageKickoffFormation / updateKickoffPhase, engine_setpiece.cpp kickoffTap) ──
inline constexpr double KICKOFF_DEPTH_BASE   = 238.0;    // px from his own goal line: this, plus KICKOFF_DEPTH_SCALE of his home spot's
inline constexpr double KICKOFF_DEPTH_SCALE  = 0.43;
inline constexpr double KICKOFF_CLEAR_R      = 105.0;    // nobody but the taker this near the spot
inline constexpr double KICKOFF_PARTNER_SIDE = 108.0;    // the other forward waits along the halfway line
inline constexpr double KICKOFF_MID_BACK     = 112.0;    // a midfielder straight back from the spot...
inline constexpr double KICKOFF_MID_SIDE     = 42.0;     // ...and off the middle
inline constexpr double KICKOFF_MATE_LANE    = 30.0;     // a team-mate this near the line of the pass gets it first
inline constexpr double KICKOFF_ROOM_CAP     = 160.0;    // more room than this round a receiver is worth nothing extra
inline constexpr double KICKOFF_BACK_CAP     = 140.0;    // nor is a longer ball back
inline constexpr double KICKOFF_SETTLED_DIST = 14.0;     // this near his spot he turns to the ball
inline constexpr double KICKOFF_TURN_STEP    = 0.06;     // radians a tick
inline constexpr double GOAL_NET_DEPTH       = 8.0;      // after a goal the ball lies this far behind the line...
inline constexpr double GOAL_KEEPER_AT_BALL_MS = 2600.0; // ...the beaten keeper has reached it by now...
inline constexpr double GOAL_BALL_LEAVES_MS  = 3200.0;   // ...he sends it back to the middle...
inline constexpr double GOAL_BALL_RETURN_MS  = 5600.0;   // ...and it takes this long
inline constexpr double GOAL_BALL_RETURN_Z   = 30.0;
inline constexpr double HALF_TIME_MS         = 9000.0;   // a visible break, not a real 15 min (in 5 s a full-back had to cross the pitch at 13 m/s)

// ── Round-62: corners (engine_corner.cpp) ──
struct CornerSpot { double depth, side; };   // px from the goal line; px from the middle of the goal, + towards the flag
inline constexpr std::size_t CORNER_RUNS  = 5;
inline constexpr std::size_t CORNER_ZONES = 4;
inline constexpr CornerSpot CORNER_RUN_FROM[CORNER_RUNS] = {{160.0, -10.0}, {150.0, -40.0}, {146.0, 18.0}, {190.0, 2.0}, {168.0, -78.0}};
inline constexpr CornerSpot CORNER_RUN_TO[CORNER_RUNS]   = {{92.0, 0.0}, {88.0, -58.0}, {86.0, 52.0}, {126.0, -14.0}, {106.0, -104.0}};   // middle, far post, near post, penalty spot, deep
inline constexpr double     CORNER_RUN_SHARE[CORNER_RUNS] = {0.32, 0.24, 0.32, 0.08, 0.04};   // how often each is looked for
inline constexpr CornerSpot CORNER_ZONE[CORNER_ZONES]    = {{56.0, 20.0}, {56.0, -14.0}, {44.0, 52.0}, {50.0, -48.0}};
inline constexpr CornerSpot CORNER_REST[2]     = {{470.0, 25.0}, {520.0, -60.0}};
inline constexpr CornerSpot CORNER_EDGE[2]     = {{205.0, 30.0}, {225.0, -55.0}};
inline constexpr CornerSpot CORNER_OUTLET      = {440.0, -20.0};
inline constexpr CornerSpot CORNER_EDGE_GUARD  = {150.0, 5.0};
inline constexpr CornerSpot CORNER_SPARE_GUARD = {165.0, -70.0};
inline constexpr int    CORNER_SHORT_PCT       = 35;      // corners at which a man comes short
inline constexpr double CORNER_SHORT_DEPTH     = 58.0;
inline constexpr double CORNER_SHORT_IN        = 48.0;    // infield of the flag
inline constexpr double CORNER_READY_DIST      = 32.0;    // the kick waits until runners and line are this near their places...
inline constexpr double CORNER_WAIT_MAX_MS     = 9000.0;  // ...but no longer than this
inline constexpr double CORNER_GO_MS           = 550.0;   // the runs start this long before the kick
inline constexpr double CORNER_RUN_STAGGER_MS  = 90.0;
inline constexpr double CORNER_RUN_PACE        = 1.25;
inline constexpr double CORNER_MARK_REACT_MS       = 120.0;   // a marker sets off this long after his man...
inline constexpr double CORNER_MARK_REACT_SKILL_MS = 350.0;   // ...plus up to this, the worse he reads it
inline constexpr double CORNER_MARK_PICKUP     = 40.0;
inline constexpr double CORNER_ZONE_READ_MS    = 450.0;   // after the kick the nearest man of the line goes to where it comes down...
inline constexpr double CORNER_ZONE_REACH      = 60.0;    // ...if that is this near him
inline constexpr double CORNER_JOSTLE          = 7.0;
inline constexpr double CORNER_BODY_DIST       = 14.0;    // bodies get this close in a packed box
inline constexpr double CORNER_LIVE_MS         = 2600.0;  // after the kick, if nobody touches it
inline constexpr double CORNER_PACE            = 265.0;   // px/s from flag to target, which gives the flight time
inline constexpr double CORNER_FLIGHT_MIN_S    = 0.95;
inline constexpr double CORNER_FLIGHT_MAX_S    = 1.6;
inline constexpr double CORNER_CURL_MIN        = 0.18;
inline constexpr double CORNER_CURL_RANGE      = 0.15;
inline constexpr double CORNER_SPREAD_DEPTH    = 12.0;    // the kicker's error
inline constexpr double CORNER_SPREAD_SIDE     = 20.0;
inline constexpr double CORNER_DROP_MIN        = 82.0;    // out of the keeper's reach (GK_CLAIM_DEPTH 78), or he takes half of them
inline constexpr double CORNER_DROP_MAX        = 145.0;
inline constexpr double CORNER_DROP_Z          = 45.0;    // below this and falling, the target man meets it as he would any ball
// First contact at a planned corner. The open-play values assume one runner against a set defence: with
// five runners and four men waiting under the ball, 72% of what the defence reached went behind for
// another corner, and the attack never got to it.
inline constexpr double CORNER_HEAD_BEHIND     = 0.20;    // open play 0.72 and 0.55
inline constexpr double CORNER_CUTOUT_BASE     = 0.26;    // open play CROSS_CUTOUT_BASE
inline constexpr double CORNER_DUEL_BASE       = 0.32;    // open play 0.58

// ── Round-62: headers and punches ──
inline constexpr double HEADER_CLEAR_SPEED_MIN = 125.0;   // a clearing header at a corner (was 210 and always the same)
inline constexpr double HEADER_CLEAR_SPEED_VAR = 105.0;
inline constexpr double HEADER_CLEAR_SIDE_VAR  = 120.0;
inline constexpr double HEADER_SHOT_SPEED      = 165.0;   // was a foot shot's: headed goals flew in at 34-43 m/s
inline constexpr double HEADER_SHOT_SPEED_SKILL = 75.0;
inline constexpr double HEADER_SHOT_AIM        = 0.22;    // x GOAL_W: how far off centre he tries to put it
inline constexpr double HEADER_SHOT_SPREAD     = 55.0;
inline constexpr double HEADER_SHOT_SPREAD_PRESSURE = 8.0;
inline constexpr double HEADER_SHOT_MISS       = 45.0;
inline constexpr double HEADER_SHOT_OVER       = 0.28;    // share that goes over
inline constexpr double HEADER_SHOT_APEX       = 27.0;    // the others climb no higher. Gravity here is five times the real one: a header slow enough to
                                                          // look right had to loop 5 m up to reach the goal from 15 m, over the keeper, and half went in
inline constexpr double HEADER_SHOT_MAX_DIST   = 135.0;   // from further out he lays it off (it was 23-28 m)
inline constexpr double HEADER_KEEPER_READ     = 0.8;     // share of the flight the keeper can use: it comes from nowhere
inline constexpr double PUNCH_SPEED            = 150.0;   // x punchPower. It used to leave faster than the shot came in, up to 49 m/s
inline constexpr double PUNCH_VZ               = 110.0;

// ── Substitutions (engine_squad.cpp) ──
inline constexpr double SUB_OWN_POSITION_BONUS = 40.0;   // choosing a reserve: playing him in his own position is worth this many attribute points (fits run ~90-180)

// ── Viewer data (main.cpp --replay-out FILE, replay_out.h) ──
inline constexpr double REPLAY_STEP_MS = 80.0;   // keyframe spacing: ~12.5fps, which the viewer splines between
inline constexpr double SENT_OFF_WALK_SPEED = 28.0;   // px/s: a sent-off man is drawn walking to the touchline (the simulation removes him at once)

// ── Replay frame sampling (main.cpp --frame-sample N) ──
// Output-only: nothing here is read by the simulation, so the RNG stream and every
// summary are untouched whether or not the flag is given.
// The thinning rule a recorded replay is stored under lives in the engine because a
// full-frame run spends its time SERIALISING frames, not simulating them: measured
// 2026-11-10 on the dev box, one 90' capture ran 389s (~166k frames, ~2.3ms each)
// where --summary runs 10 simulated minutes in ~2.4s. Thinning afterwards in the web
// layer paid for seven frames in eight only to drop them. The rule itself is the web
// layer's, unchanged (web/backend/match/capture.ts, captureLineStream); the two must
// agree, and tools/_frame_sample_test.ts holds them to it byte for byte.
inline constexpr int    FRAME_SAMPLE_MIN            = 2;      // 1-in-1 is "no sampling" — ask for that by omitting the flag
inline constexpr double FRAME_SAMPLE_FRESH_EVENT_MS = 150.0;  // a penalty/woodwork event this young pins its frame: it moves no score or state, so nothing else would keep it
