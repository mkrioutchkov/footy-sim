// The bench. (1) The match spec carries the club's own reserves: fit men outside the XI, best first,
// one keeper at most, no more than nine. (2) The engine brings on those men and nobody else, each at
// most once and never a keeper outfield. (3) A club with nobody to bring on makes no substitutions.
// (4) A man who came on tires a little instead of being counted as rested.
//
//   npx tsx tools/_bench_test.ts
import { spawn } from 'node:child_process';
import { existsSync, mkdtempSync, rmSync, writeFileSync } from 'node:fs';
import os from 'node:os';
import path from 'node:path';

const tmp = mkdtempSync(path.join(os.tmpdir(), 'footy-bn-'));
process.env.FOOTY_DB = path.join(tmp, 'test.sqlite');
process.env.TACTICS_LLM_API_KEY = '';
let pass = 0, fail = 0;
const check = (c: boolean, m: string): void => { if (c) pass++; else { fail++; console.error(`  ✗ ${m}`); } };

const { db } = await import('../web/backend/db.ts');
const { registerUser } = await import('../web/backend/auth.ts');
const game = await import('../web/backend/game.ts');
const match = await import('../web/backend/match.ts');
const { benchFor } = await import('../web/backend/match/spec.ts');
const { fitnessTick, namesWhoPlayed } = await import('../web/backend/fitness.ts');
const { ENGINE } = await import('../web/backend/match/runtime.ts');

// ── who sits on it ──
interface Man { name: string; role: string; attrs: Record<string, number> }
const attrs = (v: number): Record<string, number> => Object.fromEntries(['pace', 'dribbling', 'passing', 'finishing', 'tackling', 'positioning', 'aggression', 'creativity', 'stamina', 'strength', 'aerial', 'composure', 'reflexes', 'handling'].map(k => [k, v]));
const man = (name: string, role: string, v: number): Man => ({ name, role, attrs: attrs(v) });
{
  const b = benchFor([man('GK2', 'GK', 50), man('GK3', 'GK', 60), ...Array.from({ length: 12 }, (_, i) => man(`O${i}`, i % 2 ? 'CM' : 'CB', 40 + i))]);
  check(b.length === 9, `nine at most (${b.length})`);
  check(b.filter(p => p.role === 'GK').map(p => p.name).join() === 'GK3', 'one keeper, the better one');
  check(b.slice(1).map(p => p.name).join() === 'O11,O10,O9,O8,O7,O6,O5,O4', `then the best eight of the rest (${b.slice(1).map(p => p.name)})`);
  check(benchFor([]).length === 0, 'nobody in reserve, nobody on the bench');
}

// ── the spec ──
const u = registerUser('bencher', 'secret');
const { teamId } = game.newSeasonForUser(u.id, u.username, 'Bench FC', game.DEFAULT_TACTICS);
const fxRow = db.prepare('SELECT id FROM fixtures WHERE (home_team_id = ? OR away_team_id = ?) AND played = 0 ORDER BY round, id LIMIT 1').get(teamId, teamId) as { id: number };
const fx = match.getFixture(fxRow.id)!;
const mineIsHome = fx.home_team_id === teamId, otherId = mineIsHome ? fx.away_team_id : fx.home_team_id;
// My club gets five known reserves on top of its eleven, one of them injured; the other club none.
const slots = db.prepare('SELECT * FROM players WHERE team_id = ? ORDER BY slot').all(teamId) as Record<string, any>[];
db.prepare('DELETE FROM players WHERE team_id IN (?, ?) AND slot > 10').run(teamId, otherId);
const cols = Object.keys(slots[0]).filter(c => c !== 'id');
const add = db.prepare(`INSERT INTO players (${cols.join()}) VALUES (${cols.map(() => '?').join()})`);
[['Reserve Keeper', 'GK'], ['Reserve Back', 'CB'], ['Reserve Mid', 'CM'], ['Reserve Striker', 'CF'], ['Reserve Injured', 'CM']].forEach(([name, role], i) => {
  const like = slots.find(p => p.role === role) ?? slots[1];
  add.run(...cols.map(c => c === 'name' ? name : c === 'slot' ? 11 + i : c === 'role' ? role : c === 'injured_matches' ? (name === 'Reserve Injured' ? 3 : 0) : like[c]));
});
const spec = match.buildSpec(fx) as any, mine = mineIsHome ? spec.home : spec.away, other = mineIsHome ? spec.away : spec.home;
const bench = mine.bench.map((p: Man) => p.name) as string[];
check(mine.players.length === 11 && bench.length === 4 && !bench.includes('Reserve Injured'), `the four fit reserves are on the bench (${bench})`);
check(bench.every(n => !mine.players.some((p: Man) => p.name === n)), 'and none of them is in the XI');
check(Array.isArray(other.bench) && other.bench.length === 0, 'a club of eleven sends an empty bench');

// ── the match ──
if (!existsSync(ENGINE)) console.log('  engine half SKIPPED: no binary (npm run native:build)');
else {
  const run = (seed: number): Promise<any> => new Promise((resolve, reject) => {
    const file = path.join(tmp, `s${seed}.json`);
    writeFileSync(file, JSON.stringify({ ...spec, seed, minutes: 90 }));
    const p = spawn(ENGINE, ['--match', file, '--summary', '--no-debug']); let out = '';
    p.stdout.on('data', d => { out += d; }); p.on('error', reject);
    p.on('close', () => { try { resolve(JSON.parse(out.trim().split(/\r?\n/).at(-1)!)); } catch (e) { reject(e as Error); } });
  });
  const side = mineIsHome ? 'home' : 'away', results = await Promise.all([71, 72, 73].map(run));
  const subs = results.map(r => r.substitutionLog as { slotId: number; team: string; outName: string; inName: string }[]);
  const own = subs.map(l => l.filter(s => s.team === side));
  check(own.flat().length >= 3, `my club made changes (${own.map(l => l.length)})`);
  check(own.flat().every(s => bench.includes(s.inName)), `only its own men came on (${own.flat().map(s => s.inName)})`);
  check(own.every(l => new Set(l.map(s => s.inName)).size === l.length), 'nobody came on twice');
  check(own.flat().every(s => (s.inName === 'Reserve Keeper') === (s.slotId % 11 === 0)), 'the keeper replaces only a keeper');
  check(subs.flat().every(s => s.team === side), 'the club with no reserves changed nobody');
}

// ── the morning after ──
{
  const id = (n: string): number => (db.prepare('SELECT id FROM players WHERE team_id = ? AND name = ?').get(teamId, n) as { id: number }).id;
  db.prepare('UPDATE players SET fitness = 70, injured_matches = 0 WHERE team_id = ?').run(teamId);
  const played = namesWhoPlayed([null, { fixtureId: fx.id, players: [...mine.players, { name: 'Reserve Mid' }].map((p: { name: string }) => ({ name: p.name, team: mineIsHome ? 'home' as const : 'away' as const })) }]);
  check(played.get(teamId)?.has('Reserve Mid') === true && !played.get(teamId)!.has('Reserve Back'), 'the match knows who appeared');
  fitnessTick(fx.league_id, played);
  const fit = (n: string): number => (db.prepare('SELECT fitness FROM players WHERE id = ?').get(id(n)) as { fitness: number }).fitness;
  check(fit('Reserve Mid') < 70 && fit('Reserve Mid') >= 64, `a man who came on lost a little (${fit('Reserve Mid')})`);
  check(fit('Reserve Back') > 85, `a man who stayed on the bench recovered (${fit('Reserve Back')})`);
}
console.log(`\n${fail === 0 ? '✓ PASS' : '✗ FAIL'} — ${pass} passed, ${fail} failed`);
try { db.close(); } catch { /* closed */ }
try { rmSync(tmp, { recursive: true, force: true }); } catch { /* the OS reaps the temp dir */ }
process.exit(fail === 0 ? 0 : 1);
