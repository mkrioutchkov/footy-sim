// ══════════════════════════════════════════════════════════════════════════════
// engine_corner.cpp — an 11v11 corner, from the award until somebody touches the ball
//
// Round-62 (owner: "corners look weird"). Every man used to walk to a fixed spot and wait there: one
// centre-back up, nobody running, nobody marked. And the delivery could not carry: its flight was
// capped at 1.1s, about 29m, when the middle of the goal is 34m from the flag and the far post 40m,
// so nine corners in ten dropped at the near post.
// Now a corner is planned once (planCorner) and played out. Five men start around the penalty spot
// and split to the near post, the middle and the far post; four defenders hold the six-yard line and
// the others each go with a man; the kick waits until they are in place (cornerHeld); and the runs go
// on while the ball is in the air (agent.cpp asks cornerTarget).
//
// The small-sided arena keeps its own corner (agent_setpiece.cpp setPiecePositioning).
// Distances: `depth` from the goal line, `side` from the middle of the goal, + towards the flag.
// ══════════════════════════════════════════════════════════════════════════════
#include "engine.h"
#include "agent.h"
#include <algorithm>
#include <cmath>
#include <vector>

// Who does what. Decided once, from where everybody stands at the award: no rng.
void GameEngine::planCorner() {
    corner = {};
    corner.active = true;
    corner.team = setPiece.team;
    corner.takerId = setPiece.takerId;
    corner.nearSign = setPiece.spotY > PITCH_H / 2.0 ? 1.0 : -1.0;
    corner.manId.fill(-1);
    const double goalX = goalXFor(setPiece.team), in = -fdFor(setPiece.team);   // `in`: from that goal line into the pitch
    const long long hash = static_cast<long long>(state.clockMs / 7.0);
    const bool goShort = hash % 100 < CORNER_SHORT_PCT;

    const auto aerial = [](const Player& p) {
        const double build = p.role == Role::CB ? 40.0 : p.role == Role::CF ? 18.0 : p.role == Role::FB ? -25.0 : 0.0;
        return 0.5 * p.attrs.positioning + 0.5 * p.attrs.height + build;
    };
    const auto put = [&](const Player& p, CornerJob job, const CornerSpot& s) {
        corner.job[p.id] = job;
        corner.x[p.id] = corner.runX[p.id] = goalX + in * s.depth;
        corner.y[p.id] = corner.runY[p.id] = PITCH_H / 2.0 + corner.nearSign * s.side;
    };

    std::vector<const Player*> att, def;
    for (const auto& p : state.players) {
        if (p.sentOff || p.role == Role::GK) continue;
        if (p.team != setPiece.team) def.push_back(&p);
        else if (p.id == setPiece.takerId) corner.job[p.id] = CornerJob::Taker;
        else att.push_back(&p);
    }
    std::sort(att.begin(), att.end(), [&](const Player* a, const Player* b) {
        return aerial(*a) != aerial(*b) ? aerial(*a) > aerial(*b) : a->id < b->id;
    });

    // Attack, from the worst header up: two stay back, two wait for what drops out (or one of them
    // comes short), the rest go in.
    std::vector<const Player*> runners;
    int back = 0, edge = 0;
    for (int i = static_cast<int>(att.size()) - 1; i >= 0; --i) {
        const Player& p = *att[i];
        if (back < 2 && att.size() > 5) {
            put(p, CornerJob::Rest, CORNER_REST[back++]);
        } else if (edge < 2 && att.size() > 4) {
            const int k = edge++;
            put(p, CornerJob::Edge, CORNER_EDGE[k]);
            if (k == 1 && goShort) {
                corner.job[p.id] = CornerJob::Short;
                corner.x[p.id] = goalX + in * CORNER_SHORT_DEPTH;
                corner.y[p.id] = setPiece.spotY - corner.nearSign * CORNER_SHORT_IN;
            }
        } else {
            runners.push_back(&p);
        }
    }
    std::reverse(runners.begin(), runners.end());   // best header first
    if (runners.size() > CORNER_RUNS) runners.resize(CORNER_RUNS);
    for (std::size_t i = 0; i < runners.size(); ++i) {
        const Player& p = *runners[i];
        put(p, CornerJob::Runner, CORNER_RUN_FROM[i]);
        corner.runX[p.id] = goalX + in * CORNER_RUN_TO[i].depth;
        corner.runY[p.id] = PITCH_H / 2.0 + corner.nearSign * CORNER_RUN_TO[i].side;
        corner.aim[i] = p.id;
    }

    // Defence: one man up...
    if (def.size() > 6) {
        const auto high = [&](const Player* p) { return (p->role == Role::CF ? PITCH_W : 0.0) + (p->homeX - goalX) * in; };
        const auto up = std::min_element(def.begin(), def.end(), [&](const Player* a, const Player* b) {
            return high(a) != high(b) ? high(a) > high(b) : a->id < b->id;
        });
        put(**up, CornerJob::Outlet, CORNER_OUTLET);
        def.erase(up);
    }
    // ...the best headers of the back line across the six-yard box, each on the side he plays...
    const auto zonal = [&](const Player* p) { return aerial(*p) + (roles::isDefenderRole(p->role) ? 100.0 : 0.0); };
    std::sort(def.begin(), def.end(), [&](const Player* a, const Player* b) { return zonal(a) != zonal(b) ? zonal(a) > zonal(b) : a->id < b->id; });
    const std::size_t nZone = std::min(CORNER_ZONES, def.size());
    std::vector<const Player*> zone(def.begin(), def.begin() + nZone), rest(def.begin() + nZone, def.end());
    for (std::size_t i = 0; i + 1 < zone.size(); i += 2)
        if ((zone[i]->homeY - zone[i + 1]->homeY) * corner.nearSign < 0.0) std::swap(zone[i], zone[i + 1]);
    for (std::size_t i = 0; i < zone.size(); ++i) put(*zone[i], CornerJob::Zone, CORNER_ZONE[i]);
    // ...one at the edge of the area, or out to the short man...
    if (rest.size() > 1) {
        const auto e = std::min_element(rest.begin(), rest.end(), [&](const Player* a, const Player* b) {
            return aerial(*a) != aerial(*b) ? aerial(*a) < aerial(*b) : a->id < b->id;
        });
        put(**e, goShort && hash % 2 == 0 ? CornerJob::ShortCover : CornerJob::EdgeGuard, CORNER_EDGE_GUARD);
        rest.erase(e);
    }
    // ...and everybody else with a man.
    for (std::size_t i = 0; i < runners.size() && !rest.empty(); ++i) {
        const Player& r = *runners[i];
        const auto m = std::min_element(rest.begin(), rest.end(), [&](const Player* a, const Player* b) {
            const double da = dist(a->x, a->y, r.x, r.y), db = dist(b->x, b->y, r.x, r.y);
            return da != db ? da < db : a->id < b->id;
        });
        put(**m, CornerJob::Marker, CORNER_RUN_FROM[i]);
        corner.manId[(*m)->id] = r.id;
        rest.erase(m);
    }
    for (const Player* p : rest) put(*p, CornerJob::EdgeGuard, CORNER_SPARE_GUARD);
}

// Where he should be at this moment; false if the corner has no say over him.
bool GameEngine::cornerTarget(const Player& p, double& x, double& y) const {
    if (!corner.active || p.role == Role::GK) return false;
    const CornerJob job = corner.job[p.id];
    if (job == CornerJob::None || job == CornerJob::Taker) return false;
    const double now = state.clockMs, in = -fdFor(corner.team);
    const bool kicked = corner.kickMs >= 0.0, running = corner.goMs >= 0.0;
    if (kicked && p.id == corner.targetId) {
        // His is the ball: under it, and once it is coming down receptionPoint has the detail.
        if (state.ball.z < CORNER_DROP_Z && state.ball.vz < 0.0) return false;
        x = corner.dropX;
        y = corner.dropY;
        return true;
    }
    x = corner.x[p.id];
    y = corner.y[p.id];
    if (job == CornerJob::Runner && running && now >= corner.goMs + (p.id % 3) * CORNER_RUN_STAGGER_MS) {
        x = corner.runX[p.id];
        y = corner.runY[p.id];
        return true;
    }
    if (job == CornerJob::Marker && !state.players[corner.manId[p.id]].sentOff) {
        // Shoulder to shoulder on the ball side, not in front: a marker in the runner's path walled him
        // off. A better reader of the game sets off sooner after his man.
        const Player& r = state.players[corner.manId[p.id]];
        const double react = CORNER_MARK_REACT_MS + (1.0 - p.attrs.positioning / 100.0) * CORNER_MARK_REACT_SKILL_MS;
        if (!running || now < corner.goMs + react) {
            const bool there = dist(r.x, r.y, corner.x[r.id], corner.y[r.id]) < CORNER_MARK_PICKUP;
            x = (there ? r.x : corner.x[r.id]) - in * 11.0;
            y = (there ? r.y : corner.y[r.id]) + corner.nearSign * 12.0;
        } else {
            x = r.x + r.vx * 0.10 - in * 6.0;
            y = r.y + r.vy * 0.10 + corner.nearSign * 14.0;
        }
        return true;
    }
    if (job == CornerJob::ShortCover && !kicked) {   // on the lane, just outside the 9.15m the law gives the taker
        for (const auto& s : state.players)
            if (corner.job[s.id] == CornerJob::Short) {
                const double lx = s.x - setPiece.spotX, ly = s.y - setPiece.spotY, l = std::max(1.0, std::hypot(lx, ly));
                x = clamp(setPiece.spotX + lx / l * SHORT_CORNER_COVER_R, 35.0, PITCH_W - 35.0);
                y = clamp(setPiece.spotY + ly / l * SHORT_CORNER_COVER_R, 35.0, PITCH_H - 35.0);
            }
        return true;
    }
    if (kicked && p.id == corner.zoneToBallId && now > corner.kickMs + CORNER_ZONE_READ_MS) {
        x = corner.dropX;
        y = corner.dropY;
        return true;
    }
    // Nobody waits like a statue.
    if (dist(p.x, p.y, x, y) < 24.0 && job != CornerJob::Rest && job != CornerJob::Outlet) {
        x += std::sin(now * 0.0026 + p.id * 1.7) * CORNER_JOSTLE;
        y += std::cos(now * 0.0021 + p.id * 2.3) * CORNER_JOSTLE;
    }
    return true;
}

// Flat out from the start of the runs: a runner, his marker and the man of the line whose ball it is.
bool GameEngine::cornerSprint(const Player& p) const {
    if (!corner.active || corner.goMs < 0.0) return false;
    const CornerJob job = corner.job[p.id];
    return job == CornerJob::Runner || job == CornerJob::Marker || p.id == corner.zoneToBallId;
}

// The taker stands over the ball. True while he waits for men who are still on their way; once they
// are there the runs start, and the kick follows CORNER_GO_MS later.
bool GameEngine::cornerHeld() {
    if (!corner.active || corner.goMs >= 0.0) return false;
    if (corner.readyAtMs < 0.0) corner.readyAtMs = state.clockMs;
    if (phase.actionTimer > CORNER_GO_MS) return false;
    bool ready = true;
    for (const auto& p : state.players) {
        const CornerJob job = corner.job[p.id];
        if (p.sentOff || (job != CornerJob::Runner && job != CornerJob::Zone)) continue;
        if (dist(p.x, p.y, corner.x[p.id], corner.y[p.id]) > CORNER_READY_DIST) ready = false;
    }
    if (!ready && state.clockMs - corner.readyAtMs <= CORNER_WAIT_MAX_MS) return true;
    corner.goMs = state.clockMs;
    return false;
}

// Which runner he looks for: each run has its share, and more of it when there is room where it ends.
int GameEngine::cornerAim(double roll) const {
    std::array<double, CORNER_RUNS> w = {};
    double sum = 0.0;
    for (std::size_t i = 0; i < CORNER_RUNS; ++i) {
        const int id = corner.aim[i];
        if (id < 0 || state.players[id].sentOff) continue;
        double room = 60.0;
        for (const auto& o : state.players)
            if (o.team != corner.team && !o.sentOff && o.role != Role::GK) room = std::min(room, dist(o.x, o.y, corner.runX[id], corner.runY[id]));
        w[i] = CORNER_RUN_SHARE[i] * (0.6 + room / 60.0);
        sum += w[i];
    }
    if (sum <= 0.0) return -1;
    double r = roll * sum;
    for (std::size_t i = 0; i < CORNER_RUNS; ++i) {
        r -= w[i];
        if (r < 0.0) return corner.aim[i];
    }
    return corner.aim[0];
}

// The kick, to where that man's run ends. False if there is nobody to aim at.
bool GameEngine::deliverPlannedCorner(Player& holder, double roll) {
    if (!corner.active) return false;
    const int aimId = cornerAim(std::fmod(roll * 41.7 + 0.29, 1.0));
    if (aimId < 0) return false;
    Player& target = *playerById(aimId);
    const double goalX = goalXFor(holder.team), fd = fdFor(holder.team);
    // The one rng draw of the corner, remapped so that the errors in depth and width are independent.
    const double du = std::fmod(roll * 9.7 + 0.137, 1.0) * 2.0 - 1.0, dv = std::fmod(roll * 23.3 + 0.611, 1.0) * 2.0 - 1.0;
    corner.dropX = goalX - fd * clamp(std::abs(corner.runX[aimId] - goalX) + du * CORNER_SPREAD_DEPTH, CORNER_DROP_MIN, CORNER_DROP_MAX);
    corner.dropY = corner.runY[aimId] + dv * CORNER_SPREAD_SIDE;
    corner.targetId = aimId;
    corner.kickMs = state.clockMs;
    if (corner.goMs < 0.0) corner.goMs = state.clockMs;
    double nearest = CORNER_ZONE_REACH;
    for (const auto& o : state.players) {
        const double d = dist(o.x, o.y, corner.dropX, corner.dropY);
        if (corner.job[o.id] == CornerJob::Zone && !o.sentOff && d < nearest) { nearest = d; corner.zoneToBallId = o.id; }
    }

    const double kx = corner.dropX - holder.x, ky = corner.dropY - holder.y, kd = std::hypot(kx, ky);
    auto& b = state.ball;
    b.controllerId = -1;
    placeBallForRelease(holder, kx, ky);
    blockReboundFor(holder.id, 900);
    b.lastTouchTeam = holder.team;
    b.lastToucherId = holder.id;
    const double dx = corner.dropX - b.x, dy = corner.dropY - b.y, d = std::hypot(dx, dy);
    const double flight = clamp(d / CORNER_PACE, CORNER_FLIGHT_MIN_S, CORNER_FLIGHT_MAX_S);
    driveBall(b, dx, dy, d, CORNER_PACE);
    b.z = 2.5;   // in the air from the first tick, as aimFlightAt assumes
    applyWhipDelivery(kd, CORNER_PACE, goalX, CORNER_CURL_MIN, CORNER_CURL_RANGE, &holder, flight);
    aimFlightAt(b, corner.dropX, corner.dropY, flight);
    b.intendedReceiverId = target.id;
    receiverShieldTargetId = target.id;
    beginTrackedPass(holder, target, true);
    return true;
}
