# Konsole Windows benchmark

Windows 11 Version 26H2 (10.0.26300), Qt 6.12.1 with breeze.

The table gives the median of 2 original runs and 2 patched runs. Each percentile is computed within a run before taking the median.

The logical viewport used 109 × 26 cells, 903 × 422 pixels, Hack and 75.00 Hz reported by Qt.

| Measurement | original | patched |
|---|---:|---:|
| Direct terminal update, p50 (ms) | 10.456 | 0.199 |
| Direct terminal update, p95 (ms) | 11.336 | 0.302 |
| Qt key through console child to display model, p50 (ms) | 11.983 | 0.476 |
| Qt key through console child to display model, p95 (ms) | 16.957 | 1.184 |
| New console child to ready display, p50 (ms) | 22.057 | 23.248 |
| Foreground model notifications/s | 21.198 | 73.929 |
| Foreground notification gap, p95 (ms) | 47.923 | 14.413 |
| Background model notifications/s | 20.825 | 24.991 |
| Foreground 1 ms source dispatch gap, p95 (ms) | 1.537 | 2.855 |
| Terminal parser with scrollback (MiB/s) | 21.332 | 21.019 |
| Terminal parser with scrollback (lines/s) | 237,964 | 234,467 |
| Three-row scroll model step, p95 (ms) | 0.285 | 0.354 |
| Three-row scroll with full viewport redraw, p50 (ms) | 6.566 | 6.682 |
| Three-row scroll with full viewport redraw, p95 (ms) | 8.165 | 9.680 |
| Synchronized refresh after release, p95 across runs (ms) | 0.165 | 0.195 |
| Synchronized update watchdog (ms) | 1,006.418 | 1,012.192 |
| Explicit child close, p95 (ms) | 3.099 | 5.937 |
| Natural child exit, p95 (ms) | 2.312 | 6.887 |
| Extra completion signals per run | 12 | 0 |
| Native handle change after lifecycle run | 0 | 0 |
| GDI object change after lifecycle run | 0 | 0 |
| USER object change after lifecycle run | 36 | 36 |
| Thread change after lifecycle run | 0 | 0 |
| Private commit change after lifecycle run (bytes) | 6,144 | 26,624 |

### original

Konsole private DLL SHA-256 is `D612CCB6D189B7AC7BEF5C7BBA61CD431E41ACECD365443F576729B8DF1285A4`.

Run 1 recorded 0 partial synchronized updates, 1 on release. 240 full scroll paints, viewport restored = True. 50 numbered key echoes, final line delivered = True, conpty.dll loaded = False. 24 PTY cycles, 12/12 final lines, 12 duplicate completions.

Run 2 recorded 0 partial synchronized updates, 1 on release. 240 full scroll paints, viewport restored = True. 50 numbered key echoes, final line delivered = True, conpty.dll loaded = False. 24 PTY cycles, 12/12 final lines, 12 duplicate completions.

### patched

Konsole private DLL SHA-256 is `8603997586391584674E3B3AFD4FE5AA34213BBC63F18BEC53B01FD1E586C742`.

ConPTY DLL SHA-256 is `E8DF1F6736D612CE87E98F297DF525886CD2E084C63957FEF9788C514E3B4EED`.

OpenConsole SHA-256 is `2E5CC8D417A065B55815B5AD8E9ADE134A7FE6F964025F4CA7A81F32FD67D952`.

Run 1 recorded 0 partial synchronized updates, 1 on release. 240 full scroll paints, viewport restored = True. 50 numbered key echoes, final line delivered = True, conpty.dll loaded = True. 24 PTY cycles, 12/12 final lines, 0 duplicate completions.

Run 2 recorded 0 partial synchronized updates, 1 on release. 240 full scroll paints, viewport restored = True. 50 numbered key echoes, final line delivered = True, conpty.dll loaded = True. 24 PTY cycles, 12/12 final lines, 0 duplicate completions.

## Interpretation

Key latency starts at synthetic Qt key dispatch and ends at the display model update containing the matching reply. It excludes hardware input, compositor latency and monitor scanout. The model notification rate does not measure physical frames per second.

Scroll timing includes a synchronous full render to an image. Normal on-screen partial redraws and Windows composition have different costs. The parser test feeds already prepared text directly to Konsole with no console transport.

Resource snapshots include the benchmark process and its Qt runtime. A short run can detect growth and missed child exits. It cannot prove the absence of leaks. The Windows scheduler and other programs can affect tail latency.
