import { spawnSync } from 'node:child_process';
import { mkdtempSync, readFileSync, rmSync } from 'node:fs';
import { tmpdir } from 'node:os';
import path from 'node:path';

interface Summary {
  clockMs: number;
  passes: number;
  stuckCarrierAlerts: number;
  slideTackleDistanceAlerts: number;
  ownPassGoals: number;
  unknownLooseGoals: number;
  passSelection?: { pressuredReceptions: number };
  marking?: { finalThirdSamples: number };
  qualityFlags?: Record<string, number>;
}

import { resolveEngine } from '../web/backend/engine-path.ts';
const executable = resolveEngine(path.resolve(process.cwd(), 'build'));

function assert(condition: boolean, message: string): void {
  if (!condition) throw new Error(message);
}

function summary(seed: number, minutes: number): Summary {
  const result = spawnSync(executable, [String(seed), String(minutes), '--summary', '--no-debug'], {
    encoding: 'utf8',
    maxBuffer: 16 * 1024 * 1024,
  });
  assert(result.status === 0, result.stderr || `seed ${seed} failed to run`);
  const line = result.stdout.trim().split(/\r?\n/).at(-1);
  assert(Boolean(line), `seed ${seed} did not produce JSON`);
  return JSON.parse(line!) as Summary;
}

for (const seed of [102, 103]) {
  const state = summary(seed, 20);
  assert(state.clockMs >= 20 * 60_000 - 20, `seed ${seed} did not reach twenty minutes`);
  assert(state.stuckCarrierAlerts === 0, `seed ${seed} generated stuck carriers`);
  assert(state.slideTackleDistanceAlerts === 0, `seed ${seed} generated tackle launches`);
  assert(state.ownPassGoals === 0, `seed ${seed} generated an own-pass goal`);
  assert(state.unknownLooseGoals === 0, `seed ${seed} generated an unknown loose-ball goal`);
  assert((state.qualityFlags?.restart_law_violation ?? 0) === 0, `seed ${seed} released a restart with players standing illegally (Law 14/16)`);
  // Round-60: a save threw the ball 3 m and back in mid-air, and every flag was blind to it.
  assert(state.qualityFlags?.phantom_deflection === 0, `seed ${seed}: the loose ball jumped, or turned with nobody near it`);
  // Round-62: the kick-off reaches the man it is meant for, and men run at a corner.
  assert(state.qualityFlags?.kickoff_misdirected === 0, `seed ${seed}: a team-mate stood in the way of the kick-off`);
  assert(state.qualityFlags?.static_corner === 0, `seed ${seed}: a corner was swung in with nobody running at goal`);
  assert(state.passSelection?.pressuredReceptions !== undefined, `seed ${seed} lacks pass selection telemetry`);
  assert((state.marking?.finalThirdSamples ?? 0) > 0, `seed ${seed} lacks marking telemetry`);
}

// Nobody moves faster than a human for more than a blink. Round-52 gave the man on the ball a
// braking glide that also ran for keepers holding it and for restart takers, who are moved
// elsewhere: they rubber-banded up to 23 m in a second, and no summary metric noticed.
// The half-time and post-goal walks are compressed time and are skipped.
interface ReplayDoc { frames: { t: number; b: number[]; p: number[] }[]; events: { t: number; type: string }[] }
const LURCH_SPEED = 160;        // px/s = 16 m/s
const LURCH_FRAMES = 3;         // consecutive replay frames (~0.25 s)
const WALK_BACK_MS = 45_000;
// Round-62: after a goal and at half time the ball is carried back to the middle. It used to be there
// in the next tick, half the pitch away.
const BALL_HOP = 60;            // px between two replay frames: the hardest shot covers 40
const BALL_BACK_MS = 16_000;

function lurches(seed: number, minutes: number): string[] {
  const dir = mkdtempSync(path.join(tmpdir(), 'footy-scenario-'));
  const file = path.join(dir, 'match.json');
  try {
    const run = spawnSync(executable, [String(seed), String(minutes), '--no-debug', '--frame-sample', '1000000', '--replay-out', file], {
      encoding: 'utf8',
      maxBuffer: 16 * 1024 * 1024,
    });
    assert(run.status === 0, run.stderr || `seed ${seed} failed to write a replay`);
    const doc = JSON.parse(readFileSync(file, 'utf8')) as ReplayDoc;
    const breaks = doc.events.filter(e => e.type === 'half_time' || e.type === 'goal').map(e => e.t);
    const streak = new Array<number>(22).fill(0);
    const found: string[] = [];
    for (let i = 1; i < doc.frames.length; i++) {
      const a = doc.frames[i - 1], b = doc.frames[i];
      const secs = (b.t - a.t) / 1000;
      const hop = Math.hypot(b.b[0] - a.b[0], b.b[1] - a.b[1]);
      if (hop > BALL_HOP && breaks.some(t => b.t >= t && b.t < t + BALL_BACK_MS)) found.push(`the ball jumped ${(hop / 10).toFixed(0)} m at ${(b.t / 1000).toFixed(1)}s`);
      if (secs <= 0 || breaks.some(t => b.t >= t && b.t < t + WALK_BACK_MS)) { streak.fill(0); continue; }
      for (let id = 0; id < 22; id++) {
        const speed = Math.hypot(b.p[3 * id] - a.p[3 * id], b.p[3 * id + 1] - a.p[3 * id + 1]) / secs;
        streak[id] = speed > LURCH_SPEED ? streak[id] + 1 : 0;
        if (streak[id] === LURCH_FRAMES) found.push(`player ${id} at ${(b.t / 1000).toFixed(1)}s`);
      }
    }
    return found;
  } finally {
    rmSync(dir, { recursive: true, force: true });
  }
}

for (const seed of [1110, 2312]) {
  const found = lurches(seed, 20);
  assert(found.length === 0, `seed ${seed}: someone moved faster than ${LURCH_SPEED / 10} m/s, or the ball jumped: ${found.slice(0, 5).join(', ')}`);
}

console.log('native scenarios passed: 20-minute flow, restart, tackle, loose-goal and lurch guards');
