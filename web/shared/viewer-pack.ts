// The match viewer's document (web/frontend/public/viewer.html), and how to make one out of ordinary
// engine frames. A recorded match gets the document from the engine itself (--replay-out,
// engine/replay_out.h). This is for the two cases that only have frames: a match still being
// streamed (the watch screen), and recordings made before the engine wrote the file (the backend).
export interface ViewerFrame { t: number; b: number[]; hs: number; as: number; p: number[] }
export interface ViewerEvent { t: number; type: string; x: number; y: number; pid: number; team: number }
export interface ViewerSub { t: number; slot: number; team: string; out: string; in: string }
// The instructions in force from t on: [who, kind, target, strength], who = a player id, or -1 / -2 for
// the whole home / away side (engine_defense.cpp tacticsJSON).
export type ViewerOrder = [number, string, number, number];
export interface ViewerTactics { t: number; on: ViewerOrder[] }
export interface ViewerMan { id: number; name: string; role: string; team: string }
export interface ViewerFinal { hs: number; as: number; shots: number; possHome: number }
export interface ViewerDoc {
  seed: number; pitchW: number; pitchH: number; goalW: number; stepMs: number;
  frames: ViewerFrame[]; events: ViewerEvent[]; roster: ViewerMan[]; subs: ViewerSub[];
  tactics?: ViewerTactics[];   // absent from documents made before Round-58
  final: ViewerFinal | null; names?: { home: string; away: string };
}
export interface ViewerBatch { frames: ViewerFrame[]; events: ViewerEvent[]; subs: ViewerSub[]; tactics: ViewerTactics[]; roster: ViewerMan[] | null; final: ViewerFinal | null }

// The parts of an engine frame this reads.
export interface EngineFrame {
  clockMs: number; homeScore: number; awayScore: number; matchState?: string;
  homeShots?: number; awayShots?: number; possessionPct?: number;
  ball: { x: number; y: number; z?: number; controllerId?: number | null; lastToucherId?: number | null };
  players: { id: number; name: string; team: string; role: string; x: number; y: number; facing: number }[];
  events?: { type: string; x: number; y: number; age?: number; playerId?: number | null; ownGoal?: boolean }[];
  tactics?: ViewerOrder[];   // only sent when somebody has an instruction
  substitutionLog?: { clockMs: number; slotId: number; team: string; outName: string; inName: string }[];
}

export const emptyDoc = (seed: number): ViewerDoc =>
  ({ seed, pitchW: 1050, pitchH: 680, goalW: 73, stepMs: 80, frames: [], events: [], roster: [], subs: [], tactics: [], final: null });

// Engine frames are 33ms apart; the viewer wants roughly one in two.
const MIN_GAP_MS = 60;

// Stateful, one per match: a frame repeats every event for ~2.6s and the whole substitution log.
export class ViewerPacker {
  private lastT = -1e9;
  private seen = new Map<string, number>();   // type:player → when it was last taken
  private subsTaken = 0;
  private roster = '';
  private tactics = '[]';

  pack(s: EngineFrame): ViewerBatch {
    const out: ViewerBatch = { frames: [], events: [], subs: [], tactics: [], roster: null, final: null };
    const finished = s.matchState === 'finished';
    for (const e of s.events ?? []) {
      const pid = e.playerId ?? -1, t = Math.round(s.clockMs - (e.age ?? 0));
      const key = `${e.type}:${pid}`, last = this.seen.get(key);
      if (last !== undefined && t - last < 200) continue;   // the same event again (its age is rounded, so t wobbles by 1ms)
      this.seen.set(key, t);
      const own = pid < 0 ? -1 : pid < 11 ? 0 : 1;
      out.events.push({ t, type: e.type, x: e.x, y: e.y, pid, team: e.ownGoal && e.type === 'goal' ? 1 - own : own });
    }
    const log = s.substitutionLog ?? [];
    for (; this.subsTaken < log.length; this.subsTaken++) {
      const b = log[this.subsTaken];
      out.subs.push({ t: b.clockMs, slot: b.slotId, team: b.team, out: b.outName, in: b.inName });
    }
    const orders = JSON.stringify(s.tactics ?? []);
    if (orders !== this.tactics) {
      this.tactics = orders;
      out.tactics.push({ t: Math.round(s.clockMs), on: s.tactics ?? [] });
    }
    const names = s.players.map(p => p.name).join('|');
    if (names !== this.roster) {
      this.roster = names;
      out.roster = s.players.map(p => ({ id: p.id, name: p.name, role: p.role, team: p.team }));
    }
    if (s.clockMs - this.lastT >= MIN_GAP_MS || out.events.length || (finished && s.clockMs > this.lastT)) {
      this.lastT = s.clockMs;
      const p: number[] = [];
      for (const q of s.players) p.push(Math.round(q.x), Math.round(q.y), q.facing);
      out.frames.push({
        t: Math.round(s.clockMs), hs: s.homeScore, as: s.awayScore, p,
        b: [Math.round(s.ball.x), Math.round(s.ball.y), Math.round(s.ball.z ?? 0), s.ball.controllerId ?? -1, s.ball.lastToucherId ?? -1],
      });
      out.final = { hs: s.homeScore, as: s.awayScore, shots: (s.homeShots ?? 0) + (s.awayShots ?? 0), possHome: s.possessionPct ?? 50 };
    }
    if (finished && !this.seen.has('full_time')) {
      this.seen.set('full_time', s.clockMs);
      out.events.push({ t: Math.round(s.clockMs), type: 'full_time', x: 0, y: 0, pid: -1, team: -1 });
    }
    return out;
  }
}
