# Gameplay performance sessions

Record real play with `--performance-session <output-root>`. The option works
with developer and player builds and leaves ordinary simulation and video
settings in effect. Prefer the optimized `dev-fast` preset for diagnosis; Debug,
validation and sanitizers change the costs being measured. Their states are
recorded in the manifest.

```powershell
.\out\dev-fast\RelWithDebInfo\sokoban.exe --performance-session out\profiling

# A bounded integration check through the ordinary game loop:
.\out\dev-fast\RelWithDebInfo\sokoban.exe --smoke-frames 240 --save-directory out\profile-check-state --performance-session out\profile-check
```

Every start reserves a new `session-*` child directory. Existing recordings are
never overwritten. The Profiler tab provides start/stop and marker buttons.
F8 toggles recording at the next frame boundary; F9 marks the current recorded
frame. These shortcuts are available in developer builds, including full game
view. UI-started sessions use `profiling/sessions` inside the save directory,
unless the CLI supplied another root. CPU instrumentation pause/clear controls
do not pause or reset the session recorder.

Quit normally or stop capture to flush the background writer, collect pending
GPU results, and generate the final report. The stop boundary may briefly wait
for already submitted GPU work. Capture adds no per-frame GPU wait or screenshot
readback. Combining this option with image-evidence mode records that mode's
fixed/frozen simulation and capture work; use ordinary play for representative
interactive measurements.

## Files and identity

- `summary.md`: written sample counts, integrity status, whole-session timing
  distributions, GPU phase costs, memory peaks and up to sixteen worst CPU frames.
- `manifest.json`: schema version, timing definitions, GPU phase hierarchy,
  capture budget, build/hardware/settings metadata and record counts.
- `frames.jsonl`: one JSON object per line, with `type: "frame"` for application
  work and workload counters or `type: "gpu_frame"` for delayed GPU results.
- `events.jsonl`: context changes, user markers, streaming snapshots, memory
  samples and capture completion/error events.

Join application and GPU rows using `frame_id`, never by adjacent line position.
The ID is assigned by the application loop, carried by the submitted GPU query
slot, and preserved when that slot completes several frames later. The separate
`renderer_frame_id` is a renderer counter. A skipped render can have an
application frame without a submitted GPU frame. GPU rows can arrive out of
order, including during final draining.

Frames identify the current puzzle in `puzzle` and the active overworld screen in
`overworldScreen`. An unused field contains `-1`. Context events identify title/menu,
Maker, developer workspace and gameplay states, and preserve resolution, actual
current presentation mode, sample count, pacing activity, feature switches and
renderer rebuild counters. Sampled streaming state is identified separately
from per-frame workload counters.

In context events, `pacing_activity` is 0 for focused, 1 for unfocused, 2 for
minimized and 3 for backgrounded. `lighting_feature_mask` bits 0 through 4 mean
ambient occlusion, island mist, cloud light, wind and ambient motes respectively.
Bits 5 and 6 hold the shadow quality, 7 and 8 the weather quality and 9 and 10 the fog
quality (0 off, 1 low, 2 medium, 3 high). Bits 11 through 13 mean water reflections, bloom
and background islands.

## Timing interpretation

All durations use milliseconds; `elapsed_s` is relative to capture start.
Negative/nonfinite or unavailable measurements serialize as `null`, never as a
measured zero. Each GPU phase has independent execution and availability flags.
A skipped phase differs from a phase whose query could not be collected.

- `application`: application-loop wall time including waits, profiler work and
  post-render maintenance, excluding deliberate frame pacing and measured
  recorder snapshot/collection work. Final enqueue overhead is not estimated.
- `start_to_start_interval`: time since the preceding application frame began,
  including its pacing and recording costs. `interval_frame_id` identifies that
  preceding frame; the first recorded interval is unavailable.
- `update`, `ui`, `build`, `renderer`, `profiler`, `post_render_work`, and
  `frame_pacing`: separate CPU wall-time regions. Post-render work includes
  upcoming-asset prefetch planning. Renderer time includes blocking driver calls.
- `recorder_collection`: current frame's snapshot and collection CPU cost before
  its final enqueue, including route state verification when enabled. This
  excludes the worker's serialization and disk writes.
- `cpu_phases_ms`: the current renderer frame's raw latest phase measurements,
  not rolling-window averages. Failed/skipped work can be unavailable.
- GPU `frame_ms` and phase durations measure submitted GPU work. CPU and GPU
  overlap; adding their durations does not produce a frame interval. Child GPU
  phases overlap their parents; consult the manifest hierarchy before summing.

Memory is sampled at most four times a second and has its own frame/time identity.
It is not sampled by every frame snapshot. Process, CPU arena, geometry and GPU
allocator values overlap as described by their separate counters.

Session summaries aggregate successfully written raw records across the whole
capture, independently of the live profiler's 120-sample timing windows.
Quantiles are approximate histogram upper bounds with 0.125 ms buckets below
511.875 ms. Overflow uses the observed maximum; exact tails can be recomputed
from JSONL. Means and maxima use the original measurements. The analysis budget
uses the frame cap at capture start, or a labeled 60 Hz reference when uncapped.

## Integrity and overhead

The writer queue and retained summary data are bounded. A full queue drops
records instead of waiting for disk. Manifest/report counts distinguish accepted,
written, dropped and failed records. A complete capture requires a clean stop,
successful writes/flushes, successful GPU draining and no queue loss. A killed
process leaves the initial manifest incomplete; already written JSONL can still
be inspected, and a partial final line should be discarded. Disk errors appear
in the status/report where possible and cause an explicitly requested capture
to return a failing process exit code on normal exit.

Build revision and dirty state are labeled as configure-time observations;
source archives without Git report `unknown`. Driver versions are raw Vulkan
values because their encoding is vendor-specific. Metadata describes the
recording machine and configuration, not another machine's performance.

For agent investigations, start with the summary and manifest, select relevant
frame IDs, then read the matching CPU/GPU rows and nearby context events. Use a
repeatable route and the same resolution, settings, build configuration and
hardware power state when comparing changes. Gameplay routes below repeat
recorded controls and simulation deltas separately from collecting metrics.

## Recording and replaying gameplay routes

A route stores semantic gameplay controls, view controls and the simulation
delta for every rendered frame. Replay runs them through the real application,
including overworld crossings, selector entry, puzzle completion and world
transitions. Use the same route on the original and changed builds to control
the sequence of gameplay work while measuring each build's actual CPU/GPU times.

Recording continues the selected save, or starts a new game if it is empty.
It can update that save's progress and settings through normal persistence.
Use an explicit save directory for a disposable recording fixture:

```powershell
# Play with keyboard/gamepad controls; F10 or closing the window saves and exits.
.\out\dev-fast\RelWithDebInfo\sokoban.exe --record-route out\routes\walk.route.json --save-directory out\route-record-state

# A bounded scripted fixture; use a different route filename for every capture.
.\out\dev-fast\RelWithDebInfo\sokoban.exe --record-route out\routes\scripted.route.json --route-frames 360 --route-moves "40:R,55:R*30,120:Z" --save-directory out\route-script-state
```

`--route-frames` accepts 1 through 216000 and exits after that many frames.
Without it, F10/window close ends recording; reaching the 216000-frame maximum
also finishes normally. At least one rendered frame is required. The optional
`--route-moves` script requires a bounded recording. Entries use zero-based route
frame numbers, `U`, `D`, `L`, `R`, `Z` for undo, `G` for gem pickup/place,
or `A` for Activate,
and optional `*N` to hold the
control for N frames including the first press. Every entry must fit inside
`--route-frames`. Scripts combine with live routed input, so leave controls alone
when creating a scripted fixture. Developer builds can use `--puzzle <id>` to select the initial puzzle.

Before frame one, recording reloads a checkpoint boundary, resets presentation
and particle/audio randomness, and resolves hero skeleton data. It captures the
resulting initial progress/settings rather than an arbitrary in-flight visual
moment. The controls cover directional pressed/held states, undo pressed/held,
restart, hero cycling, interaction, lectern dismissal, and held top-down view,
overworld map and selector preview.

Replay restores the route's own initial profile in a new scratch save directory,
ignores live gameplay controls, and exits automatically at its final frame:

```powershell
# Run on the original build, then repeat on the changed build with the same file.
.\out\dev-fast\RelWithDebInfo\sokoban.exe --replay-route out\routes\scripted.route.json --performance-session out\route-before
.\out\dev-fast\RelWithDebInfo\sokoban.exe --replay-route out\routes\scripted.route.json --performance-session out\route-after
```

Replay leaves the selected normal save untouched. Its scratch data, logs and
caches go under `<performance-output>/replay-state/replay-*`. If
`--save-directory` is supplied during replay, it names the parent for a new
`replay-*` child, not a save directory to load or overwrite. Scratch directories
remain available for inspection. Without `--performance-session`, replay writes
captures under `profiling/route-sessions` in the working directory. Each replay
still creates a unique `session-*` metrics folder. F10/window close aborts replay
and produces a failing exit status, not a verified shorter run.

The timing policy is `recorded_delta_v1`. Each frame retains the original
sanitized wall-clock simulation delta, including zero, before simulation-speed
scaling. Values are finite and between zero and the engine's 0.1-second float
limit. Replay uses these exact float values and the restored simulation-speed
setting; it does not force 1/60-second steps or advance simulation according to
the new build's measured FPS. Actual rendering, waits, pacing and elapsed real
time are still measured normally. State-verification work is reported as
recorder overhead and excluded from application work timings.

Frame intervals still include verification and collection. That extra CPU work
can shift GPU submission, overlap and wait timing even when subtracted from
application costs. Compare equally instrumented replays and inspect
`recorder_collection`; the tool does not reconstruct uninstrumented performance.

Routes require the same initial settings, window pixel dimensions and recorded
starting state. Per-frame checks cover committed/projected gameplay state,
active hero, world location, action progress, presentation clocks, transitions
and particle/ribbon counts. The first mismatch stops replay with expected/actual
fingerprints and a failing exit status. `events.jsonl` contains a `route_result`
event with route ID, verified/diverged/aborted status, frame counts and expected
and actual final-state fingerprints. Interrupted or divergent replay makes its
performance capture incomplete.

Version 1 route JSON uses schema `sokoban.gameplay.route`, a frame count and a
canonical payload fingerprint. Files contain 1–216000 frames, with a 16 MiB
initial-profile limit and 64 MiB total-file limit. The file is published complete
and an existing destination is never overwritten. Fingerprints are 64-bit
FNV-1a change detectors, not security signatures. Content identity hashes sorted
relative paths and actual bytes of `manifest.json`, `animation_catalog.json` and
all `.scr`/`.json` files under the staged `campaign/` tree. Shader, model and texture
payloads are deliberately excluded so rendering optimizations can reuse a route;
matching route identity does not establish identical pixels or visual quality.

Route mode hides the developer workspace and suspends source/shader watching.
Title/options navigation, Maker/editor use, live tuning/settings changes and
pointer actions, including lectern page buttons, are unsupported. Stop recording
before opening menus; unsupported interaction or a window-size change fails
instead of silently omitting actions. A frame that cannot be submitted for
rendering also fails the route. Routes cannot be combined with smoke/evidence
mode, `--title`, `--edit` or thumbnail baking. Replay supplies its own start, so
`--continue` and `--puzzle` cannot accompany `--replay-route`.

Asset loading remains asynchronous (`normal_streaming_v1`). Matching controls
and state do not force assets to become resident on identical frame numbers,
prewarm every future puzzle, or control driver/OS caches, GPU clocks and thermal
state. Inspect streaming events and model-availability cohorts when a route
crosses loading boundaries. Use a matching cache/warmup policy and repeat both
builds; do not infer visual equivalence or timing confidence from verification.

## Solution performance routes

A solution route renders an ordered selection of puzzles using their
recorded solutions. This provides repeatable gameplay work without first making
a frame-by-frame input recording. In the developer workspace, open **Performance
Routes**, give the route a name, select and order its puzzles, and choose a
random seed. Saved definitions live in the source project's `profiling/routes`
library. The same tab is available from **Session → Performance Routes...**. Use the
same definition and solution files for both builds.

The editor shows solution availability/errors per puzzle, supports selecting
all available puzzles or none, and provides Up/Down controls for playback order.
The random seed is an advanced field. Editor names also serve as filenames:
use 1–64 ASCII letters, digits, `-` or `_`, starting with a letter or digit.
**Save** updates the current route; changing its name renames the managed file.
**Save As** creates a separate route without replacing an existing destination.
**Delete** asks for confirmation and removes only that route definition.

**Run saved route** requires a valid saved definition with no unsaved route
edits. It does not save automatically. Other unsaved puzzle, map, texture,
manifest or animation edits must also be saved or discarded first. Running
closes and destroys the editor application before starting the isolated
performance run; completing the route exits the game rather than returning to
the editor.

The CLI can run a saved definition and choose a solution directory explicitly:

```powershell
.\out\dev-fast\RelWithDebInfo\sokoban.exe --solution-route profiling\routes\campaign.json --solutions-directory solutions --performance-session out\solution-before
.\out\dev-fast\RelWithDebInfo\sokoban.exe --solution-route profiling\routes\campaign.json --solutions-directory solutions --performance-session out\solution-after
```

Agents can also create the small definition directly. For example:

```json
{
  "schema": "sokoban.performance.solution_route",
  "schema_version": 2,
  "name": "campaign",
  "random_seed": 1397705551,
  "puzzles": [0, 21]
}
```

Each entry identifies an independent puzzle. The route plays those puzzles once in
the selected order and reads the recording for each from `solutions/puzzle<ID>.solution`.
Existing version-1 solution routes retain their selected puzzles and playback order.

`--solutions-directory` is optional: developer builds default to the source
project's `solutions` directory, while player builds default to `solutions` under
the working directory. A CLI solution run starts a fresh profile with default
user/video settings; it does not load a selected normal save. An editor launch
copies its current user/video settings into the isolated run. Simulation speed
is set to 1 because compiled frame deltas already represent final simulation
time. Compare captures with matching effective settings, resolution and hardware.

Both launch methods create a new `replay-*` scratch directory and leave normal
saved progress outside the run. The scratch-parent and default metrics-output
rules are the same as recorded-input replay above. In particular,
`--save-directory` selects the parent of a new scratch child, not a profile to
load or overwrite.

Playback uses the production `GameplayLoop`. The `solution_frames_v1`
policy uses the simulation delta and controls from each format-6 frame and
the recording's draft or campaign mode. This preserves concurrent input timing.

Preflight compiles the exact rendered frame count and expected mechanical state
for every frame. Runtime verifies those states while drawing the real game, and
must complete every selected solution. A missing, stale, failing or divergent
solution cannot produce a verified performance comparison. Actual CPU/GPU costs,
waits and frame intervals are measured normally; simulated playback time does
not depend on the measured FPS.

To find out only whether the solutions still work, add `--check-solutions`. It
plays the same steps and verifies the same states, draws a tenth of them and measures
nothing, so it cannot be combined with `--performance-session`. See
[Checking many solutions](level-tools.md#checking-many-solutions).

Each puzzle starts fresh at its authored state. The runner jumps directly to
the next selected puzzle between application-frame measurement windows; it does
not navigate the overworld or measure overworld travel. Raw
start-to-start intervals can include this setup gap; the comparison excludes
intervals crossing a cohort boundary. Use a recorded-input gameplay route when
overworld navigation or normal transition costs are the workload of interest.

Solution captures declare `route_mode: solution_replay`,
`route_timing_policy: solution_frames_v1`, and the normal asynchronous asset
policy. Their route ID binds the ordered selection, exact solution bytes and
playback policy. `route_solutions_fingerprint` identifies the selected solution
bytes, and `route_solution_count` states how many must complete. The single final
`route_result` includes expected/completed solution counts, frame counts and
expected/actual aggregate final-state fingerprints in selection order.

The format-6 solution conversion changed the selected-solution bytes and
state fingerprints. Capture a fresh baseline when comparing these recordings.
Recorded-input routes embed a player profile and must be recorded again
when its format changes.

The comparison requires matching solution provenance, complete rendered frames
1 through N and proof that every selected solution finished. Solution replays
and recorded-input replays are separate policies and cannot be mixed into one
verified comparison. This verification controls recorded mechanical work; it
does not prove pixel equivalence or statistical timing confidence. The same
streaming, instrumentation overhead, hardware and repeated-run limits apply.

## Repeating benchmarks automatically

Use the benchmark runner to replay the same route on two built executables,
collect independent captures and generate the existing guarded comparison:

```powershell
python tools/run_performance_benchmarks.py --before-exe "C:\builds\baseline\sokoban.exe" --after-exe "C:\builds\candidate\sokoban.exe" --solution-route profiling\routes\effects.json --solutions-directory solutions --runs 5 --warmup-runs 1 --output out\effects-benchmark --statistic tail5_mean
```

Use `--replay-route PATH` for an input-recorded gameplay route instead of
`--solution-route PATH`. The route and output paths are resolved when the runner
starts. Each executable uses its own adjacent runtime assets. Set `--before-cwd`
and `--after-cwd` when the builds need explicit working directories. Paths with
spaces are supported; arguments are passed directly to each process. Additional
game options use repeatable `--common-arg`, `--before-arg` and `--after-arg`; use
the equals form for values beginning with `--`, for example
`--common-arg=--require-validation` when deliberately benchmarking validation.
The runner owns the replay, selected-solution, capture and scratch-save arguments.

`--runs` is the number of **measured runs per executable**, default three.
`--warmup-runs` defaults to one per executable; these are complete verified
processes whose captures remain available but never enter the comparison.
Pairs alternate order: before/after, after/before, before/after, and so on, including
the warmup pairs. With one warmup pair, the first measured pair runs after/before.
Only one game process runs at a time. Every launch gets a separate scratch
save directory and capture root under the new benchmark output directory.
Ordinary player saves are not used. A fresh process resets in-process state;
warmups can affect operating-system and driver caches without guaranteeing that
all background assets are settled during measured gameplay.

The runner snapshots the route and the selected solution files once and checks
the consumed snapshots throughout the batch. Original source files can be edited
after the snapshot without changing the experiment; their original identities
remain in the manifest. It also records and rechecks the executables, prefix
command files such as launcher scripts, and
discovered runtime assets. Full inventory hashing reads every runtime asset and
can warm filesystem caches; this workflow makes no cold-cache claim. A change to
these checked files fails the batch instead of combining measurements from
different inputs. Before and after builds have separate provenance; their intended
implementation differences remain visible. Existing route, workload, settings,
hardware and measurement-coverage checks still decide whether their recorded
performance is comparable.

Use `--timeout-seconds` to bound each process, default 600 seconds, and
`--cooldown-seconds` to wait between launches, default zero. The output directory
must be new. It contains an atomic `manifest.json`, append-only `journal.jsonl`,
input snapshots, per-run stdout/stderr logs and capture directories. The journal
records progress before and after launches so an interrupted batch leaves useful
evidence. Timeout, nonzero exit, missing/multiple captures, incomplete capture,
failed replay verification or changed inputs stop further launches. Completed
runs and failed-run logs remain; a partial batch does not produce a winning
before/after comparison.

A successful batch writes `benchmark.md` and
`comparison/comparison.md` plus `comparison/comparison.json`. Each capture has
equal weight. The comparison reports per-run timing values, ranges and median
absolute deviations, including slowest-5%/1% tail means when selected. Overlapping
repeated-run ranges can make an observed change uncertain. The runner forwards
the existing comparison filters, minimum sample and materiality thresholds;
automation does not bypass the integrity, route-proof, workload or variability
guards described below. A completed batch can therefore have an inconclusive
comparison. Inspect both the batch status and comparison verdict.

Exit code 0 means the complete batch and reports were produced, including an
inconclusive comparison. A failed batch or invalid invocation returns 2; Ctrl+C
terminates the current owned process, records cancellation and returns 130. Add
`--fail-on-regression` to return 1 for an overall observed regression; mixed or
inconclusive comparisons still require inspection. The runner uses existing
executables and does not build or modify either checkout.

## Comparing recordings

The comparison tool needs Python 3.11 or newer and only the standard library.
Pass exact `session-*` directories, with the original build first and candidate
build second. It reads the raw JSONL, independently of the recorder's approximate
summary histograms, and never modifies either recording.

```powershell
python tools/compare_performance_sessions.py --before out/profiling/session-BEFORE --after out/profiling/session-AFTER --output out/comparison

# Repeated independent captures get equal weight, even with different lengths:
python tools/compare_performance_sessions.py --before out/profiling/session-B1 --before out/profiling/session-B2 --after out/profiling/session-A1 --after out/profiling/session-A2 --output out/comparison-repeated

# Select comparable play explicitly; warmup is never discarded by default:
python tools/compare_performance_sessions.py --before out/profiling/session-BEFORE --after out/profiling/session-AFTER --output out/comparison-puzzle --warmup-frames 120 --context gameplay --puzzle 39 --asset-cohort models_available
```

Output is `comparison.md` for review and schema-versioned `comparison.json` for
agents. Existing comparison artifacts are not overwritten. The output directory
must be outside the input session directories. Standard output is one JSON object
containing the verdict, output paths and number of blocking input/compatibility
errors. Reports can be generated for damaged or incompatible captures to explain
why no conclusion is available; unreadable/unsupported inputs fail clearly.

The tool groups frames by puzzle, overworld screen, context, observed graphics/profiler/pacing
settings and model availability. Frame IDs join CPU and delayed GPU measurements
**within** each capture; numeric IDs are not paired across separate play sessions.
`models_available` means the frame has no unavailable models, not that every
texture or background upload has settled. GPU phases include executed/available
samples only, with execution, skip and missing-query counts kept separately.
Start-to-start intervals crossing an excluded frame or cohort boundary are omitted
from that cohort's interval statistics.

For each matching cohort, reports include:

- Application, renderer CPU phases, GPU frame and GPU phase durations; raw-sample
  mean, median, p95, p99, maximum and mean of the slowest 5%/1%; frame-budget miss
  rates and signed deltas.
- Descriptive per-frame workload counters, including draw calls, triangles,
  objects and particles. Lower draw counts are allowed as an optimization result.
- Maximum sampled current memory usage per run. Process/GPU lifetime peaks and
  absolute cumulative allocation/rebuild counters are excluded from cost verdicts.
- Sample counts, per-run values/ranges/MAD, measurement coverage, changed metadata,
  integrity checks and unmatched scene/settings groups.

The default comparison statistic is p95. Use
`--statistic mean|p50|p95|p99|max|tail5_mean|tail1_mean` to change it. Higher frame
times are slower. `tail5_mean` averages exactly the largest `ceil(N/20)` valid
samples; `tail1_mean` uses `ceil(N/100)`. These are means across the slowest frames,
whereas p95/p99 are boundary values. Ties do not enlarge the selected tail. Reports
include the actual tail sample counts per run: 120 frames provide only six samples
for the 5% mean and two for the 1% mean. The minimum-sample guard still applies to
the whole valid population, so inspect the tail counts and collect longer routes.
Median is exact, including averaging the middle two values; p95 and
p99 use nearest rank `ceil(p * sample_count)` on the original samples. With repeated
captures the displayed value is the median of per-run statistics, not a pooled
distribution dominated by the longest run. Collect long, repeatable routes for
tail estimates; a short recording cannot characterize rare hitches reliably.

An observed timing change must exceed **both** 2% and 0.1 ms by default. Adjust
with `--threshold-percent` and `--threshold-ms`. Memory has a separate 1 MiB
absolute threshold and uses sampled maxima; counters remain descriptive.
Every contributing timing run needs at least 120 samples by default
(`--min-samples`). A small loading cohort can therefore make the whole selection
inconclusive even when settled play has useful results; select a cohort explicitly
instead of silently discarding it. Warmup counts initial captured CPU frames before
the other filters. `--context` can be repeated.

The overall result is `observed_improvement`, `observed_regression`, `mixed`,
`no_material_change`, or `inconclusive`. It considers application and GPU frame
costs across all selected cohorts and does not pool unlike scenes. Missing primary
metrics, damaged/lost records, incompatible hardware/build/validation settings,
unknown scene/settings, unmatched cohorts and insufficient samples prevent a
positive overall conclusion. Object/effect density differences above 10% in
mean/median/tails invalidate that cohort; scene-mixture shifts above ten percentage
points prevent a whole-selection verdict. These differences may be intended
behavior changes, so numeric deltas remain available for inspection.

New captures also carry per-frame `effects` counts for active flame jets, rendered
flame volumes/billboards, active particles/ribbons and emitted particles, smoke
particles and ribbons. When all compared frames have these counters, their density
distributions participate in the same workload checks. Older captures or contexts
without effect data retain their existing checks and report an explicit unknown
effect-density warning. Missing counts are never treated as zero.

Timing coverage below 90%, or a before/after difference over five percentage
points, makes a metric uncertain. Changed GPU phase execution rates similarly
qualify conditional-phase costs. For repeated captures on both sides, overlapping
ranges of per-run statistics make an above-threshold change uncertain. This is
a variability heuristic, not a significance test. A single pair is always labeled
as an observed difference and cannot establish causation. Unrecorded camera/input,
content/tuning, thermal/power state and dirty-source identity still need control
for ordinary captures.

For replay comparisons, pass the exact metrics folders produced by repeated runs
of the same route:

```powershell
python tools/compare_performance_sessions.py --before out\route-before\session-BEFORE --after out\route-after\session-AFTER --output out\route-comparison
```

Replace the session placeholders with the emitted folder names. The comparison
checks matching route/content/start/settings/delta/asset-policy provenance,
complete rendered frames 1 through N, exactly one verified final result, and
matching final-state fingerprints. Missing, different or unverified replay proof
blocks an overall winner. Reports expose this evidence in `route_provenance` and
the Markdown replay-proof tables. Ordinary captures remain supported without
claiming verified replay. Verification narrows recorded-input/start/content
uncertainty; all existing hardware, workload, sample, coverage and variability
checks still apply. Measure both builds by replaying; a route-recording metrics
session is not a verified replay baseline.

Exit code 0 means a report was generated, including inconclusive reports. Invalid
arguments, unreadable/unsupported captures and output errors return 2. Add
`--fail-on-regression` to return 1 for an **overall** observed regression. An agent
must also inspect the JSON verdict/issues: this switch does not turn mixed or
inconclusive evidence into a passing performance guarantee.

## CPU timeline export

The existing **Export Chrome trace** action exports the bounded CPU scope history
for Chrome/Perfetto. It is independent of session recording. Its origin is the
first retained CPU frame, with integer clock-epoch subtraction and full numeric
precision. A scope crossing into the retained history can start before zero.
This timeline covers at most 240 CPU frames; JSONL session data covers the whole
recording and does not claim to contain every CPU scope.

## Exact slow-frame tails and linked context

Analyze one completed capture to find its costly situations:

```powershell
python tools/analyze_performance_outliers.py --session out\gameplay-profile\session-EXACT --output out\outlier-analysis
python tools/analyze_performance_outliers.py --session out\gameplay-profile\session-EXACT --output out\particle-outliers --metric application --metric gpu.scene_particles --top-frames 20 --neighbors 2
```

Replace the session placeholder with the emitted unique directory. The output
directory must be outside that capture; existing report artifacts are not
overwritten. The tool uses only the Python standard library and writes
`outliers.md` plus schema-versioned `outliers.json`. By default it analyzes
application CPU time, start-to-start intervals and whole GPU-frame time. Repeat
`--metric` to choose recorded timing names, `cpu.PHASE` or `gpu.PHASE`. The same
`--warmup-frames`, repeatable `--context`, `--puzzle`, `--overworld-screen` and
`--asset-cohort` filters select the population. `--top-frames` is bounded to 200
and `--neighbors` to ten captured rows on either side.

The report computes exact p95/p99/max and slowest-5%/1% means from all valid
selected raw samples, with counts and every tail sample's original application
frame ID. Equal-duration samples use ascending culprit-frame ID then row-frame ID
to select exactly the requested top K. Unavailable GPU queries, skipped phases
and null timings are excluded with coverage counts. A partial GPU phase remains
usable when its own query pair completed even if whole-frame timestamps did not.
The report includes the highest-cost examples and links to nearby CPU/GPU phase
durations, effect/workload counts, context changes, events, and preceding streaming
and memory observations with their original sample times. Low cadence samples
provide context; they do not establish exactly when a resource upload or memory
peak occurred.

An interval is measured between starts: its JSON row identifies the ending frame,
while `interval_frame_id` identifies the preceding frame whose work it contains.
The analyzer preserves both IDs and attaches that preceding frame's CPU/GPU/context
data. Filters apply to the preceding frame. Intervals crossing scene changes are
kept and explicitly show the ending row's context, since transition setup may be
the expensive work. Intervals whose immediately preceding captured row is missing
are excluded as unattributable. Comparison cohorts continue to exclude intervals
that cross a selection or cohort boundary.

New captures additionally write an optional `outliers.json` index and
`outliers.trace.json` Chrome/Perfetto trace **inside the capture directory**. These
are source diagnostics, distinct from the analyzer's output files. The recorder
retains eight examples for each of application time, intervals, GPU-frame time,
the `scene_particles` GPU phase and the longest individual effect-related CPU scope,
plus one neighboring CPU snapshot on either side. The archive retains at most 120
selected frames, 1024 longest scopes per snapshot and 65536 exported CPU events.
The recent snapshot history is 96 frames and its queue is bounded. Slow GPU query
completion, queue loss or insufficient history can leave an example without CPU
scopes. Per-frame statuses and truncation/drop counts remain explicit.

The analyzer links the trace and index and reports how many of **each exact tail**
have retained CPU snapshots, and how many are complete. A bounded top-eight archive
does not contain all slowest-5%/1% frames. The report validates frame markers and
retained CPU-scope counts against the index; a frame marker is not a CPU scope.
Never derive full-session CPU-scope percentiles from this selected subset. Numeric
capture integrity and optional diagnostic loss are reported separately, so a
missing or damaged trace does not discard valid numeric timings. Damaged numeric
captures still produce an explicitly incomplete analysis. Exit code 0 means a
report was generated; argument, unreadable-schema and output errors return 2.

In the trace, `args.frame_id` identifies the snapshot that collected a scope;
`args.origin_frame_id` identifies its starting frame. Worker scopes can complete
in a later frame, and overlapping scopes must not be summed as independent frame
costs. The CPU trace frame window ends after rendering, before post-render asset
prefetch, pacing and profiler processing. Its duration therefore differs from
application CPU time and start-to-start intervals. Inspect numeric
`post_render_work`, `profiler`, `frame_pacing` and `recorder_collection` alongside
the trace. GPU phases remain structured durations keyed by original frame ID;
there is no CPU/GPU clock alignment in these artifacts.

Use effect CPU scopes and counts to inspect smoke/flame-heavy examples.
`gpu.scene_particles` includes flames and other particles and cannot isolate a
flame batch's GPU cost. Counts describe source primitives before renderer
culling/tessellation/readiness. Flame billboards are regenerated stateless geometry,
and `emittedSmokeParticles` is an explicitly tagged subset of ordinary particle
emissions; neither is an independent GPU cost measurement.
