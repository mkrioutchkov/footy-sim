# tools/replay — the standalone match-replay viewer

Turns a deterministic engine run into **one self-contained HTML file** you can
open, scrub, and hand to anyone. This is the artifact the owner watches after a
balance round: no server, no build step, no network.

Until Round-31 this lived only in a session scratch directory and was rebuilt by
hand each round. It now lives here.

## Pipeline

```
./build/live.exe SEED MINUTES --replay-out match.json     the engine writes the viewer's data
        │                                                 (engine/replay_out.h: ~12.5 fps, ~250 KB a minute)
        ▼
tools/replay/build_viewer.py                              inline it into web/frontend/public/viewer.html
        ▼
   replay.html                                            standalone, ~9 MB for a 35-min match
```

The viewer page is the game's own: the match screen (`web/frontend/screens/watch.ts`) runs the
same file in a frame. Change it once and both change.

A trace you already have still converts: `export_match.py` turns a `--trace` file into the same
`match.json`, and `export_arena.py` does it for an arena drill.

One-shot driver:

```bash
bash tools/replay/make_replay.sh            # seed 13, 35 min  → build/replay/replay.html
bash tools/replay/make_replay.sh 117 20     # seed 117, 20 min
ARENA=5 bash tools/replay/make_replay.sh 117 10   # arena drill instead of a match
```

Or run the steps yourself — every input is an environment override, so nothing
needs editing in place:

```bash
mkdir -p build/replay
./build/live.exe 13 35 --no-debug --frame-sample 1000000 --replay-out build/replay/match.json > /dev/null
python3 tools/replay/build_viewer.py build/replay/match.json build/replay/replay.html

# from a trace
./build/live.exe 13 35 --trace build/replay/m13.bin --no-debug
EXPORT_BIN=build/replay/m13.bin EXPORT_SEED=13 EXPORT_MINUTES=35 \
  EXPORT_OUT=build/replay/match.json python3 tools/replay/export_match.py
python3 tools/replay/build_viewer.py build/replay/match.json build/replay/replay.html
```

| variable | meaning | default |
|---|---|---|
| `EXPORT_BIN` | trace to read | `$REPLAY_DIR/match.bin` |
| `EXPORT_SEED` | seed the trace was run with | `13` (`117` for arena) |
| `EXPORT_MINUTES` | minutes the trace covers | `35` (`10` for arena) |
| `EXPORT_ARENA` | drill id (`export_arena.py` only) | `5` |
| `EXPORT_OUT` | json to write | `$REPLAY_DIR/match.json` |
| `EXPORT_STEP_MS` | frame downsample step | `80` |
| `REPLAY_DIR` | working directory for all of the above | `build/replay` |
| `KEEP_TRACE` | `make_replay.sh`: keep the `.bin` | unset (deleted) |

`EXPORT_SEED`/`EXPORT_MINUTES` must match the trace: the roster, the sub log and
the final line come from a *second* `--summary` run of the same seed, which only
agrees with the trace because the engine is deterministic.

**Traces are large** — roughly 8 MB per simulated minute (a 35-minute match is
~290 MB). `make_replay.sh` deletes the trace when it is done. Everything lands in
`build/replay/`, which is gitignored.

`SPEC=match.json bash tools/replay/make_replay.sh` plays a match spec instead of a seed (clubs, benches,
instructions; a side it leaves out is the exhibition one).

## What the viewer does

`web/frontend/public/viewer.html` is a single-file canvas renderer over those frames.
Its non-obvious behaviour, all of it earned against a specific observed bug:

- **Cubic-spline player interpolation.** Frames are 80 ms apart; positions go
  through a stateless cubic B-spline over 4 keyframes, which low-passes the
  sub-keyframe jockey zigzag (most tackles flap laterally at ~the keyframe
  period, and plain lerp aliases that into a kink at every keyframe). The convex
  hull means no overshoot; it falls back to lerp across teleport-scale jumps.
- **Smoothed facing.** Renders `render_facing` (the engine's low-passed display
  copy, TRACE_VERSION 3), not the raw `facing`. Raw angles shimmer. Analysis
  tools keep reading `facing` — that is the engine's truth and gates the vision
  cone.
- **Possession-ring cross-fade** plus a separate *touch* flash. The ring only
  followed `controller_id`, so one-touch plays and deflections never lit up; the
  exporter's `last_toucher_id` change-list drives the flash.
- **HALF TIME / FULL TIME break cards** from the engine's own break window.
  The engine emits `full_time` and returns without writing a frame at that
  instant, which is why the exporter always force-keeps the final frame.
- **One goal-cut discontinuity rule** (Round-30) replacing the earlier
  halftime-only special case: any large positional jump between keyframes is a
  cut, so interpolation is suppressed rather than smeared across the pitch.
- **`scoreAt` correction for goals that precede their keyframe.** A goal event
  can land up to one downsample step (80 ms) *before* the frame that records the
  new score, so the celebration card — drawn at the goal instant — read the
  pre-goal scoreline. `scoreAt()` replays the goal list on top of the raw frame
  score.
- **Own-goal scoreboard fix.** The crediting side comes from the score *delta*
  across the goal instant, never from the toucher's team, so the card can never
  disagree with the scorebug beside it.
- **Substitution toasts naming both men.** A trace `sub` event is fixed-width and
  carries only the pitch *slot*, which the end-of-match roster resolves to the man
  who came ON — the departing man exists nowhere else in the trace. The exporter
  joins the engine's summary-side `substitutionLog` on `(clockMs, slotId)`.
- **450 ms tackle-animation latch.** `tackleAnim` drops before the pose should,
  so the slide/poke pose is latched from onset.
- **Duel event cues** for `takeon_lost` and `chop`.
- **Time-aware names via the sub log** (Round-35). The exported roster is the
  END-of-match squad, so every event on a substituted slot named the wrong man —
  three of seven seed-151 goal cards were mislabeled (50' "Cannavaro" for
  Ronaldo's goal). `name(pid, ms)` walks the slot's substitution log: before a
  sub's instant the man on the pitch is that sub's `out`. All toast, ticker,
  flash-card and scrubber-mark sites pass their event time, and since Round-58 so
  does the line-up panel: it lists the men on the pitch at the playhead.
- **Carried-ball magnetization** (Round-35, owner: "ball seems to teleport a
  tiny amount while at feet"). The engine's carry glue closes each knock at a
  rate cap in 2–4 ticks (~65 ms), so a 0.25–0.5 m dart lands INSIDE one keyframe
  pair; world-lerping that next to the cubic-splined carrier rendered a pop at
  every touch — and the kink hold-then-pop rule (which has no controlled-ball
  exemption) made the worst of them a genuine one-frame teleport. When both
  keyframes agree on the controller, the ball is drawn relative to the CARRIER's
  splined body with the foot offset lerped. Measured on seed 151 (first half,
  60 fps display sampling): worst single-frame ball-vs-carrier step 2.01 m →
  0.42 m, mean carry motion unchanged (0.59 → 0.57 dm), 2 474 kink-pop frames
  during carries eliminated. The remaining engine-side truth (the knock IS a
  rate-capped dart — engine_carry.cpp:173) is an engine tuning item. Ported to
  the shipping renderer in Round-35 — see the section below, which records how the
  port had to differ and why a straight copy measured worse there.

- **Tactic labels** (Round-58, `T`). The document's `tactics` list says which instructions were in
  force from when, as the engine applied them, so "when losing" comes and goes with the score. A man
  with one carries its icon (arrows point the way he has been told to go); the words open up near the
  ball, for a few seconds after a change, and for everybody while paused. Where two would collide the
  nearer the ball keeps his. Marking draws a line to the man marked. The line-ups list everything,
  team orders included, and pointing at any player shows his name and his instructions.
- **Highlights** (Round-58, `H`). Goals, penalties, red cards and shots off the woodwork, filled up
  to nine with the best chances by outcome and distance. A clip starts where the side won the ball
  (4.5-10.5 s before), slows down as the ball is struck, and two that overlap become one. Goals keep
  the celebration with a shorter replay. Any control that moves the playhead ends the tour.

## In the game

The match screen boots the same page with `FootyViewer.boot(doc, opts)`. A recorded match is handed
over whole (`GET /api/replay`). A match still being played is streamed: `opts.stream`, then
`append()` as frames arrive (`web/shared/viewer-pack.ts` packs them), and the playhead rides a
quarter of a second behind the newest one. `opts.side` limits the tactic labels to one side: the
game passes the manager's own, and while a match is on the server sends him only his own
(`forSeat` in `web/backend/coordinator.ts`). Left out, as in a standalone page, both sides' are shown. There used to be a second, stateful PixiJS renderer for
the game with its own versions of the fixes above; it was deleted in December 2026 and is in the
history before that (`web/frontend/renderer.ts`).

## Verified

Round-31: exported seed 13 @ 35 min from a fresh trace (25481 frames, 1076
events, 4 subs), built the page (8.7 MB), loaded it headlessly in Chromium and
drove it into open play at 14'54 — **zero console errors, zero page errors, zero
failed requests**.
