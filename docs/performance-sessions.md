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

Overworld frames use `level: -1` and the active overworld screen ID. Puzzle
frames use campaign level/screen indices. Context events identify title/menu,
Maker, developer workspace and gameplay states, and preserve resolution, actual
current presentation mode, sample count, pacing activity, feature switches and
renderer rebuild counters. Sampled streaming state is identified separately
from per-frame workload counters.

In context events, `pacing_activity` is 0 for focused, 1 for unfocused, 2 for
minimized and 3 for backgrounded. `lighting_feature_mask` bits 0 through 4 mean
ambient occlusion, island mist, cloud light, wind and ambient motes respectively.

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
  its final enqueue. This excludes the worker's serialization and disk writes.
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
hardware power state when comparing changes. Full-session replay remains a
separate future tool.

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
python tools/compare_performance_sessions.py --before out/profiling/session-BEFORE --after out/profiling/session-AFTER --output out/comparison-screen --warmup-frames 120 --context gameplay --level 5 --screen 3 --asset-cohort models_available
```

Output is `comparison.md` for review and schema-versioned `comparison.json` for
agents. Existing comparison artifacts are not overwritten. The output directory
must be outside the input session directories. Standard output is one JSON object
containing the verdict, output paths and number of blocking input/compatibility
errors. Reports can be generated for damaged or incompatible captures to explain
why no conclusion is available; unreadable/unsupported inputs fail clearly.

The tool groups frames by level, screen, context, observed graphics/profiler/pacing
settings and model availability. Frame IDs join CPU and delayed GPU measurements
**within** each capture; numeric IDs are not paired across separate play sessions.
`models_available` means the frame has no unavailable models, not that every
texture or background upload has settled. GPU phases include executed/available
samples only, with execution, skip and missing-query counts kept separately.
Start-to-start intervals crossing an excluded frame or cohort boundary are omitted
from that cohort's interval statistics.

For each matching cohort, reports include:

- Application, renderer CPU phases, GPU frame and GPU phase durations; raw-sample
  mean, median, p95, p99 and maximum; frame-budget miss rates and signed deltas.
- Descriptive per-frame workload counters, including draw calls, triangles,
  objects and particles. Lower draw counts are allowed as an optimization result.
- Maximum sampled current memory usage per run. Process/GPU lifetime peaks and
  absolute cumulative allocation/rebuild counters are excluded from cost verdicts.
- Sample counts, per-run values/ranges/MAD, measurement coverage, changed metadata,
  integrity checks and unmatched scene/settings groups.

The default comparison statistic is p95. Use `--statistic mean|p50|p95|p99|max`
to change it. Median is exact, including averaging the middle two values; p95 and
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

Timing coverage below 90%, or a before/after difference over five percentage
points, makes a metric uncertain. Changed GPU phase execution rates similarly
qualify conditional-phase costs. For repeated captures on both sides, overlapping
ranges of per-run statistics make an above-threshold change uncertain. This is
a variability heuristic, not a significance test. A single pair is always labeled
as an observed difference and cannot establish causation. Unrecorded camera/input,
content/tuning, thermal/power state and dirty-source identity still need control.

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
