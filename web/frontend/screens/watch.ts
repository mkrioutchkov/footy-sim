// ── watching a match ── The viewer itself is public/viewer.html, the same page a standalone replay
// (tools/replay) is built from; it runs in a frame here and owns the pitch, the feed and every
// playback control. This screen decides what to feed it:
//   • a recorded match   → GET /api/replay, handed over whole
//   • anything else      → the /ws/match stream, packed frame by frame: a live match you can shout
//                          at (?live=1), a re-sim from a shout log (?shouts=1), or a re-sim of a
//                          fixture nobody recorded
// and keeps the parts that are the game's and not the viewer's: the title bar, the shout box, errors.
// The viewer labels each player with his instructions; it is told which side is yours and shows that one.
import { api } from '../api.ts';
import type { DirectiveT, PlanT } from '../api.ts';
import { h } from '../ui/dom.ts';
import { root } from '../ui/shell.ts';
import { describeDirective, pname, setDirectiveNames } from './directives.ts';
import { ViewerPacker, emptyDoc, type EngineFrame, type ViewerBatch, type ViewerDoc } from '../../shared/viewer-pack.ts';

interface ViewerApi {
  append(b: ViewerBatch): void; seek(ms: number): void; setPaused(on: boolean): void; finish(): void;
  play(): void; pause(): void; readonly time: number; readonly duration: number;
}
interface ViewerWindow extends Window {
  FootyViewer?: { boot(doc: ViewerDoc, opts?: { stream?: boolean; side?: Side | null; onPause?: (on: boolean) => void; onSpeed?: (x: number) => void }): ViewerApi };
}
interface TacticsReceipt {
  error?: string; formation?: string; note?: string; changed?: string;
  motivation?: { playerId: number; moraleDelta: number; reaction?: string }[]; plan?: PlanT | null; directives?: DirectiveT[];
}
type Weather = 'clear' | 'rain' | 'wind';
type Side = 'home' | 'away';
type WatchMessage = EngineFrame & { homeName?: string; awayName?: string; seed?: number; weather?: Weather; tacticsReceipt?: TacticsReceipt; error?: string };

let activeWs: WebSocket | null = null;
let watchEpoch = 0;   // bumped on every teardown, so a superseded screenWatch can tell it was
export function teardownWatch(): void {
  watchEpoch++;
  try { activeWs?.close(); } catch { /* already closing */ }
  activeWs = null;   // everything on screen lives under root, which the next screen replaces
}

export async function screenWatch(fixtureId: number, shouts = false, live = false, startMs = 0, cup = false): Promise<void> {
  teardownWatch();
  const epoch = watchEpoch, gone = (): boolean => epoch !== watchEpoch;
  document.title = 'Match viewer · Footy Manager';
  if (cup) { live = false; shouts = false; }   // a cup tie is only ever watched back

  // ── the screen ──
  const titleEl = h('span', { class: 'wv-title' }, 'Match');
  const badge = h('span', { class: 'pill', style: 'display:none' });
  const weatherEl = h('span', { class: 'pill', style: 'display:none' });
  const frame = h('iframe', { class: 'wv-frame', src: '/viewer.html', title: 'Match viewer' }) as HTMLIFrameElement;
  const status = h('div', { class: 'wv-status', role: 'status', 'aria-live': 'polite' }, h('div', { class: 'spin' }, 'Loading the match…'));
  const side = h('div', { class: 'wv-side' });
  root.replaceChildren(h('div', { class: 'wv' },
    h('div', { class: 'wv-bar' },
      h('button', { class: 'ghost small', onclick: () => { location.hash = '#/'; } }, '← Back'),
      titleEl, badge, weatherEl,
      live ? '' : h('button', { class: 'ghost small', style: 'margin-left:auto', onclick: () => { location.hash = `#/report/${fixtureId}${cup ? '?cup=1' : ''}`; } }, 'Report')),
    h('div', { class: 'wv-main' }, h('div', { class: 'wv-stage' }, frame, status), ...(live ? [side] : []))));

  const fail = (msg: string): void => {
    if (gone()) return;
    const retry = h('button', { class: 'primary small', onclick: () => void screenWatch(fixtureId, shouts, live, startMs, cup) }, 'Retry') as HTMLButtonElement;
    status.setAttribute('role', 'alert');
    status.replaceChildren(h('div', { class: 'err' }, msg),
      h('div', { class: 'row', style: 'justify-content:center' }, retry, h('button', { class: 'ghost small', onclick: () => { location.hash = '#/'; } }, '← Back')));
    status.style.display = '';
    retry.focus();
  };
  const ready = (): void => { status.style.display = 'none'; if (!live) frame.contentWindow?.focus(); };   // so its keyboard shortcuts work at once
  const setInfo = (home: string, away: string, weather: Weather | undefined, label: string, tip: string): void => {
    titleEl.textContent = `${home} v ${away}`;
    document.title = `${home} v ${away} · Footy Manager`;
    badge.textContent = label; badge.title = tip; badge.style.display = '';
    if (weather && weather !== 'clear') {
      weatherEl.textContent = weather === 'rain' ? '🌧 Rain' : '🌬 Wind';
      weatherEl.title = weather === 'rain' ? 'Wet pitch — the ball skids further' : 'Windy — long balls and crosses drift';
      weatherEl.style.display = '';
    }
  };

  const viewerLoaded = new Promise<NonNullable<ViewerWindow['FootyViewer']>>((resolve, reject) => {
    frame.addEventListener('load', () => {
      const v = (frame.contentWindow as ViewerWindow | null)?.FootyViewer;
      if (v) resolve(v); else reject(new Error('viewer missing'));
    }, { once: true });
  });
  viewerLoaded.catch(() => { /* reported where it is awaited */ });

  // ── a recorded match ──
  if (!live && !shouts) {
    try {
      const res = await fetch(`/api/replay?${cup ? 'cup' : 'fixture'}=${fixtureId}`);
      if (gone()) return;
      if (res.ok) {
        const info = JSON.parse(decodeURIComponent(res.headers.get('x-match') ?? '%7B%7D')) as { home?: string; away?: string; weather?: Weather; side?: Side | null };
        const doc = await res.json() as ViewerDoc;
        const viewer = await viewerLoaded;
        if (gone()) return;
        const home = info.home ?? 'Home', away = info.away ?? 'Away';
        const v = viewer.boot({ ...doc, names: { home, away } }, { side: info.side ?? null });
        setInfo(home, away, info.weather, '📹 Recorded', 'This is the match as it was played.');
        if (startMs > 0) v.seek(startMs);   // a report's timeline links to the moment
        ready();
        return;
      }
      if (cup || res.status !== 404) { fail(((await res.json().catch(() => null)) as { error?: string } | null)?.error ?? 'Could not load this match.'); return; }
      // 404: never recorded. Fall through and play it.
    } catch { fail('Could not load the match viewer. Check that the game server is running.'); return; }
  }

  // ── a match that has to be played to be seen ──
  // Not for a live one: that must reach full time unplayed, so the shout-driven result is the one that counts.
  if (!live) api.playFixture(fixtureId).catch(() => { /* already played */ });
  const myTeam = await api.team().catch(() => null);
  if (gone()) return;
  let viewer: NonNullable<ViewerWindow['FootyViewer']>;
  try { viewer = await viewerLoaded; } catch { fail('Could not load the match viewer.'); return; }
  if (gone()) return;

  const wsUrl = `${location.protocol === 'https:' ? 'wss' : 'ws'}://${location.host}/ws/match?fixture=${fixtureId}${shouts ? '&shouts=1' : ''}${live ? '&live=1' : ''}`;
  const ws = new WebSocket(wsUrl);
  activeWs = ws;
  const send = (msg: unknown): void => { if (ws.readyState === WebSocket.OPEN) ws.send(JSON.stringify(msg)); };
  const box = live ? shoutBox(myTeam?.players.slice(0, 11).map((p, i) => ({ id: i, name: p.name })) ?? [], (myTeam?.plan?.directives as DirectiveT[] | undefined) ?? [], send) : null;
  if (box) side.append(box.el);
  ws.onopen = () => box?.enable(true);

  const packer = new ViewerPacker();
  let v: ViewerApi | null = null, finished = false, pausedAt = -1e9;
  ws.onmessage = (ev) => {
    if (gone()) return;
    let msg: WatchMessage;
    try { msg = JSON.parse(ev.data as string) as WatchMessage; } catch { return; }
    if (msg.error) { finished = true; fail(msg.error); try { ws.close(); } catch { /* closing */ } return; }
    if (msg.tacticsReceipt) { box?.receipt(msg.tacticsReceipt); return; }
    if (typeof msg.clockMs !== 'number' || !Array.isArray(msg.players)) return;
    if (!v) {
      const home = msg.homeName ?? 'Home', away = msg.awayName ?? 'Away';
      v = viewer.boot({ ...emptyDoc(msg.seed ?? 0), roster: msg.players.map(p => ({ id: p.id, name: p.name, role: p.role, team: p.team })), names: { home, away } },
        { stream: true, side: home === myTeam?.name ? 'home' : away === myTeam?.name ? 'away' : null, onPause: (on) => { pausedAt = performance.now(); send({ type: on ? 'pause' : 'resume' }); }, onSpeed: (x) => send({ type: 'speed', value: x }) });
      if (live) setInfo(home, away, msg.weather, '🔴 LIVE', 'Live match — the result counts.');
      else if (shouts) setInfo(home, away, msg.weather, '⚙ Re-sim', 'Played again from your shouts.');
      else setInfo(home, away, msg.weather, '⚙ Re-simulated', 'Not recorded — played again on the latest engine, so the score may differ from the league table.');
      ready();
    }
    const b = packer.pack(msg);
    if (b.roster) setDirectiveNames(b.roster);
    if (b.frames.length || b.events.length || b.tactics.length) v.append(b);
    if (box && msg.homeName && typeof msg.possessionPct === 'number') box.possession(msg.homeName === myTeam?.name ? msg.possessionPct : 100 - msg.possessionPct);
    // The match's own state wins (another manager paused it, or a spectator's pause was refused),
    // except for the moment our own click is still on its way there.
    if (msg.matchState && performance.now() - pausedAt > 1200) v.setPaused(msg.matchState === 'paused');
    if (msg.matchState === 'finished' && !finished) { finished = true; v.finish(); box?.enable(false); }
  };
  ws.onclose = () => {
    box?.enable(false);
    if (gone() || finished) return;
    fail(v ? 'Connection lost before full time.' : 'The match could not be started.');
  };
}

// ── the shout box ── type an order, see what was understood. Live matches only: everywhere else the
// match is already decided.
function shoutBox(names: { id: number; name: string }[], standing: DirectiveT[], send: (msg: unknown) => void) {
  setDirectiveNames(names);
  let active = standing;
  const poss = h('span', { class: 'muted', style: 'font-size:11px' });
  const plan = h('div', { class: 'tactics-receipt', style: 'border-bottom:1px solid var(--line);padding-bottom:7px;margin-bottom:7px;max-height:none' });
  const drawPlan = (): void => plan.replaceChildren(
    h('div', { class: 'between', style: 'font-size:12px;margin-bottom:3px' }, h('span', { class: 'muted' }, '📋 Active tactics'), poss),
    ...(active.length ? active.map(d => h('div', { class: 'receipt-line', style: 'font-size:12px' }, '• ' + describeDirective(d)))
      : [h('div', { class: 'muted', style: 'font-size:12px' }, 'No standing instructions — shout to set the plan.')]));
  drawPlan();
  const out = h('div', { class: 'tactics-receipt', 'aria-live': 'polite' });
  const ta = h('textarea', { class: 'tactics-input', rows: '3', 'aria-label': 'Shout at your team',
    placeholder: 'Shout at your team — "mark their striker, everyone push up", or rev them up: "come on Lange, sort it out".' }) as HTMLTextAreaElement;
  const waiting = (t: string): void => out.replaceChildren(h('div', { class: 'muted' }, t));
  const shout = (): void => { const text = ta.value.trim(); if (text) { waiting('Applying…'); send({ type: 'tactics', text }); } };
  ta.addEventListener('keydown', (e) => { if ((e.ctrlKey || e.metaKey) && e.key === 'Enter') { e.preventDefault(); shout(); } });
  const apply = h('button', { class: 'primary small', title: 'Apply your shout (Ctrl+Enter)', onclick: shout }, 'Shout') as HTMLButtonElement;
  const gkUp = h('button', { class: 'ghost small', title: 'Send your keeper up for late corners', onclick: () => { waiting('Sending keeper up…'); send({ type: 'gk_up', value: 1 }); } }, '⬆ Keeper up') as HTMLButtonElement;
  const enable = (on: boolean): void => { ta.disabled = apply.disabled = gkUp.disabled = !on; };
  enable(false);
  const receipt = (r: TacticsReceipt): void => {
    if (r.error) { out.replaceChildren(h('div', { class: 'warn' }, '⚠ ' + r.error)); return; }
    const lines: HTMLElement[] = [], changed = (r.changed ?? '').trim(), note = (r.note ?? '').trim(), summary = (r.plan?.summary ?? '').trim();
    if (r.plan?.directives) { active = r.plan.directives; drawPlan(); }
    if (r.formation) lines.push(h('div', { class: 'ok' }, `✓ Shape → ${r.formation}`));
    if (changed) lines.push(h('div', { class: 'ok' }, '✓ ' + changed));
    for (const m of r.motivation ?? []) {
      const up = m.moraleDelta > 0;
      lines.push(h('div', { class: 'receipt-line ' + (up ? 'up' : 'down') }, `${up ? '▲' : '▼'} ${pname(m.playerId)} ${up ? '+' : ''}${m.moraleDelta} morale${m.reaction ? ` — “${m.reaction}”` : ''}`));
    }
    if (summary) lines.push(h('div', { style: 'font-style:italic;color:var(--accent);margin:6px 0 2px;line-height:1.4' }, `“${summary}”`));
    if (note) lines.push(h('div', { class: 'muted' }, '• ' + note));
    if (!lines.length) lines.push(h('div', { class: 'muted' }, "Couldn't read that as an order or a word to the players."));
    out.replaceChildren(...lines);
    if (changed || r.formation || r.motivation?.length) ta.value = '';
  };
  return {
    el: h('div', { class: 'wv-shout' }, h('h3', {}, '📣 Shouts'), plan, ta, h('div', { class: 'row', style: 'gap:6px;margin:8px 0' }, apply, gkUp), out),
    enable, receipt, possession: (pct: number): void => { poss.textContent = `Possession ${Math.round(pct)}%`; },
  };
}
