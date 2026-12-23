// The match viewer's data. (1) The document the engine writes (--replay-out) and the one packed from
// the same match's ordinary frames agree: same length, score, goals, squad. (2) Packing takes each
// event once although a frame repeats it for seconds. (3) A recording's document is published only
// when complete, made from the recording when the engine left none, and deleted with it.
// (4) The instructions in force travel with the match, change when the plan or the score does, have a
// label in the viewer, and reach a manager for his own side only while the match is on.
//
//   npx tsx tools/_viewer_test.ts
import { spawnSync } from 'node:child_process';
import { mkdtempSync, rmSync, existsSync, readFileSync, writeFileSync } from 'node:fs';
import { gunzipSync } from 'node:zlib';
import os from 'node:os';
import path from 'node:path';
import { ViewerPacker, emptyDoc, type EngineFrame, type ViewerDoc } from '../web/shared/viewer-pack.ts';

const tmp = mkdtempSync(path.join(os.tmpdir(), 'footy-vw-'));
process.env.FOOTY_DB = path.join(tmp, 'test.sqlite');
process.env.TACTICS_LLM_API_KEY = '';
let pass = 0, fail = 0;
const check = (c: boolean, m: string): void => { if (c) pass++; else { fail++; console.error(`  ✗ ${m}`); } };
const { findMatch, goals: scored } = await import('./find-match.ts');
const m = await import('../web/backend/match.ts');
const { ENGINE } = await import('../web/backend/match/runtime.ts');
const { db } = await import('../web/backend/db.ts');

// ── packing ──
const men = (tag = ''): EngineFrame['players'] => Array.from({ length: 22 }, (_, i) => ({ id: i, name: `P${i}${i === 5 ? tag : ''}`, team: i < 11 ? 'home' : 'away', role: 'CM', x: i, y: i, facing: 0 }));
const frame = (t: number, more: Partial<EngineFrame> = {}): EngineFrame => ({ clockMs: t, homeScore: 0, awayScore: 0, matchState: 'running', ball: { x: 1.6, y: 2, controllerId: null }, players: men(), ...more });
{
  const p = new ViewerPacker(), doc = emptyDoc(1);
  const add = (f: EngineFrame): void => { const b = p.pack(f); doc.frames.push(...b.frames); doc.events.push(...b.events); doc.subs.push(...b.subs); if (b.roster) doc.roster = b.roster; };
  add(frame(0)); add(frame(33)); add(frame(67));
  check(doc.frames.map(f => f.t).join() === '0,67', `frames are thinned to ~66ms (${doc.frames.map(f => f.t)})`);
  check(doc.frames[0].b.join() === '2,2,0,-1,-1', `a loose ball has no controller or toucher (${doc.frames[0].b})`);
  for (let k = 0; k < 40; k++) add(frame(100 + k * 33, { events: [{ type: 'goal', x: 1050, y: 340, age: k * 33 + (k % 2), playerId: 9 }] }));
  check(doc.events.filter(e => e.type === 'goal').length === 1, 'an event repeated for 40 frames is taken once');
  add(frame(5000, { events: [{ type: 'goal', x: 0, y: 340, age: 0, playerId: 9, ownGoal: true }] }));
  check(doc.events.length === 2 && doc.events[0].team === 0 && doc.events[1].team === 1, 'a second goal by the same man is new, and an own goal counts for the other side');
  add(frame(6000, { players: men(' sub'), substitutionLog: [{ clockMs: 5990, slotId: 5, team: 'home', outName: 'P5', inName: 'P5 sub' }] }));
  add(frame(6100, { players: men(' sub'), substitutionLog: [{ clockMs: 5990, slotId: 5, team: 'home', outName: 'P5', inName: 'P5 sub' }] }));
  check(doc.subs.length === 1 && doc.subs[0].out === 'P5' && doc.roster[5].name === 'P5 sub', 'a substitution is taken once and changes the squad');
  const orders: NonNullable<EngineFrame['tactics']> = [[9, 'run_in_behind', -1, 1], [-1, 'high_press', -1, 0.8]];
  const said = [frame(6102, { tactics: orders }), frame(6104, { tactics: orders }), frame(6106)].map(f => p.pack(f).tactics);
  check(said[0].length === 1 && said[0][0].t === 6102 && said[0][0].on.length === 2 && said[1].length === 0, 'instructions are taken once, when they change');
  check(said[2].length === 1 && said[2][0].on.length === 0, 'and taken away when nobody has any');
  add(frame(6110, { matchState: 'finished' })); add(frame(6110, { matchState: 'finished' }));
  check(doc.events.filter(e => e.type === 'full_time').length === 1 && doc.frames.at(-1)!.t === 6110, 'full time is marked once, on the last frame');
}

// ── who may see them, and what they are called ──
{
  const { forSeat } = await import('../web/backend/coordinator.ts');
  const state = { clockMs: 1, tactics: [[3, 'sit_deep', -1, 1], [14, 'press_hard', -1, 1], [-1, 'push_up', -1, 1], [-2, 'high_press', -1, 1]] };
  const seen = (seat: 'home' | 'away' | 'spectator'): string => (forSeat(state, seat).tactics as [number][]).map(o => o[0]).join();
  check(seen('home') === '3,-1' && seen('away') === '14,-2' && seen('spectator') === '', `each manager is sent his own side's instructions (${seen('home')} | ${seen('away')} | ${seen('spectator')})`);
  const { VALID_KINDS, TEAM_KIND_SET } = await import('../web/backend/tactics.ts');
  const page = readFileSync(new URL('../web/frontend/public/viewer.html', import.meta.url), 'utf8');
  const keys = (table: string): Set<string> => new Set([...(page.match(new RegExp(`const ${table}=\\{([\\s\\S]*?)\\n  \\};`))?.[1] ?? '').matchAll(/(\w+):\s*['[]/g)].map(m => m[1]));
  const man = keys('MAN_KIND'), team = keys('TEAM_KIND');
  const missing = [...VALID_KINDS].filter(k => !(TEAM_KIND_SET.has(k) ? team : man).has(k));
  check(missing.length === 0, `every instruction has a label in the viewer (missing: ${missing})`);
}

// ── the engine's document against its own frames ──
if (!existsSync(ENGINE)) console.log('  engine half SKIPPED: no binary (npm run native:build)');
else {
  const out = path.join(tmp, 'doc.json'), SEED = findMatch(ENGINE, 4, x => scored(x) > 0);
  const r = spawnSync(ENGINE, [String(SEED), '4', '--no-debug', '--replay-out', out], { encoding: 'utf8', maxBuffer: 1 << 30 });
  const doc = JSON.parse(readFileSync(out, 'utf8')) as ViewerDoc, packer = new ViewerPacker(), mine = emptyDoc(SEED), lines = r.stdout.trim().split(/\r?\n/);
  for (const l of lines) { const b = packer.pack(JSON.parse(l) as EngineFrame); mine.frames.push(...b.frames); mine.events.push(...b.events); if (b.roster) mine.roster = b.roster; if (b.final) mine.final = b.final; }
  const goals = (d: ViewerDoc): string => d.events.filter(e => e.type === 'goal').map(e => `${e.pid}/${e.team}`).join();
  check(doc.seed === SEED && doc.stepMs === 80, 'the document names its seed and spacing');
  check(doc.frames.length > 2500 && doc.frames.every((f, i) => f.p.length === 66 && (i === 0 || f.t > doc.frames[i - 1].t)), `22 men in every keyframe, in order (${doc.frames.length})`);
  check(doc.frames.at(-1)!.t === mine.frames.at(-1)!.t, 'both end on the whistle');
  check(goals(doc) !== '' && goals(doc) === goals(mine), `same goals either way (${goals(doc)} vs ${goals(mine)})`);
  check(JSON.stringify(doc.roster) === JSON.stringify(mine.roster), 'same squad either way');
  check(doc.final!.hs === mine.final!.hs && doc.final!.as === mine.final!.as && doc.final!.shots === mine.final!.shots, 'same final line either way');
  check(['kickoff', 'full_time', 'tackle'].every(t => doc.events.some(e => e.type === t)), 'the engine\'s document carries the full event log');

  check(Array.isArray(doc.tactics) && doc.tactics.length === 0, 'a match without instructions says so');
  // The same match with a plan: one order for the whole match, one until the goal, one from a shout at 1'.
  const spec = path.join(tmp, 'plan.json'), out2 = path.join(tmp, 'doc2.json');
  const shout = [{ playerId: 9, kind: 'run_in_behind' }, { playerId: 12, kind: 'man_mark', targetId: 9 }, { teamScope: 1, playerId: -1, kind: 'high_press', when: { scoreState: 'drawing' } }];
  writeFileSync(spec, JSON.stringify({ seed: SEED, minutes: 4, directives: shout.slice(0, 1), timeline: [{ atMs: 60_000, directives: shout }] }));
  const r2 = spawnSync(ENGINE, ['--match', spec, '--no-debug', '--replay-out', out2], { encoding: 'utf8', maxBuffer: 1 << 30 });
  const told = JSON.parse(readFileSync(out2, 'utf8')) as ViewerDoc, packer2 = new ViewerPacker(), seen2: NonNullable<ViewerDoc['tactics']> = [];
  for (const l of r2.stdout.trim().split(/\r?\n/)) seen2.push(...packer2.pack(JSON.parse(l) as EngineFrame).tactics);
  const at = (ms: number): string => (told.tactics!.filter(x => x.t <= ms).at(-1)?.on ?? []).map(o => `${o[0]}:${o[1]}`).join();
  check(at(30_000) === '9:run_in_behind', `the standing order is in force from the start (${at(30_000)})`);
  check(at(60_200) === '9:run_in_behind,12:man_mark,-2:high_press', `a shout joins it (${at(60_200)})`);
  const firstGoal = told.events.find(e => e.type === 'goal' && e.t > 60_500);
  if (firstGoal) check(!at(firstGoal.t + 300).includes('high_press'), 'an order for a drawn match ends with the goal');
  check(JSON.stringify(seen2.map(x => x.on)) === JSON.stringify(told.tactics!.map(x => x.on)), 'the frames of the same match say the same');

  // ── stored beside the recording ──
  const file = (id: number): string => path.join(tmp, `recordings/fixture-${id}.viewer.json.gz`);
  await m.persistRecording('fixture', 1, lines.filter((_, i) => i % 8 === 0 || i === lines.length - 1));
  writeFileSync(m.viewerRaw('fixture', 1), readFileSync(out));
  check(await m.publishViewerData('fixture', 1) && existsSync(file(1)) && !existsSync(m.viewerRaw('fixture', 1)), 'a complete document is published and its raw file removed');
  check(gunzipSync(m.viewerData('fixture', 1, SEED)!).equals(readFileSync(out)), 'and served byte for byte');
  await m.persistRecording('fixture', 2, lines.filter((_, i) => i % 8 === 0 || i === lines.length - 1));
  writeFileSync(m.viewerRaw('fixture', 2), readFileSync(out).subarray(0, 50_000));
  check(!(await m.publishViewerData('fixture', 2)) && !existsSync(file(2)) && !existsSync(m.viewerRaw('fixture', 2)), 'a cut-off document is thrown away');
  const conv = JSON.parse(gunzipSync(m.viewerData('fixture', 2, SEED)!).toString()) as ViewerDoc;
  check(conv.frames.length > 500 && goals(conv) === goals(doc) && existsSync(file(2)), `a recording without one is converted and kept (${conv.frames.length} keyframes)`);
  check(m.viewerData('fixture', 3, SEED) === null, 'a match that was never recorded has none');
  m.purgeRecordings('fixture', [1]); m.pruneRecordings({ keep: 0 });
  check(!existsSync(file(1)) && !existsSync(file(2)), 'deleting a recording deletes its document');
}
console.log(`\n${fail === 0 ? '✓ PASS' : '✗ FAIL'} — ${pass} passed, ${fail} failed`);
try { db.close(); } catch { /* closed */ }
try { rmSync(tmp, { recursive: true, force: true }); } catch { /* OS reaps the temp dir */ }
process.exit(fail === 0 ? 0 : 1);
