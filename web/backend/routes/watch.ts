// routes/watch.ts — watching a match. GET /api/replay hands over a recorded one whole; the
// WebSocket (/ws/match) is for matches that have to be played to be seen: the shared live
// coordinator path, the shout-log re-sim, and the MatchStream re-sim of an unrecorded fixture.
// registerMatchWatch(server) attaches the upgrade handler to the raw HTTP server, called by
// index.ts right where this block sat pre-split (after listen). Split out of index.ts.
import { WebSocketServer } from 'ws';
import type { Server } from 'node:http';
import { db } from '../db.ts';
import { getUserBySession } from '../auth.ts';
import { getTeamWithPlayers, teamForUser } from '../game.ts';
import type { FastifyInstance } from 'fastify';
import { getFixture, writeSpec, MatchStream, EventsReplayStream, viewerData, weatherForSeed, hasHumanStake, loadEventsLog } from '../match.ts';
import { requireTeam } from './shared.ts';
import { joinLiveMatch, liveKey, type Seat } from '../coordinator.ts';
import { worldForTeam, worldRootId } from '../worlds.ts';

// ── GET /api/replay?fixture=ID | ?cup=TIE_ID ── the match viewer's document for a recorded match,
// gzipped as stored. 404 means "never recorded": for a fixture the client then opens the socket and
// watches a re-sim; a cup tie has nothing else to show. Same world guard as /api/report.
export function registerReplayRoute(app: FastifyInstance): void {
  app.get('/api/replay', async (req: any, reply) => {
    const teamId = requireTeam(req, reply); if (teamId == null) return;
    const isCup = req.query?.cup != null, id = Number(isCup ? req.query.cup : req.query?.fixture);
    let homeId: number, awayId: number, seed: number, world: number;
    if (isCup) {
      const tie = db.prepare('SELECT world_id, home_team_id, away_team_id, seed, played FROM cup_ties WHERE id = ?').get(id) as { world_id: number; home_team_id: number | null; away_team_id: number | null; seed: number; played: number } | undefined;
      if (!tie || !tie.played || tie.home_team_id == null || tie.away_team_id == null) return reply.code(404).send({ error: 'cup tie not found' });
      homeId = tie.home_team_id; awayId = tie.away_team_id; seed = tie.seed; world = tie.world_id;
    } else {
      const fx = getFixture(id);
      if (!fx) return reply.code(404).send({ error: 'fixture not found' });
      homeId = fx.home_team_id; awayId = fx.away_team_id; seed = fx.seed; world = worldRootId(fx.league_id);
    }
    if (world !== worldForTeam(teamId)) return reply.code(403).send({ error: 'not your world' });
    const blob = viewerData(isCup ? 'cup' : 'fixture', id, seed);
    if (!blob) return reply.code(404).send({ error: isCup ? 'This cup tie wasn’t recorded — only ties your club played can be watched back.' : 'not recorded' });
    const nm = db.prepare('SELECT id, name FROM teams WHERE id IN (?, ?)').all(homeId, awayId) as { id: number; name: string }[];
    const nameOf = (t: number, d: string): string => nm.find(x => x.id === t)?.name ?? d;
    // Names and weather travel in a header: the body is the stored document, byte for byte.
    const info = { home: nameOf(homeId, 'HOME'), away: nameOf(awayId, 'AWAY'), weather: isCup ? 'clear' : weatherForSeed(seed), side: homeId === teamId ? 'home' : awayId === teamId ? 'away' : null };
    return reply.header('content-type', 'application/json; charset=utf-8').header('content-encoding', 'gzip')
      .header('cache-control', 'private, no-cache').header('x-match', encodeURIComponent(JSON.stringify(info))).send(blob);
  });
}

// ── match-watch WebSocket: /ws/match?fixture=ID (re-runs the deterministic sim) ──
export function registerMatchWatch(server: Server): void {
  const wss = new WebSocketServer({ noServer: true });
  server.on('upgrade', (request, socket, head) => {
    const url = new URL(request.url ?? '', `http://${request.headers.host}`);
    if (url.pathname !== '/ws/match') { socket.destroy(); return; }
    // Who is on the other end of this socket? A WS upgrade never reaches a fastify handler, so the
    // session is read straight off the Cookie header. It decides both the world guard and the
    // seat below.
    const sid = request.headers.cookie?.match(/(?:^|;\s*)sid=([^;]+)/)?.[1];
    const user = sid ? getUserBySession(sid) : null;
    const myTeamId = user ? teamForUser(user.id) : null;
    const myWorldId = myTeamId != null ? worldForTeam(myTeamId) : null;
    const fixtureId = Number(url.searchParams.get('fixture'));
    const fx = getFixture(fixtureId);
    if (!fx) { socket.destroy(); return; }
    // World-scope guard, the same check /api/replay and /api/report make; this path once lacked it.
    // Without it /ws/match?fixture=N had no ownership check of any kind: an ANY-world user, or a socket
    // with no session at all, could stream a full match out of another user's private solo save just by
    // guessing a fixture id — and on a fixture with no stored recording the server SPAWNED THE ENGINE to
    // re-simulate it for them. Reproduced pre-fix: an anonymous socket received 74 frames of another
    // tenant's match, while the same probe against ?cup= was refused. World scope (not the narrower
    // league scope) is deliberate: it is what the report routes use, and it is strictly wider than the UI
    // needs, since the watch buttons only ever offer fixtures from /api/league (the caller's division).
    if (myWorldId == null || worldRootId(fx.league_id) !== myWorldId) { socket.destroy(); return; }
    // Which side is the human watching? Their team is resolved from the session cookie above, so
    // "we/us/all" and team-wide tactics ("park the bus") target the right side.
    // This socket's seat. A manager of one of the TWO teams in this fixture gets that side (and may
    // shout); anyone else — a manager of a different club in the same world — is a spectator: watch
    // only, NO tactics. (§1.2: the watch socket had no ownership check and defaulted everyone to
    // 'home', so a crafted message could tweak the home team's tactics live. §1.2 called an
    // unauthenticated socket a spectator; the world guard above now refuses it outright, which is
    // strictly stronger — the seat logic below is unchanged and still the guard against shouting.)
    const seat: Seat = myTeamId === fx.home_team_id ? 'home' : myTeamId === fx.away_team_id ? 'away' : 'spectator';
    const myTeam: 'home' | 'away' = seat === 'away' ? 'away' : 'home';
    const canShout = seat !== 'spectator';
    wss.handleUpgrade(request, socket, head, (ws) => {
      try {
        const nm = db.prepare('SELECT id, name FROM teams WHERE id IN (?, ?)').all(fx.home_team_id, fx.away_team_id) as { id: number; name: string }[];
        const homeName = nm.find(t => t.id === fx.home_team_id)?.name ?? 'HOME';
        const awayName = nm.find(t => t.id === fx.away_team_id)?.name ?? 'AWAY';
        // "▶ Replay from your shouts" (?shouts=1): a shout-driven match that wasn't frame-recorded still
        // has a persisted command log — stream a PACED re-sim from it (deterministic), rather than the
        // live re-sim which would start from an empty plan. (A recorded match already shows its
        // shouts: /api/replay is the match as it was played.)
        if (url.searchParams.get('shouts') === '1') {
          const log = loadEventsLog('fixture', fixtureId);
          if (log) { new EventsReplayStream(ws as any, log, fx.seed, homeName, awayName); return; }
        }
        // Seed the live shout box from the manager's persisted standing plan (team-relative ids;
        // MatchStream resolves them to this watch's roster) so shouts edit the standing plan.
        const seedPlan = canShout ? (getTeamWithPlayers(myTeamId!)?.plan ?? null) : null;
        // `?live=1` (opt-in) routes to the SHARED resident coordinator (docs/LIVE_MATCH_ARCHITECTURE.md
        // §2): one engine per fixture, both managers + spectators attach, shouts inject live (no
        // kill-respawn). The default path (no live flag) is unchanged → byte-identical. NOTE: needs
        // Boris's engine Phase 1 (FOOTY_LIVE) to actually run; until then this branch is build-ahead.
        if (url.searchParams.get('live') === '1') {
          const seedPlans = {
            home: getTeamWithPlayers(fx.home_team_id)?.plan ?? null,
            away: getTeamWithPlayers(fx.away_team_id)?.plan ?? null,
          };
          joinLiveMatch(liveKey('fixture', fixtureId), ws as any, seat, {
            specPath: writeSpec(fx), seed: fx.seed, homeName, awayName,
            homeTeamId: fx.home_team_id, awayTeamId: fx.away_team_id,
            kind: 'fixture', refId: fixtureId, record: hasHumanStake(fx.home_team_id, fx.away_team_id), seedPlans,
          });
          return;
        }
        new MatchStream(ws as any, writeSpec(fx), fx.seed, homeName, awayName, myTeam, seedPlan, canShout, 'fixture', fixtureId);
      } catch (e) {
        // This bound-but-unused `e` was the whole bug: a throw anywhere in the setup above (writeSpec
        // failing to reach the engine binary, a missing team row, the coordinator refusing a seat) closed
        // the socket with NO frame and NO log. The watcher got the frontend's generic "The match could not
        // be started." and a maintainer got nothing at all. Ambient this is not — it is the one place a
        // watch can fail outright, so name the fixture in the log and tell the client what happened.
        console.warn(`[watch] fixture ${fixtureId} watch failed:`, e);
        try { ws.send(JSON.stringify({ error: 'Could not start this match — the server hit an error setting up the stream.' })); } catch { /* socket already gone */ }
        try { ws.close(); } catch { /* socket already gone */ }
      }
    });
  });

}
