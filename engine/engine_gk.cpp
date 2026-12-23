#include "engine.h"
#include "agent.h"
#include <cmath>
#include <numbers>

// ══════════════════════════════════════════════════════════════
// Goalkeeper — positioning and save logic
// ══════════════════════════════════════════════════════════════

void GameEngine::updateGK(double sdt) {
    double secs = sdt / 1000.0;
    Player* gk = findGK(Team::Home);
    if (gk && !gk->sentOff) {
        updateOneGK(*gk, secs);
    }
    gk = findGK(Team::Away);
    if (gk && !gk->sentOff) {
        updateOneGK(*gk, secs);
    }
}

bool GameEngine::gkUnderPressure(const Player& gk, double radius) const {
    for (auto& o : state.players)
        if (o.team != gk.team && o.role != Role::GK && !o.sentOff && dist(o.x, o.y, gk.x, gk.y) < radius)
            return true;
    return false;
}

// USERWATCH B: real keepers vary distribution tempo by game state — rush when chasing or late,
// hold when protecting a lead / seeing out time / unpressured. Returns the hold time before the
// keeper distributes (replaces the old uniform GK_DISTRIBUTE_MS at the catch/claim sites).
double GameEngine::gkDistributeMs(const Player& gk) const {
    double mul = 1.0;
    int diff = (gk.team == Team::Home) ? state.homeScore - state.awayScore
                                       : state.awayScore - state.homeScore;
    int minute = static_cast<int>(state.clockMs / 60000.0);
    if (diff > 0)      mul += 0.40;   // leading: slow it down, manage the game
    else if (diff < 0) mul -= 0.30;   // chasing: get it back in play quickly
    if (minute >= 70) {               // late: amplify the game-state intent
        if (diff > 0)      mul += 0.45;   // protecting a lead late: take your time
        else if (diff < 0) mul -= 0.30;   // chasing late: hurry
    }
    // A ball IN HAND cannot be taken — a swarm is a reason to WAIT for shape,
    // not to hurl it into the crowd (watched replay seed 111 0:56: a save,
    // a 1.8s panic throw into the packed box, then three of his own defenders
    // ping-pong clearing it). Chasing-late urgency still shortens the hold.
    if (gkUnderPressure(gk, 95.0)) mul += 0.35;
    return clamp(GK_DISTRIBUTE_MS * mul, GK_DISTRIBUTE_MS * 0.45, GK_DISTRIBUTE_MS * 2.1);
}

void GameEngine::updateOneGK(Player& gk, double secs) {
    // Mid-save: dive at the predicted intercept point, nothing else matters.
    if (pendingSave.active && pendingSave.gkId == gk.id) {
        gk.targetX = gk.x;
        {   // Round-60: he dives to where it passes HIM, not to where it would cross the line
            const auto& sb = state.ball;
            const double left = std::abs(gk.x - sb.x) / std::max(std::abs(sb.vx), 1.0);
            pendingSave.crossY = sb.y + sb.vy * left;
        }
        gk.targetY = clamp(pendingSave.crossY, 18.0, PITCH_H - 18.0);
        double dy = gk.targetY - gk.y;
        double diveSpeed = attrFactor(gk.attrs.speed) * MAX_PLAYER_SPEED * 2.2;
        double step = std::min(diveSpeed * secs, std::abs(dy));
        gk.y += (dy > 0 ? 1.0 : -1.0) * step;
        gk.facing = std::atan2(state.ball.y - gk.y, state.ball.x - gk.x);
        // Held high while committed to the save so the renderer shows the full
        // stretch through the dive, then lingers ~420ms after he lands. Bigger
        // reach = bigger stretch (render-only field, no rng, no logic reads it).
        gk.diveAnim = std::max(gk.diveAnim, clamp(260.0 + std::abs(dy) * 6.0, 260.0, 600.0));
        return;
    }
    double goalX = ownGoalXFor(gk.team);
    double fd = fdFor(gk.team);
    double ballGoalDist = std::abs(state.ball.x - goalX);
    double rushFactor = agentFor(gk)->rushAggression();
    // Armed corner against us: stand ON the line, centre of goal with a small
    // ball-side shade, and wait — the generic positioning chains read the dead
    // ball at the flag as a "loose ball near goal" and walked the keeper 80px
    // off his line BELOW the post (watched replay 0:34-0:36).
    // gk_up_for_corners (tactic/shout): the keeper joins his OWN team's late
    // attacking corner — camped at the far edge of the six-yard traffic. Gate:
    // intensity >= 1.0 any corner in the last ~12%; lower intensities only
    // when also BEHIND. He legs it back when the corner resolves (the armed
    // gate drops and normal positioning owns him again).
    if (setPiece.armed && setPiece.type == SetPiece::Corner && setPiece.team == gk.team) {
        double up = directiveBias[gk.id].gkUpForCorners;
        int myScore = gk.team == Team::Home ? state.homeScore : state.awayScore;
        int opScore = gk.team == Team::Home ? state.awayScore : state.homeScore;
        bool late = state.clockMs > matchDurationMs * 0.88;
        if (up > 0.0 && late && (up >= 1.0 || myScore < opScore)) {
            double oppGoalX = goalXFor(gk.team);
            gk.targetX = oppGoalX - fd * 85.0;
            gk.targetY = PITCH_H / 2.0 + (state.ball.y > PITCH_H / 2.0 ? -34.0 : 34.0);
            double mvx = gk.targetX - gk.x, mvy = gk.targetY - gk.y, md = std::hypot(mvx, mvy);
            double sp = attrFactor(gk.attrs.speed) * MAX_PLAYER_SPEED;
            if (md > 1.0) { double st = std::min(sp * secs, md); gk.x += mvx / md * st; gk.y += mvy / md * st; }
            gk.facing = std::atan2(state.ball.y - gk.y, state.ball.x - gk.x);
            return;
        }
    }
    if (setPiece.armed && setPiece.type == SetPiece::Corner && setPiece.team != gk.team) {
        gk.targetX = goalX + fd * 8.0;
        gk.targetY = PITCH_H / 2.0 + (state.ball.y > PITCH_H / 2.0 ? 10.0 : -10.0);
        double mvx = gk.targetX - gk.x, mvy = gk.targetY - gk.y, md = std::hypot(mvx, mvy);
        double sp = attrFactor(gk.attrs.speed) * MAX_PLAYER_SPEED * 0.9;
        if (md > 1.0) { double st = std::min(sp * secs, md); gk.x += mvx / md * st; gk.y += mvy / md * st; }
        gk.facing = std::atan2(state.ball.y - gk.y, state.ball.x - gk.x);
        return;
    }
    // A live shot is bearing on goal: set the feet, get on the line, track the
    // ball's lateral line — do NOT sweep upfield into the shot's path (a
    // failed reflex roll used to drop the keeper to a 43px/s positional walk
    // and even send him forward, so stoppable shots rolled past a flat keeper).
    {
        double bspd = std::hypot(state.ball.vx, state.ball.vy);
        bool shotToGoal = lastLooseOrigin == LooseOrigin::Shot && bspd > 150.0
            && (gk.team == Team::Home ? state.ball.vx < 0 : state.ball.vx > 0)
            && ballGoalDist < 320.0;
        if (shotToGoal) {
            double toLine = std::max(std::abs(state.ball.vx), 1.0);
            double projY = state.ball.y + state.ball.vy * (ballGoalDist / toLine);
            gk.targetX = goalX + fd * 10.0;
            gk.targetY = clamp(projY, PITCH_H / 2.0 - GOAL_W / 2.0 - 8.0, PITCH_H / 2.0 + GOAL_W / 2.0 + 8.0);
            double mvx = gk.targetX - gk.x, mvy = gk.targetY - gk.y, md = std::hypot(mvx, mvy);
            // A first-touch / fresh cross or through-ball finish gives the keeper no
            // time to set: he reacts late, so cut his tracking burst. This is the
            // real "beat the keeper" lever — the save-roll ceiling barely matters
            // because he otherwise collects almost everything.
            // A snap finish (fresh through / cross / first-touch / clean 1-on-1)
            // gives the keeper no time to set — cut his tracking burst hard so a
            // well-placed clean chance actually beats him. This is the real
            // "beat the keeper" lever: the funnel showed close/1-on-1 chances
            // converting ~9-14% (real ~35-45%) because the keeper tracked a
            // placed shot into any corner. 0.95 was a token cut; 0.78 lets the
            // corner beat him without touching his set-shot (non-fresh) saves.
            double trackMul = (shot.active && shot.freshFinish) ? 0.78 : 1.05;
            double sp = attrFactor(gk.attrs.speed) * MAX_PLAYER_SPEED * trackMul;
            if (md > 1.0) { double st = std::min(sp * secs, md); gk.x += mvx / md * st; gk.y += mvy / md * st; }
            gk.facing = std::atan2(state.ball.y - gk.y, state.ball.x - gk.x);
            return;
        }
    }
    // Cross hanging into his box: come and ATTACK it — command the box. Without
    // this he claims <1 cross/match (he's never within the 34px commit reach
    // when the ball drops). He sprints to the ball's near-future point; the
    // claim gate in updateBallCollection then resolves catch/punch/tip. The
    // striker still gets first refusal (the intended-receiver block runs before
    // the claim gate), and coming out then NOT claiming is a real risk — that's
    // goalkeeping. Pure positioning, no rng.
    {
        double cbdg = std::abs(state.ball.x - goalX);
        double cdy  = pitch::lateralFromCenter(state.ball.y);
        bool crossComing = pendingSave.active == false
            && pendingPass.active && pendingPass.isCross && state.ball.controllerId < 0
            && state.ball.z > 12.0                        // a genuine aerial ball
            && cbdg < GK_CLAIM_DEPTH + 46.0 && cdy < GK_CLAIM_HALF_W + 28.0;
        if (crossComing) {
            double lead = 0.14;
            gk.targetX = clamp(state.ball.x + state.ball.vx * lead, goalX + fd * 4.0, goalX + fd * 150.0);
            gk.targetY = clamp(state.ball.y + state.ball.vy * lead, PITCH_H * 0.10, PITCH_H * 0.90);
            double sp = attrFactor(gk.attrs.speed) * MAX_PLAYER_SPEED * 1.85;
            double mvx = gk.targetX - gk.x, mvy = gk.targetY - gk.y, md = std::hypot(mvx, mvy);
            if (md > 1.0) { double st = std::min(sp * secs, md); gk.x += mvx / md * st; gk.y += mvy / md * st; }
            gk.facing = std::atan2(state.ball.y - gk.y, state.ball.x - gk.x);
            return;
        }
    }
    bool ballInOurHalf = gk.team == Team::Home ? state.ball.x < PITCH_W * 0.55 : state.ball.x > PITCH_W * 0.45;
    bool towardGoal = gk.team == Team::Home ? state.ball.vx < 0 : state.ball.vx > 0;
    double ballSpeed = std::hypot(state.ball.vx, state.ball.vy);
    bool throughBall = state.ball.intendedReceiverId >= 0 && state.ball.controllerId < 0
        && (fd == 1.0 ? state.ball.vx < 0 : state.ball.vx > 0);
    bool inArea = ballGoalDist < PENALTY_AREA_W && std::abs(state.ball.y - gk.homeY) < PENALTY_AREA_H / 2;
    Player* carrier = playerById(state.ball.controllerId);
    bool opponentCarrier = carrier && carrier->team != gk.team;
    bool ballLoose = state.ball.controllerId < 0;
    Player* intendedReceiver = playerById(state.ball.intendedReceiverId);
    bool teammateOutfieldRecovery = ballLoose && intendedReceiver && intendedReceiver->team == gk.team
        && intendedReceiver->role != Role::GK;
    bool keeperEmergency = inArea && (towardGoal || ballSpeed > 160.0)
        && ballGoalDist < 115.0 && std::abs(state.ball.y - gk.homeY) < 145.0;
    bool deferToTeammate = teammateOutfieldRecovery && !keeperEmergency;

    // Sweeper-keeper: an opponent has broken clean through — carrying the ball
    // AT GOAL WITH REAL PACE, central, with no covering defender goal-side in his
    // lane. Come off the line and smother the angle instead of waiting on the
    // 6-yard box for a tap-in. Confident keepers (positioning + pace) commit;
    // nervous ones hold. Coming out can be chipped or rounded — that's the trade,
    // and that's goalkeeping. (rushFactor = positioning*0.6 + speed*0.4, 0..1.)
    // Gates are deliberately tight: only a genuine forward break (not a shielding
    // /stationary/lateral carrier — real carries run -39..-65 px/s at goal) inside
    // ~25m triggers it, and the reach is capped at the box edge so the keeper
    // never strands himself where he cannot legally gather a loose ball.
    bool smother1v1 = false;
    if (opponentCarrier && carrier) {
        double cbdg = std::abs(carrier->x - goalX);            // carrier → our goal
        bool headingIn = carrier->vx * fd < -20.0;             // genuinely driving at our goal
        bool central = std::abs(carrier->y - PITCH_H / 2.0) < 185.0;
        if (headingIn && central && cbdg > 70.0 && cbdg < 250.0 && rushFactor > 0.50) {
            int coverGoalSide = 0;
            for (auto& o : state.players) {
                if (o.team != gk.team || o.role == Role::GK || o.sentOff) continue;
                if (std::abs(o.x - goalX) < cbdg - 6.0 && std::abs(o.y - carrier->y) < 100.0)
                    coverGoalSide++;
            }
            smother1v1 = coverGoalSide == 0;
        }
    }

    // A teammate has deliberately played the ball BACK to me. Treat collecting it
    // as top priority: come off the line and MEET it on its line — don't sit back
    // doing angle play, which lets the ball stop short and roll loose for the
    // passer to re-collect (the "pass to self" that looked broken). Capped at the
    // box edge so I never strand myself chasing a wild backpass toward halfway.
    bool backpassToMe = ballLoose && intendedReceiver && intendedReceiver->id == gk.id
        && ballInOurHalf;
    if (backpassToMe) {
        double meetX = state.ball.x - fd * 12.0;            // a touch goal-side of the ball
        gk.targetX = clampRange(meetX, goalX + fd * 6.0, goalX + fd * 175.0);
        gk.targetY = clamp(lerp(gk.y, state.ball.y, 0.6), PITCH_H * 0.10, PITCH_H * 0.90);
    } else if (deferToTeammate) {
        double supportDepth = clamp(ballGoalDist * 0.24, 24.0, 76.0);
        gk.targetX = goalX + fd * supportDepth;
        gk.targetY = clamp(lerp(gk.homeY, state.ball.y, 0.16), gk.homeY - 120.0, gk.homeY + 120.0);
    } else if (inArea && ballLoose && (towardGoal || ballSpeed < 180)) {
        // ACROSS-GOAL ball (cutback/low cross, |vy| dominating): chasing it
        // laterally + stepping out strands the keeper at the near post and
        // the first-time redirect goes to the vacated side — the defensive
        // audit put a pulled/advanced keeper (5-9m off his line, up to 13m
        // off the finisher's line) as a contributing factor in 9 of 12
        // conceded goals. Hold the line: shallow step, modest lateral chase.
        bool acrossGoal = std::abs(state.ball.vy) > std::abs(state.ball.vx) * 1.15 && ballSpeed > 120.0;
        double projectedY = towardGoal
            ? state.ball.y + state.ball.vy * (ballGoalDist / std::max(std::abs(state.ball.vx), 1.0))
            : state.ball.y;
        double stepOut = ballSpeed > 260 ? 28.0 : clamp(ballGoalDist * (0.45 + rushFactor * 0.25), 34.0, 145.0 + rushFactor * 35.0);
        if (acrossGoal) stepOut = std::min(stepOut, 38.0);
        gk.targetX = goalX + fd * stepOut;
        gk.targetY = clamp(lerp(state.ball.y, projectedY, acrossGoal ? 0.22 : 0.45), PITCH_H * 0.13, PITCH_H * 0.87);
    } else if (opponentCarrier && inArea) {
        // Stand ON the ball-goal line (seed 173 0:54: the old
        // lerp-from-own-stale-y toward ball.y parked Buffon 5.2m OUTSIDE the
        // ball->posts cone with 0% of the mouth shadowed through a byline
        // carry — the mouth was open for a full second). Same angle-play
        // geometry as the ballInOurHalf branch, shallower depth for a wide/
        // byline carrier so the middle stays protected.
        bool wideCarrier = pitch::lateralFromCenter(state.ball.y) > 120.0;
        double depth = clamp(ballGoalDist * (wideCarrier ? 0.30 : 0.52), 30.0, wideCarrier ? 70.0 : 135.0);
        double lineT = clamp(depth / std::max(ballGoalDist, 1.0), 0.0, 1.0);
        gk.targetX = goalX + fd * depth;
        gk.targetY = clamp(gk.homeY + (state.ball.y - gk.homeY) * lineT,
                           gk.homeY - GOAL_W * 0.55, gk.homeY + GOAL_W * 0.55);
    } else if (ballGoalDist < GK_RUSH_DIST && ballLoose && !(pendingPass.active && pendingPass.team != gk.team)) {
        // Round-48: an OPPONENT'S PASS IN FLIGHT is not a loose ball. It has no
        // controller, so every opposition pass within 20m used to land here and
        // pull the keeper 6-10m off his line, often outside his posts (seed-1110
        // audit: 28 of 31 shots faced from 6m+ out) — the Round-28 anticipation
        // branch just below, written for exactly that ball, was unreachable inside
        // 20m. Same bug class as the Round-34 far-half fix further down.
        gk.targetX = goalX + fd * clamp(ballGoalDist * 0.55, 24.0, 155.0);
        gk.targetY = clamp(lerp(gk.homeY, state.ball.y, 0.38), PITCH_H * 0.16, PITCH_H * 0.84);
    } else if (ballLoose && state.ball.intendedReceiverId >= 0
               && state.ball.lastTouchTeam != gk.team && towardGoal
               && ballGoalDist < PITCH_W * 0.42 && ballSpeed > 60.0) {
        // Round-28 C5 (2nd-goal anticipation): an opponent pass is in flight into
        // our defensive third. Project the ARRIVAL live from the ball's vx/vy/z
        // EACH TICK (never cache the receiver id) and slide the angle-play target
        // toward the arrival bisector — blended from the current-ball bisector by
        // flight progress, CAPPED at 60%. The cap protects the R25 conversion
        // lever: a keeper who fully commits to the arrival collects almost
        // everything (engine_gk.cpp:120-131), so a placed finish must still beat
        // him. Ranked below shot-track / cross-claim (they return early) and above
        // angle-play, and it does NOT outrank the through-ball rush below.
        double x = state.ball.x, y = state.ball.y, z = state.ball.z;
        double vx = state.ball.vx, vy = state.ball.vy, vz = state.ball.vz;
        double arrX = x, arrY = y, tFlight = 0.05;
        const double dt = 0.05;
        for (double tt = 0.0; tt < 1.4; tt += dt) {
            bool air = z > 2.0;
            double f = std::pow(air ? BALL_AIR_DRAG : BALL_FRICTION, dt);
            if (air && lastLooseOrigin != LooseOrigin::Shot) {
                double sp = std::hypot(vx, vy);
                if (sp > 180.0) f *= (1.0 - clamp((sp - 180.0) / 900.0, 0.0, 0.14) * dt);
            }
            vx *= f; vy *= f; x += vx * dt; y += vy * dt;
            if (air || vz != 0.0) {
                z += vz * dt; vz -= GRAVITY * dt;
                if (z <= 0.0) { z = 0.0; if (vz < -75.0) { vz *= -0.30; vx *= 0.70; vy *= 0.70; } else vz = 0.0; }
            }
            arrX = x; arrY = y; tFlight = tt + dt;
            if (z < 3.0 && std::hypot(vx, vy) < 130.0) break;   // landed & receivable
            if (std::abs(x - goalX) < 25.0) break;              // reached the goal band
            if (vx * vx + vy * vy < 36.0) break;                // at rest
        }
        auto bisector = [&](double bx, double by, double& tx, double& ty) {
            double gd = std::max(std::abs(bx - goalX), 1.0);
            double depth = clamp(gd * 0.30, 24.0, 90.0);
            double lineT = clamp(depth / gd, 0.0, 1.0);
            tx = goalX + fd * depth;
            ty = clamp(gk.homeY + (by - gk.homeY) * lineT, gk.homeY - GOAL_W * 0.55, gk.homeY + GOAL_W * 0.55);
        };
        double curX, curY, arrTX, arrTY;
        bisector(state.ball.x, state.ball.y, curX, curY);
        bisector(arrX, arrY, arrTX, arrTY);
        double w = std::min(0.60, clamp(1.15 - tFlight / 0.85, 0.15, 0.60));
        gk.targetX = lerp(curX, arrTX, w);
        gk.targetY = lerp(curY, arrTY, w);
    } else if (ballInOurHalf) {
        // Angle play: stand ON the ball-goal line, stepping out with threat —
        // narrowing the angle is most of goalkeeping. The old Y-lerp toward
        // the ball left near-post gaps off the line.
        // Depth cap 64 -> 110 for a CENTRAL threat bearing in with a confident
        // keeper (seed 111 21:11: an 11m central carry with the keeper glued
        // 37px off his line read as "GK positioning is really stupid" — the
        // cone was covered but the passivity showed). Wide balls and timid
        // keepers keep the old cap so a chip is always recoverable.
        bool centralThreat = pitch::lateralFromCenter(state.ball.y) < 140.0
            && (gk.team == Team::Home ? state.ball.vx < -8.0 : state.ball.vx > 8.0);
        double standDepth = clamp(14.0 + (PITCH_W * 0.55 - ballGoalDist) * 0.10 + agentFor(gk)->rushAggression() * 16.0, 12.0, 64.0);
        if (centralThreat && agentFor(gk)->rushAggression() > 0.5)
            standDepth = std::max(standDepth, clamp(ballGoalDist * 0.22, 40.0, 110.0));
        double lineT = clamp(standDepth / std::max(ballGoalDist, 1.0), 0.0, 1.0);
        gk.targetX = goalX + fd * standDepth;
        gk.targetY = clamp(gk.homeY + (state.ball.y - gk.homeY) * lineT,
                           gk.homeY - GOAL_W * 0.55, gk.homeY + GOAL_W * 0.55);
    }

    // Rush-out: charge a loose ball / through ball behind the defense, or
    // smother an opponent who's broken clean through (smother1v1, above).
    // A ball flying 4m overhead is NOT rushable — charging its ground shadow
    // strands the keeper upfield while the flight sails past to the far post
    // (watched replay seed 107, the FK cross that rolled in untouched: keeper
    // 160px off his line under a z=44 cross he could never play). High
    // deliveries belong to the CLAIM system, which only attacks in-envelope.
    // C5(3): gate the rush on 2D distance (was |gk.x-ball.x| only) so a wing-to-
    // wing ball 200px out laterally doesn't strand him charging its x-shadow; the
    // lateral term is weighted 0.8 so a slightly-off-centre through ball still rushes.
    double rushDist = std::hypot(gk.x - state.ball.x, (gk.y - state.ball.y) * 0.8);
    bool rushable = state.ball.z <= AERIAL_HEIGHT + 6.0;
    // Round-52: a race he has to win. He used to leave for any loose ball within range and was
    // beaten to it, and past it, by the man nearer to it.
    auto keeperWinsRace = [&]() {
        const double lx = state.ball.x + state.ball.vx * GK_RUSH_LOOKAHEAD_S;
        const double ly = state.ball.y + state.ball.vy * GK_RUSH_LOOKAHEAD_S;
        double theirs = 1e9;
        for (auto& o : state.players)
            if (isActiveOpponent(o, gk.team)) theirs = std::min(theirs, dist(o.x, o.y, lx, ly) / GK_RACE_OPPONENT_SPEED);
        return dist(gk.x, gk.y, lx, ly) / GK_SET_SPEED <= theirs + GK_RUSH_RACE_MARGIN_S;
    };
    bool rushing = !deferToTeammate && !backpassToMe
        && (smother1v1 || (ballLoose && rushable && agentFor(gk)->shouldRushOut(rushDist, ballSpeed, throughBall)
            && keeperWinsRace()));
    if (rushing) {
        // clampRange (not clamp) so the off-line bounds stay valid for the Away
        // keeper too — goalX+fd*45 > goalX+fd*175 when fd=-1, which the bare
        // clamp() collapsed into a binary near/far snap.
        // Smother is capped at the box edge (150 < PENALTY_AREA_W 165): on a
        // CARRIED ball the keeper can't win it out there and would only strand
        // himself unable to gather a loose touch. The loose/through-ball rush
        // keeps the full 175 reach — there he's chasing a ball he can collect.
        double rushReach = smother1v1 ? 150.0 : 175.0;
        double rushTargetX = clampRange(state.ball.x - fd * ((throughBall || smother1v1) ? 18.0 : 28.0),
            goalX + fd * 45.0, goalX + fd * rushReach);
        double rushTargetY = clamp(lerp(gk.y, state.ball.y, 0.7), PITCH_H * 0.12, PITCH_H * 0.88);
        gk.targetX = rushTargetX;
        gk.targetY = rushTargetY;
    } else if (!ballInOurHalf || (!ballLoose && carrier && carrier->team == gk.team)) {
        // Only the far-half / our-possession cases belong here. This branch used
        // to also claim "opponent carrier in our half" (condition was
        // !ballLoose || !ballInOurHalf) — clobbering the angle-play target the
        // chain above had just computed with a dead-central homeY stand
        // (watched replay 0:50: winger bearing down from a wide angle, keeper
        // planted at goal centre 65px off the shot line; only a near-central
        // finish saved him).
        // Round-34: a ball IN FLIGHT has controllerId < 0, so `carrier` is null
        // for the whole duration of every pass and this test collapsed — dropping
        // the keeper 96 -> 68px and back again while his own side knocked it
        // about 70m away (seed 407: 207 such dips for Buffon, 191 for Neuer, ~5.9
        // per live minute, against a genuine population an order of magnitude
        // rarer). A ball his own team has struck AT a team-mate is still his
        // team's ball. Deliberately NOT extended to receiver-less loose balls:
        // that is a different third of the dips, it is where round-28's
        // knock-ahead cadence lives, and dropping to 68px on a genuinely free
        // ball is correct.
        const Player* intendedRx = playerById(state.ball.intendedReceiverId);
        bool ownTeamHasBall = carrier ? carrier->team == gk.team
                                      : (intendedRx && intendedRx->team == gk.team
                                         && state.ball.lastTouchTeam == gk.team);
        // Sweep high when play is in the far half — standing 2m off the line
        // 80m from the ball reads as a statue, and the space behind the
        // (retreating) defense is the keeper's to cover.
        bool ballFar = !ballInOurHalf;
        double depth = ballFar ? (ownTeamHasBall ? 96.0 : 68.0) : (ownTeamHasBall ? 48.0 : 24.0);
        gk.targetX = gk.homeX + fd * depth;
        gk.targetY = ballFar ? lerp(gk.homeY, state.ball.y, 0.10) : gk.homeY;
        // Round-34 census: the far-half depth step function. `carrier` is null
        // for the whole duration of a ball IN FLIGHT, so an own-team pass 70m
        // away collapses ownTeamHasBall and drops him 96 -> 68px and back. Count
        // the dwell and the down-transitions per keeper. Counter only.
        {
            int k = gk.team == Team::Home ? 0 : 1;
            if (ballFar) {
                stats.census.gkDepthFar[k]++;
                if (ownTeamHasBall) stats.census.gkDepth96[k]++;
                else if (telemetry.censusGkLastDepth96[k]) stats.census.gkDip96to68[k]++;
            }
            telemetry.censusGkLastDepth96[k] = ballFar && ownTeamHasBall;
        }
    }

    // ── Round-52: on the shot line, inside the posts, at a real depth ──
    // Whatever the chain above chose while the other side has the ball in our half, he takes it up ON
    // the line from ball to goal. Measured when the shot was struck, from 11-20m: he stood 6-7m out
    // and 2-4.5m to the side of that line, because (a) his depth was half the ball's distance, so any
    // square pass left him the whole goal to cross, (b) his y was clamped to the posts while his depth
    // was not, which put him beside the line for a wide ball, (c) coming out he ran at the ball's y,
    // and (d) he shuffled at 3.5 m/s. On the line, the same shots pass about a metre from him.
    const bool ourBall = carrier && carrier->team == gk.team;
    const bool drivenAtGoal = ballLoose && towardGoal && ballSpeed > 200.0;
    const bool claiming = rushing && !smother1v1 && rushDist < GK_RUSH_CLAIM_DIST;
    if (ballInOurHalf && !ourBall && !backpassToMe && !deferToTeammate && !drivenAtGoal && !claiming) {
        const double bx = std::abs(state.ball.x - goalX), by = state.ball.y - PITCH_H / 2.0;
        double depth = std::abs(gk.targetX - goalX);
        if (rushing) depth = std::min(depth, std::abs(gk.x - goalX) + GK_RUSH_STRIDE);
        else         depth = std::min(depth, std::max(GK_STAND_DEPTH_MIN, std::hypot(bx, by) * GK_STAND_DEPTH_FRAC));
        double along = clamp(depth / std::max(bx, 1.0), 0.0, 1.0);
        if (!rushing && std::abs(by) * along > GK_STAND_LATERAL_MAX) along = GK_STAND_LATERAL_MAX / std::abs(by);
        gk.targetX = goalX + fd * std::max(bx * along, 8.0);
        gk.targetY = PITCH_H / 2.0 + by * along;
    }

    double moveSpeed = attrFactor(gk.attrs.speed) * MAX_PLAYER_SPEED * 0.86;
    // C5(2): urgency tier — when he's caught well off his target AND a threat is
    // close to goal, ease his positional pace up to ~1.3x so anticipation actually
    // arrives inside the flight window. Eased in/out (continuous ramps, no snap;
    // off_ball_overspeed must stay 0 — 1.3x of ~24px/s is well under any tripwire).
    {
        double gtd = std::hypot(gk.targetX - gk.x, gk.targetY - gk.y);
        if (gtd > 30.0 && ballGoalDist < 250.0) {
            double ramp = clamp((gtd - 30.0) / 50.0, 0.0, 1.0) * clamp((250.0 - ballGoalDist) / 120.0, 0.0, 1.0);
            moveSpeed *= 1.0 + 0.30 * ramp;
        }
    }
    if (ballGoalDist < GK_SET_RANGE) {   // Round-52: out of position with the ball near, he runs
        const double off = std::hypot(gk.targetX - gk.x, gk.targetY - gk.y);
        const double setSpeed = attrFactor(gk.attrs.speed) * GK_SET_SPEED;
        moveSpeed = std::max(moveSpeed, lerp(moveSpeed, setSpeed, clamp((off - 6.0) / 25.0, 0.0, 1.0)));
    }
    if (rushing || backpassToMe) moveSpeed += agentFor(gk)->rushOutSpeed();

    double dx = gk.targetX - gk.x, dy = gk.targetY - gk.y, d = std::hypot(dx, dy);
    double gkStep = 0.0;
    // Round-34: the approach had no deceleration — he left at full positional
    // pace and stopped dead on arrival, which is why his own histogram has no
    // walk in it at all (seed 407: 45.3% of frames at exactly 0.00 m/s, 54.1%
    // at 2-4 m/s, and literally nothing in between). Add a critically-damped
    // term so he eases over the last ~2m. NO dead-band: a dead-band on this
    // shared step would leave up to 2m of standing error on the shot line.
    // d*3.0 only binds inside ~8.5px, so it cannot eat the C5(2) urgency ramp
    // above (keyed on gtd > 30px).
    if (d > 1) { double step = std::min({moveSpeed * secs, d * 3.0 * secs, d}); gk.x += dx / d * step; gk.y += dy / d * step; gkStep = step; }
    // Round-34 census: the keeper's pace profile. The watch complaint is "he is
    // never still and never walks" — this is the histogram that decides it.
    // Bands in m/s (10px = 1m): exactly 0 | (0,1) | [1,2) | [2,4) | >=4.
    if (secs > 1e-6) {
        int k = gk.team == Team::Home ? 0 : 1;
        double mps = gkStep / secs / 10.0;
        int band = mps <= 0.0 ? 0 : (mps < 1.0 ? 1 : (mps < 2.0 ? 2 : (mps < 4.0 ? 3 : 4)));
        stats.census.gkBand[k][band]++;
        stats.census.gkPathPx[k] += gkStep;
        stats.census.gkMs[k] += secs * 1000.0;
    }
    gk.x = clamp(gk.x, std::min(goalX + fd * 6.0, goalX + fd * 175.0), std::max(goalX + fd * 6.0, goalX + fd * 175.0));
    gk.y = clamp(gk.y, 5.0, PITCH_H - 5.0);

    // G2 (user live-watch: keeper facing the wrong way during normal play). Only the
    // three early-return branches above (save / shot-to-goal / cross-coming) set facing;
    // this default positioning chain moved him but left a STALE facing, so the keeper
    // visibly faced sideways/backward while tracking. He should watch the ball — unless
    // he is the one holding it, where the distribution logic aims him. Pure geometry.
    if (state.ball.controllerId != gk.id) {
        double fdx = state.ball.x - gk.x, fdy = state.ball.y - gk.y;
        if (fdx * fdx + fdy * fdy > 1.0) gk.facing = std::atan2(fdy, fdx);
    } else {
        // F5 (facing audit): while HOLDING the ball pre-distribution, look UP THE PITCH
        // (toward where he'll release) instead of holding a stale facing. The distribution
        // logic still aims the actual throw/kick; this only orients his body upfield.
        gk.facing = std::atan2(PITCH_H / 2.0 - gk.y, fd * (PITCH_W * 0.5));
    }
}

void GameEngine::tryGKSave() {
    if (pendingSave.active) { resolvePendingSave(); return; }
    if (!shot.active) return;
    auto& b = state.ball;
    int shooterId = shot.tracked ? shot.shooterId : b.lastToucherId;
    Team attacking = shot.tracked ? shot.team : b.lastTouchTeam;
    Team defending = attacking == Team::Home ? Team::Away : Team::Home;
    Player* gk = findGK(defending);
    if (!gk || gk->sentOff) return;
    double speed = std::hypot(b.vx, b.vy);
    if (speed < 130) return;
    double goalX = ownGoalXFor(gk->team);
    bool towardGoal = gk->team == Team::Home ? b.vx < 0 : b.vx > 0;
    if (!towardGoal) return;
    bool crossed = gk->team == Team::Home ? b.x + BALL_R < goalX : b.x - BALL_R > goalX;
    if (crossed) return;
    double dToGoal = std::abs(b.x - goalX);
    if (dToGoal > 250) return;
    double crossY = b.y + b.vy * (dToGoal / std::max(std::abs(b.vx), 1.0));
    if (std::abs(crossY - PITCH_H / 2) > GOAL_W / 2) { shot.active = false; return; }
    double trajectoryOffset = std::abs(crossY - gk->y);
    double timeToLineMs = dToGoal / std::max(std::abs(b.vx), 1.0) * 1000;
    double positioning = attrFactor(gk->attrs.positioning);
    double speedSkill = attrFactor(gk->attrs.speed);
    // Realistic reach envelope: a STANDING arm reach the keeper always has, plus
    // a lateral DIVE that's rationed by the time the ball gives him (fast shots
    // far from his set line beat him), plus a HEIGHT cost so a lofted top-corner
    // ball is harder than a flat one. `need` is the (lateral, height) miss the
    // keeper must cover; `reach` is what he can cover. Handling proxy = 0.6 pos +
    // 0.4 speed today; Step 3 swaps in a real attrs.handling.
    //
    // Round-52: all of it is measured where the ball passes HIM. It used to be the offset, height
    // and flight time at the goal LINE, for a man standing up to 9m in front of it, and a power tax
    // that every shot in the game paid in full (0.30: it saturated at 238 px/s, the slowest are
    // 254). Together they held the roll on its 0.09 floor at every distance, so SHOT_SCOOP_CHANCE
    // did the saving and a shot from 18m went in more often than one from 9m.
    double hand = 0.6 * positioning + 0.4 * speedSkill;
    double flight = std::max(0.0, dToGoal - std::abs(gk->x - goalX)) / std::max(std::abs(b.vx), 1.0);   // seconds until it reaches his depth
    double react = clamp((flight * (shot.header ? HEADER_KEEPER_READ : 1.0) - GK_REACT_T0) / (GK_REACT_T1 - GK_REACT_T0), 0.0, 1.0);
    double reach = GK_STAND_REACH + (GK_MAX_DIVE_BASE + hand * GK_MAX_DIVE_SKILL) * react;
    double height = std::max(0.0, b.z + b.vz * flight - 0.5 * GRAVITY * flight * flight);
    double zCost = std::max(0.0, height - GK_STAND_Z) * GK_Z_WEIGHT;         // top-corner tax
    // A curling ball keeps bending after the keeper has read its line: the
    // lateral he never accounts for (~v·ω·t²/2) adds to what he must cover.
    double curlBend = std::min(std::abs(b.curl) * flight * flight * speed * 0.5, 30.0);
    double need = std::hypot(std::abs(b.y + b.vy * flight - gk->y) + curlBend, zCost);
    double reachCover = clamp((reach - need) / reach, 0.0, 1.0);
    double saveChance = clamp(std::sqrt(reachCover) * (GK_SAVE_COVER_W + GK_SAVE_REACT_W * react) + positioning * 0.125,
                              GK_SAVE_MIN, GK_SAVE_MAX);
    // Penalties: from 12 yards the keeper is guessing — real save rate is
    // ~17-25%. The reach model overrates him (short flight, centered start).
    if (shot.penalty) saveChance = std::min(saveChance, PENALTY_SAVE_BASE + positioning * PENALTY_SAVE_SKILL);
    if (passDebug) fprintf(stderr, "SAVEROLL type=%d sc=%.3f off=%d z=%d spd=%d t=%d\n",
                           shot.type, saveChance, (int)trajectoryOffset, (int)b.z, (int)speed, (int)timeToLineMs);
    shot.active = false;   // #1b: KEEP this (removing it re-rolls the save 20-30×/shot)
    if (rng.random() >= saveChance) {
        // STAT ONLY — shot.preventable is read by nothing but recordGkAssessment
        // below; it consumes no RNG and never changes whether the save is made.
        // The gate is a fraction of the roll CEILING, not an absolute: saveChance
        // is clamped to [GK_SAVE_MIN, GK_SAVE_MAX] above, so the old `>= 0.90`
        // could not fire and preventableGoals was silently always 0.
        shot.preventable = saveChance >= GK_SAVE_MAX * GK_PREVENTABLE_SAVE_FRAC && trajectoryOffset < PLAYER_R + BALL_R && timeToLineMs > 420 && speed < 240;
        stats.recordGkAssessment(false, shot.preventable);
        return;
    }
    // Rolled a save — but the ball still has to GET there. Arm the pending
    // save and let the flight render; the dive resolves on physical contact.
    bool unlikelyCond = saveChance < 0.12 || (timeToLineMs < 130 && trajectoryOffset > reach + 18.0 && speed > 310);
    stats.recordGkAssessment(unlikelyCond, false);
    shot.clearFlags();
    pendingSave = {true, gk->id, shooterId, crossY, reach, true, gk->y};
}

// The ball is in flight toward a keeper who has already won the save roll.
// Resolve when the segment the ball swept this tick comes within reach, or
// when it crosses the keeper's depth (a 520px/s shot moves ~9px/tick — a
// point check could pass keeper AND goal line in one tick).
void GameEngine::resolvePendingSave() {
    auto& b = state.ball;
    Player* gk = playerById(pendingSave.gkId);
    double bs = std::hypot(b.vx, b.vy);
    // Invalidate: someone touched it, it stopped being a live shot, or died.
    if (!gk || b.controllerId >= 0 || lastLooseOrigin != LooseOrigin::Shot || bs < 40.0) {
        pendingSave.active = false;
        return;
    }
    double s = FIXED_DT / 1000.0;
    double px = b.x - b.vx * s, py = b.y - b.vy * s;
    // Point-to-segment distance from the keeper to this tick's ball path.
    double sx = b.x - px, sy = b.y - py;
    double len2 = sx * sx + sy * sy;
    double t = len2 > 1e-6 ? clamp(((gk->x - px) * sx + (gk->y - py) * sy) / len2, 0.0, 1.0) : 0.0;
    double segDist = dist(gk->x, gk->y, px + sx * t, py + sy * t);
    bool passedDepth = (px - gk->x) * (b.x - gk->x) <= 0.0
        || (b.x - gk->x) * fdFor(gk->team) < 0.0;
    if (segDist > PLAYER_R + BALL_R + 14.0 && !passedDepth) return;
    pendingSave.active = false;
    // Round-19 (seed 629 0:48): a byline shot curled wide and crossed the keeper's
    // depth 209px below him; the x-only passedDepth trigger resolved a "save" and
    // the punch placement teleported the ball 191px onto the keeper. Depth-cross
    // only counts when the ball is actually within reach.
    if (segDist > 55.0) return;
    // Beaten dive: he committed but the ball's past him — no save, let it run.
    if (!pendingSave.willSave) return;
    // #1b: count on-target + save only for a ball actually going IN — under the
    // bar at contact. The 2D save model is z-blind, so a laterally-on-frame but
    // OVER-bar shot reaches here; it is neither on target nor a real save.
    // seed 305 24:42: it isn't a PARRY either — applySaveOutcome yanked a ball
    // sailing over the bar at z=45 down 5.3m onto the keeper's feet (the "ball
    // teleport into GK"), manufacturing a phantom rebound. Over the bar: hands
    // off, let it fly out for the goal kick.
    if (b.z + BALL_R > GOAL_H) return;
    stats.recordShotOnTarget();
    stats.recordSave();
    emitEvent("save", gk->x, gk->y, gk->id);
    applySaveOutcome(*gk, pendingSave.shooterId, pendingSave.reach);
}

void GameEngine::applySaveOutcome(Player& gk, int shooterId, double reach) {
    auto& b = state.ball;
    double speed = std::hypot(b.vx, b.vy);
    gk.diveAnim = std::max(gk.diveAnim, 480.0);   // the save itself: full stretch (render-only)
    double positioning = attrFactor(gk.attrs.positioning);
    bool canHandle = agentFor(gk)->canUseHands();
    // Natural handling decision: hold it only when comfortable — ball near
    // the body, pace manageable, nobody breathing down your neck. Under
    // pressure or against heat, get a fist on it instead of gambling.
    bool gkPressured = gkUnderPressure(gk, 52.0);
    double contactOffset = dist(b.x, b.y, gk.x, gk.y);
    contactOffset = std::max(contactOffset, std::abs(gk.y - pendingSave.fromY) * GK_STRETCH_REACH_COST);   // Round-60: he now meets the ball, so the stretch is in the dive
    bool comfortable = contactOffset < reach * 0.45 && speed < 265.0;
    // Handling now governs catch confidence (was positioning). Keep the SAME
    // short-circuit as before — rng.random() must only be drawn when the first
    // three gates pass, or the extra draw shifts the whole deterministic stream.
    double hf = attrFactor(gk.attrs.handling);
    double catchChance = clamp(0.42 + hf * 0.42 - std::max(0.0, speed - 185.0) / 370.0, 0.12, 0.86);
    bool caught = canHandle && comfortable && !gkPressured && rng.random() < catchChance;
    double fieldDir = fdFor(gk.team);
    double diveSide = (b.y >= gk.y) ? 1.0 : -1.0;
    // Round-60: he pushes it on the way it was already going across him, or to the side he dived.
    if (std::abs(b.vy) > 0.3 * std::abs(b.vx)) diveSide = b.vy >= 0.0 ? 1.0 : -1.0;
    else if (std::abs(gk.y - pendingSave.fromY) > 4.0) diveSide = gk.y > pendingSave.fromY ? 1.0 : -1.0;
    if (caught) {
        runtime[gk.id].duel.carrierGatherUntilMs = state.clockMs + GK_GATHER_MS;   // Round-60: he gathers it in from where his hands met it
        b.vx = b.vy = b.vz = b.z = 0;
        b.curl = 0;
        b.controllerId = gk.id;
        b.intendedReceiverId = -1;
        blockReboundFor(shooterId, 250);
        b.lastTouchTeam = gk.team; b.lastToucherId = gk.id; lastRicochetMs = -1e9;   // genuine touch supersedes ricochet restart memory
        runtime[gk.id].controlStartMs = state.clockMs;   // Round-38: control without collectBall — stamp for the panic-clear grace
        goalKickMonitor.distributeTimer = gkDistributeMs(gk);
        lastLooseOrigin = LooseOrigin::GoalkeeperCatch;
        recordBallImpulse();
        return;
    }
    // Low handling lowers catchChance above → more shots fall through to the
    // parry below (a LIVE wide rebound), which is the real "couldn't hold it"
    // drama. A central spill-in-front was tried and reverted: defenders mopped
    // it up, so it scored LESS than the wide parry it replaced.
    // Tipped behind: a stretched keeper turning a hard shot around the post or
    // over the bar concedes a corner — the iconic save the engine never made,
    // so corners were near-extinct. More likely the further he had to reach
    // and the harder the shot.
    double tipChance = clamp(0.25 + (contactOffset - reach * 0.3) / reach * 0.5 + (speed - 185.0) / 430.0, 0.0, 0.65);   // BORIS_GK_TIP_AUDIT: floor 0.18->0.25 lifts corners toward ~10
    if (!caught && rng.random() < tipChance) {
        // (no "save" emit here — resolvePendingSave already emitted it before
        // calling us; a second emit double-counted the visual on a tip.)
        // BORIS_GK_TIP_AUDIT: count the tip (was uncounted -> keeperClaimTip read 0) + emit a
        // dedicated 'tip' event so reports/commentary/viewer see the iconic over-the-bar save.
        stats.recordClaimTip();
        emitEvent("tip", gk.x, gk.y, gk.id, shooterId);
        // Round-24 (arena seed 7 0:30): the tip was the only save outcome that
        // left the ball untouched — it flew its unchanged parabola on INTO the
        // mouth while a corner was awarded in-flight from 29px away, reading as
        // a stolen goal rather than a save. Physically deflect it behind (the
        // cross-cut corner precedent: never award instantly) and let
        // checkOutOfPlay give the corner when the ball actually crosses. The
        // y-velocity is solved to cross OUTSIDE the near post on the dive side,
        // so the tipped ball can never continue in as a goal.
        double lineX = ownGoalXFor(gk.team);
        b.vx = -fieldDir * std::max(std::abs(b.vx) * 0.85, 130.0);
        double t = std::abs((b.x - lineX) / b.vx);
        double clearY = (diveSide > 0 ? 376.5 : 303.5) + diveSide * 12.0;
        double needVy = (clearY - b.y) / std::max(t, 0.05);
        b.vy = diveSide * std::max(std::abs(needVy), 60.0);
        b.vz = std::max(b.vz, 0.0) * 0.4 + 90.0;   // lifted — tipped over/around
        b.z  = std::max(b.z, 2.0);
        b.curl = 0;
        b.lastTouchTeam = gk.team; b.lastToucherId = gk.id; lastRicochetMs = -1e9;
        blockReboundFor(shooterId, 500);
        recordBallImpulse();
        return;
    }
    // Punch when hands are unavailable, when pressured, or against real heat:
    // a confident punch sends it long and wide. Otherwise it's a parry — the
    // ball continues PAST the keeper on the side he dove, deadened, a live
    // rebound in the box.
    bool punch = !canHandle || gkPressured || speed > 320.0;
    if (punch) emitEvent("gk_punch", gk.x, gk.y, gk.id);
    double clearSpeed = punch
        ? PUNCH_SPEED * agentFor(gk)->punchPower()   // Round-62
        : speed * (0.20 + rng.random() * 0.25);
    if (punch) {
        double punchDir = 0.9 + (rng.random() - 0.5) * 0.5;
        // Round-60 (owner: "the ball teleported around the time of the save"): no save writes the
        // ball's position any more. It leaves from where he touched it.
        blockReboundFor(gk.id, 900);
        b.vx = fieldDir * std::cos(punchDir) * clearSpeed;
        // Always punched to the dive side — the old formula sent left-side
        // dives back ACROSS the goal mouth.
        b.vy = diveSide * std::abs(std::sin(punchDir)) * clearSpeed * 0.9;
        b.z = 14; b.vz = PUNCH_VZ;
    } else {
        // Parry continues the shot's journey, pushed wide on the dive side.
        double inAng = std::atan2(b.vy, b.vx);
        double parryAng = inAng + diveSide * (0.55 + rng.random() * 0.5);
        b.vx = std::cos(parryAng) * clearSpeed;
        b.vy = std::sin(parryAng) * clearSpeed;
        // never parry INTO the goal: kill any goalward component
        if ((gk.team == Team::Home && b.vx < 0) || (gk.team == Team::Away && b.vx > 0)) b.vx = fieldDir * std::abs(b.vx) * 0.4;
        b.z = 0; b.vz = 0;
        // The parry is a LIVE rebound: the keeper does not get to casually
        // scoop his own spill — strikers crash it first.
        blockReboundFor(gk.id, 1100);
    }
    b.curl = 0;
    b.intendedReceiverId = -1;
    blockReboundFor(shooterId, punch ? 900 : 1400);
    b.lastTouchTeam = gk.team; b.lastToucherId = gk.id; lastRicochetMs = -1e9;   // genuine touch supersedes ricochet restart memory
    lastLooseOrigin = punch ? LooseOrigin::GoalkeeperPunch : LooseOrigin::GoalkeeperParry;
    recordBallImpulse();
}

// The keeper claims an aerial cross hanging in his box (committed by the
// deterministic gate in updateBallCollection). Mirrors applySaveOutcome's
// branch PHYSICS but is self-contained: catch (possession), or — never holding
// it — punch (long + WIDE, never goalward) or tip behind for a corner. There is
// deliberately NO central live drop: a reverted "spill" scored less than the
// wide parry it replaced, because defenders mop up central drops.
void GameEngine::resolveCrossClaim(Player& gk, double claimD) {
    auto& b = state.ball;
    double speed = std::hypot(b.vx, b.vy);
    double hf = attrFactor(gk.attrs.handling);
    double fieldDir = fdFor(gk.team);
    double diveSide = std::abs(b.vy) > 0.3 * std::abs(b.vx) ? (b.vy >= 0.0 ? 1.0 : -1.0) : (b.y >= gk.y) ? 1.0 : -1.0;   // Round-60: on the way it was already going
    gk.diveAnim = std::max(gk.diveAnim, 480.0);   // render-only stretch

    // Crowd: an attacker contesting the keeper's airspace makes a clean claim
    // harder — he's more likely to punch/flap than gather.
    bool gkPressured = gkUnderPressure(gk, GK_CLAIM_CROWD_DIST);

    double reachMargin = clamp((GK_CLAIM_RADIUS - claimD) / GK_CLAIM_RADIUS, 0.0, 1.0);
    double paceCost    = std::max(0.0, speed - 260.0) / GK_CLAIM_PACE_FALL;
    double claimChance = clamp(GK_CLAIM_BASE + hf * GK_CLAIM_SKILL
                               + reachMargin * GK_CLAIM_REACH_BONUS
                               - (gkPressured ? GK_CLAIM_CROWD_PEN : 0.0)
                               - paceCost, GK_CLAIM_MIN, GK_CLAIM_MAX);

    // DRAW #1 — caught. The committed gate IS the short-circuit (exactly like
    // the save roll), so this unconditional draw inside the block is safe.
    if (rng.random() < claimChance) {                          // CATCH → possession
        runtime[gk.id].duel.carrierGatherUntilMs = state.clockMs + GK_GATHER_MS;   // Round-60: he gathers it in from where his hands met it
        b.vx = b.vy = b.vz = b.z = 0; b.curl = 0;
        b.controllerId = gk.id;
        b.intendedReceiverId = -1;
        b.lastTouchTeam = gk.team; b.lastToucherId = gk.id; lastRicochetMs = -1e9;   // genuine touch supersedes ricochet restart memory
        runtime[gk.id].controlStartMs = state.clockMs;   // Round-38: control without collectBall — stamp for the panic-clear grace
        goalKickMonitor.distributeTimer = gkDistributeMs(gk);
        lastLooseOrigin = LooseOrigin::GoalkeeperClaim;
        stats.recordClaimCatch();
        emitEvent("claim", gk.x, gk.y, gk.id);
        blockReboundFor(pendingPass.fromId, 250);
        recordBallImpulse();
        pendingPass.active = false;
        return;
    }

    // NOT caught — no central live drop. Punch (clear with authority) or tip.
    double punchConfidence = clamp(0.30 + hf * 0.55
                                   - (gkPressured ? 0.25 : 0.0)
                                   - paceCost, 0.05, 0.85);
    bool forcePunch = speed > GK_CLAIM_PACE_PUNCH;             // a hard whip gets fisted, not finessed

    // DRAW #2 — punch vs tip (only on the not-caught branch).
    bool doPunch = forcePunch || (rng.random() < punchConfidence);
    if (doPunch) {                                             // PUNCH → long + WIDE, dive-side
        emitEvent("gk_punch", gk.x, gk.y, gk.id);
        stats.recordClaimPunch();
        double clearSpeed = PUNCH_SPEED * agentFor(gk)->punchPower();   // Round-62
        // DRAW #3 — punch direction (only inside the punch branch).
        double punchDir = 0.9 + (rng.random() - 0.5) * 0.5;
        b.vx = fieldDir * std::cos(punchDir) * clearSpeed;     // up the pitch, never goalward
        b.vy = diveSide * std::abs(std::sin(punchDir)) * clearSpeed * 0.9;  // to the dive side
        b.z = 20; b.vz = PUNCH_VZ;
        b.curl = 0;
        b.intendedReceiverId = -1;
        b.lastTouchTeam = gk.team; b.lastToucherId = gk.id; lastRicochetMs = -1e9;   // genuine touch supersedes ricochet restart memory
        lastLooseOrigin = LooseOrigin::GoalkeeperPunch;
        blockReboundFor(gk.id, 900);
        blockReboundFor(pendingPass.fromId, 900);
        recordBallImpulse();
        // Law 11: a punch is a SAVE — it does not reset offside. Carry the
        // launch snapshot so an offside pouncer on the dropped ball is flagged
        // (rides the shot-rebound judgment in collectBall).
        if (pendingPass.active && !pendingPass.offsideExempt) {
            for (int i = 0; i < 22; ++i) runtime[i].offsideAtShot = pendingPass.offsideAtPass[i];
            shotTeam = pendingPass.team;
            shotSnapshotLive = true;
        }
        pendingPass.active = false;
        return;
    }
    // TIP: a real deflection up and over toward his own goal line — NOT an
    // instant awardCorner (that left the live ball flying on into the box for
    // the 700ms glide window and then teleported it 400px to the flag —
    // watched replay seed 103 0:30/31). checkOutOfPlay awards the corner
    // organically when the tipped ball actually crosses.
    emitEvent("save", gk.x, gk.y, gk.id);
    stats.recordClaimTip();
    double tipLineDir = (ownGoalXFor(gk.team) == 0.0) ? -1.0 : 1.0;
    // Strong enough to actually carry over the line from the claim spot.
    b.vx = tipLineDir * std::max(120.0 + rng.random() * 80.0,
                                 std::abs(ownGoalXFor(gk.team) - b.x) / 0.45);
    b.vy = (b.y < PITCH_H / 2.0 ? -1.0 : 1.0) * (40.0 + rng.random() * 70.0);
    b.vz = std::max(b.vz, 160.0);   // flicked up and over
    b.z = std::max(b.z, 20.0);
    b.intendedReceiverId = -1;
    b.lastTouchTeam = gk.team;
    b.lastToucherId = gk.id; lastRicochetMs = -1e9;   // genuine touch supersedes ricochet restart memory
    blockReboundFor(gk.id, 700);
    if (pendingPass.active && !pendingPass.offsideExempt) {
        // a tip is a save: offside memory survives
        for (int i = 0; i < 22; ++i) runtime[i].offsideAtShot = pendingPass.offsideAtPass[i];
        shotTeam = pendingPass.team;
        shotSnapshotLive = true;
    }
    pendingPass.active = false;
}

