// A short match that contains what a test needs to see. Tests used to pin a seed, and every balance
// change to the engine moved the goal out of it. The scan is deterministic for a given engine.
import { spawnSync } from 'node:child_process';

export function findMatch(engine: string, minutes: number, wants: (summary: any) => boolean, maxSeeds = 150): number {
  for (let seed = 1; seed <= maxSeeds; seed++) {
    const r = spawnSync(engine, [String(seed), String(minutes), '--summary', '--no-debug'], { encoding: 'utf8', timeout: 60_000 });
    if (r.status === 0 && wants(JSON.parse(r.stdout.trim().split(/\r?\n/).at(-1)!))) return seed;
  }
  throw new Error(`no match of ${minutes} minutes in seeds 1-${maxSeeds} has what this test needs`);
}
export const goals = (s: any): number => s.homeScore + s.awayScore;
