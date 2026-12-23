// The match viewer's data for a recorded match: one gzipped JSON document beside the recording,
// written by the engine in the same run (--replay-out), so it is the recorded match and not a
// re-simulation of it. The watch screen fetches it whole; the browser does all the playback.
import { createReadStream, createWriteStream, existsSync, openSync, readSync, closeSync, fstatSync, readFileSync, renameSync, rmSync, writeFileSync } from 'node:fs';
import { createGzip, gzipSync } from 'node:zlib';
import { pipeline } from 'node:stream/promises';
import path from 'node:path';
import { DATA_DIR } from './runtime.ts';
import { type RecKind, loadRecording, recordingFor, viewerRel } from './recordings.ts';
import { ViewerPacker, emptyDoc, type EngineFrame } from '../../shared/viewer-pack.ts';

// Where the engine writes while the match runs. Per process, so two recorders cannot share one.
export const viewerRaw = (kind: RecKind, refId: number): string => path.join(DATA_DIR, `recordings/${kind}-${refId}.viewer.${process.pid}.tmp`);

// Publish after a clean finish: check the engine got to the end of the document, compress, rename
// into place. Best effort: without the file the recording still plays (viewerData converts it).
export async function publishViewerData(kind: RecKind, refId: number): Promise<boolean> {
  const raw = viewerRaw(kind, refId), abs = path.join(DATA_DIR, viewerRel(kind, refId)), gz = `${abs}.tmp`;
  try {
    if (!existsSync(raw)) return false;   // an engine older than the flag
    const fd = openSync(raw, 'r'), tail = Buffer.alloc(2);
    try { const size = fstatSync(fd).size; if (size < 2) return false; readSync(fd, tail, 0, 2, size - 2); } finally { closeSync(fd); }
    if (tail.toString() !== '}}') return false;   // cut off: the engine closes `final` and the document last
    await pipeline(createReadStream(raw), createGzip(), createWriteStream(gz));
    renameSync(gz, abs);
    return true;
  } catch (e) {
    console.warn(`[match] viewer data for ${kind} ${refId} not saved (${(e as Error).message}); its recording is unaffected.`);
    return false;
  } finally { discardViewerRaw(kind, refId); try { rmSync(gz, { force: true }); } catch { /* best effort */ } }
}
export function discardViewerRaw(kind: RecKind, refId: number): void {
  try { rmSync(viewerRaw(kind, refId), { force: true }); } catch { /* still open in a dying engine: a stray temp file */ }
}

// The gzipped document, or null when the match was never recorded. A recording from before the
// engine wrote one is converted once and kept.
export function viewerData(kind: RecKind, refId: number, seed: number): Buffer | null {
  const rec = recordingFor(kind, refId);
  if (!rec) return null;
  const abs = path.join(DATA_DIR, viewerRel(kind, refId));
  if (existsSync(abs)) return readFileSync(abs);
  const lines = loadRecording(rec);
  if (!lines.length) return null;   // a row that outlived its file
  const doc = emptyDoc(seed), packer = new ViewerPacker();
  for (const l of lines) {
    let s: EngineFrame;
    try { s = JSON.parse(l) as EngineFrame; } catch { continue; }
    if (typeof s.clockMs !== 'number' || !Array.isArray(s.players)) continue;
    const b = packer.pack(s);
    doc.frames.push(...b.frames); doc.events.push(...b.events); doc.subs.push(...b.subs); doc.tactics!.push(...b.tactics);
    if (b.roster) doc.roster = b.roster;   // the last one: the squad at full time, as the engine writes it
    if (b.final) doc.final = b.final;
  }
  const blob = gzipSync(Buffer.from(JSON.stringify(doc), 'utf8'));
  try { writeFileSync(abs, blob); } catch { /* serve it anyway */ }
  return blob;
}
