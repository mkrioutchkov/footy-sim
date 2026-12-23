// The match viewer's data. (1) The document the engine writes (--replay-out) and the one packed from
// the same match's ordinary frames agree: same length, score, goals, squad. (2) Packing takes each
// event once although a frame repeats it for seconds. (3) A recording's document is published only
// when complete, made from the recording when the engine left none, and deleted with it.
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
  add(frame(6110, { matchState: 'finished' })); add(frame(6110, { matchState: 'finished' }));
  check(doc.events.filter(e => e.type === 'full_time').length === 1 && doc.frames.at(-1)!.t === 6110, 'full time is marked once, on the last frame');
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

  // ── stored beside the recording ──
  const at = (id: number): string => path.join(tmp, `recordings/fixture-${id}.viewer.json.gz`);
  await m.persistRecording('fixture', 1, lines.filter((_, i) => i % 8 === 0 || i === lines.length - 1));
  writeFileSync(m.viewerRaw('fixture', 1), readFileSync(out));
  check(await m.publishViewerData('fixture', 1) && existsSync(at(1)) && !existsSync(m.viewerRaw('fixture', 1)), 'a complete document is published and its raw file removed');
  check(gunzipSync(m.viewerData('fixture', 1, SEED)!).equals(readFileSync(out)), 'and served byte for byte');
  await m.persistRecording('fixture', 2, lines.filter((_, i) => i % 8 === 0 || i === lines.length - 1));
  writeFileSync(m.viewerRaw('fixture', 2), readFileSync(out).subarray(0, 50_000));
  check(!(await m.publishViewerData('fixture', 2)) && !existsSync(at(2)) && !existsSync(m.viewerRaw('fixture', 2)), 'a cut-off document is thrown away');
  const conv = JSON.parse(gunzipSync(m.viewerData('fixture', 2, SEED)!).toString()) as ViewerDoc;
  check(conv.frames.length > 500 && goals(conv) === goals(doc) && existsSync(at(2)), `a recording without one is converted and kept (${conv.frames.length} keyframes)`);
  check(m.viewerData('fixture', 3, SEED) === null, 'a match that was never recorded has none');
  m.purgeRecordings('fixture', [1]); m.pruneRecordings({ keep: 0 });
  check(!existsSync(at(1)) && !existsSync(at(2)), 'deleting a recording deletes its document');
}
console.log(`\n${fail === 0 ? '✓ PASS' : '✗ FAIL'} — ${pass} passed, ${fail} failed`);
try { db.close(); } catch { /* closed */ }
try { rmSync(tmp, { recursive: true, force: true }); } catch { /* OS reaps the temp dir */ }
process.exit(fail === 0 ? 0 : 1);
