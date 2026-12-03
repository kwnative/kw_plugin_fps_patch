# Loader patch tools integration

The plugin automatically negotiates the optional `kwf.patch-tools` service,
major 1, from the loader SDK. No INI setting or additional plugin is required.
Build with the matching SDK headers. When the running loader lacks the service,
the established ABI 1.0 callbacks and private discovery remain available.
An advertised but malformed service, rejected plan or failed transaction never
triggers a retry through the legacy path.

The shared service is used for:

- Draw-only hook reservations, including camera entry guards and protected getter
  slots. Each prepare batch is published only after all entries validate.
- Draw-only multi-site activation and rollback. The phase hook remains last.
  Incomplete rollback is reported explicitly and logged; potentially referenced
  plugin code stays resident under the loader's existing lifecycle.
- Camera scroll and zoom signature searches, with uniqueness and executable/readable
  section checks. Resolved camera call targets and the scroll slot also receive
  SDK section validation. Instruction signatures, branch interpretation, absolute
  target checks and expected native function relationships stay in the plugin.
- Ownership checks for the native wait shared with optional pacing integration.
  The new inspection API rejects registered spans whose live bytes no longer
  match the loader record, and rejects multiple overlapping records.

The searches use current bytes. The plugin does not automatically normalize or
chain an unknown hook merely because a saved original is available. Existing
FPS-specific semantic validation remains necessary.

This migration changes installation/discovery mechanics. The render scheduler,
legacy renderer, camera motion formulas and simulation timing are unchanged.
The legacy renderer's upstream-compatible incremental installation writer already
uses loader-owned reserve/write/restore callbacks and retains its established
installation order. It is not converted into a deferred write queue here.

All service use is at discovery/installation boundaries on the owner thread;
there is no service lookup or image scan added to each rendered frame.
Transactions recover failed writes but do not atomically publish executable bytes
to other threads. The same safe installation-boundary requirement still applies.

## Offline checks

```sh
make test-patch-service test-draw-hook-transaction
make test-camera-patch-service-build test-draw-native-plan-build test-draw-native-runtime-build
```

Run the generated `.exe` fixtures directly on Windows or through Wine.
`test_camera_patch_service.exe` accepts paths to one or more private engine
examples. It maps them without executing game code and compares SDK/legacy camera
results, rejects malformed service tables, verifies stale/duplicate signature
refusal and checks native target relationships. Engine binaries are not bundled.

The native-plan fixture covers both service and legacy paths, a complete 11-hook
plan, failure at every write position, restoration, and all-or-none protected-slot
reservations. The portable service fixture also checks refusal to bypass a failed
or malformed service, foreign-byte ownership conflicts and incomplete rollback.

Test fixtures link the selected loader checkout's core implementation only for
failure injection. The release DLL uses public service tables and does not embed
the loader's broker implementation.
