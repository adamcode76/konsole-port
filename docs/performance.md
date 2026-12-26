# Konsole Windows rendering benchmark

These measurements compare the first release with an intermediate build before the startup changes in `v27.03.70-win.2`. The DLL hashes below identify the tested builds.

Windows 11 Version 26H2 (10.0.26300), Qt 6.12.1 with breeze.

The table gives the median of 3 before runs and 3 after runs. Each percentile is computed within a run before taking the median.

The logical viewport used 109 × 26 cells, 903 × 422 pixels, Hack and 75.00 Hz reported by Qt.

| Measurement | before | after |
|---|---:|---:|
| Direct terminal update, p50 (ms) | 0.290 | 0.201 |
| Direct terminal update, p95 (ms) | 0.822 | 1.121 |
| Qt key through console child to display model, p50 (ms) | 0.698 | 0.656 |
| Qt key through console child to display model, p95 (ms) | 3.249 | 3.167 |
| New console child to ready display, p50 (ms) | 43.373 | 39.150 |
| Foreground model notifications/s | 72.000 | 72.387 |
| Foreground notification gap, p95 (ms) | 15.885 | 15.688 |
| Background model notifications/s | 24.985 | 24.990 |
| Foreground 1 ms source dispatch gap, p95 (ms) | 4.455 | 4.184 |
| Terminal parser with scrollback (MiB/s) | 15.768 | 23.317 |
| Terminal parser with scrollback (lines/s) | 175,891 | 260,107 |
| Three-row scroll model step, p95 (ms) | 1.443 | 1.159 |
| Three-row scroll with full viewport redraw, p50 (ms) | 13.286 | 10.412 |
| Three-row scroll with full viewport redraw, p95 (ms) | 18.650 | 14.013 |
| Synchronized refresh after release, p95 across runs (ms) | 0.321 | 0.264 |
| Synchronized update watchdog (ms) | 1,016.010 | 1,003.319 |
| Explicit child close, p95 (ms) | 13.953 | 12.803 |
| Natural child exit, p95 (ms) | 16.951 | 15.830 |
| Extra completion signals per run | 0 | 0 |
| Native handle change after lifecycle run | 0 | 0 |
| GDI object change after lifecycle run | 0 | 0 |
| USER object change after lifecycle run | 36 | 36 |
| Thread change after lifecycle run | 0 | 0 |
| Private commit change after lifecycle run (bytes) | 110,592 | -24,576 |

### before

Konsole private DLL SHA-256 is `8603997586391584674E3B3AFD4FE5AA34213BBC63F18BEC53B01FD1E586C742`.

ConPTY DLL SHA-256 is `E8DF1F6736D612CE87E98F297DF525886CD2E084C63957FEF9788C514E3B4EED`.

OpenConsole SHA-256 is `2E5CC8D417A065B55815B5AD8E9ADE134A7FE6F964025F4CA7A81F32FD67D952`.

Run 1 recorded 0 partial synchronized updates, 1 on release. 240 full scroll paints, viewport restored = True. 50 numbered key echoes, final line delivered = True, conpty.dll loaded = True. 24 PTY cycles, 12/12 final lines, 0 duplicate completions.

Run 2 recorded 0 partial synchronized updates, 1 on release. 240 full scroll paints, viewport restored = True. 50 numbered key echoes, final line delivered = True, conpty.dll loaded = True. 24 PTY cycles, 12/12 final lines, 0 duplicate completions.

Run 3 recorded 0 partial synchronized updates, 1 on release. 240 full scroll paints, viewport restored = True. 50 numbered key echoes, final line delivered = True, conpty.dll loaded = True. 24 PTY cycles, 12/12 final lines, 0 duplicate completions.

### after

Konsole private DLL SHA-256 is `23A94AAC386EDE07D30F2E09AB3412D52AB27BE61A1A0D5BC07F196262DF2E70`.

ConPTY DLL SHA-256 is `E8DF1F6736D612CE87E98F297DF525886CD2E084C63957FEF9788C514E3B4EED`.

OpenConsole SHA-256 is `2E5CC8D417A065B55815B5AD8E9ADE134A7FE6F964025F4CA7A81F32FD67D952`.

Run 1 recorded 0 partial synchronized updates, 1 on release. 240 full scroll paints, viewport restored = True. 50 numbered key echoes, final line delivered = True, conpty.dll loaded = True. 24 PTY cycles, 12/12 final lines, 0 duplicate completions.

Run 2 recorded 0 partial synchronized updates, 1 on release. 240 full scroll paints, viewport restored = True. 50 numbered key echoes, final line delivered = True, conpty.dll loaded = True. 24 PTY cycles, 12/12 final lines, 0 duplicate completions.

Run 3 recorded 0 partial synchronized updates, 1 on release. 240 full scroll paints, viewport restored = True. 50 numbered key echoes, final line delivered = True, conpty.dll loaded = True. 24 PTY cycles, 12/12 final lines, 0 duplicate completions.

## Interpretation

Key latency starts at synthetic Qt key dispatch and ends at the display model update containing the matching reply. It excludes hardware input, compositor latency and monitor scanout. The model notification rate does not measure physical frames per second.

Scroll timing includes a synchronous full render to an image. Normal on-screen partial redraws and Windows composition have different costs. The parser test feeds already prepared text directly to Konsole with no console transport.

Resource snapshots include the benchmark process and its Qt runtime. A short run can detect growth and missed child exits. It cannot prove the absence of leaks. The Windows scheduler and other programs can affect tail latency.
