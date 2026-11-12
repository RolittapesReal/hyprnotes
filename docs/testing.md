# Testing and validation

## 0.6 development checks

The pinned depth candidate, SHA-256 `2b8217e01f621c086a32c0e7a596869a443472fe2e580acf24cf03776e3a149e`, passed scoped native Wayland checks on workspace 4. The owner verified executable checksums and source fingerprints before and after the run. Light setup passed in tiled and floating windows; compact 32 px checks passed error scrolling, full-path disclosure, Browse, Close and keyboard correction. Organizer search and the New note label remained usable at 1920 px and 720×600, and both synthetic notes saved and reopened after resetting text to 14 px. A separate matching-source probe then passed forced-Dark setup on native Wayland at 14 and 32 px: four QtTest entries passed with no failures or skips. The panel and copy remained legible, and scrolling exposed the complete error and guidance. Probe and product checksums passed afterward. This verifies forced-Dark rendering in the test process, not the pinned product following a native host Dark hint. Host appearance was unchanged. Qt Wayland text-input focus warnings occurred during the large-text row; the tests passed and their dialogs closed.

The earlier pinned candidate `ca53ed9ce1a0b65048fd20c92ec4b7562e7029b772ec42d74733f82664a5e7bc` passed native setup persistence, recovery, save Retry, failed-save close refusal and conflict-copy preservation. Its binary and app/test source identities were recorded; two documentation fingerprints differed. Earlier mixed-binary runs remain historical observations and do not qualify either pinned candidate.

For the depth candidate, the complete offscreen dialog suite passed 36 QtTest entries, the layout suite passed 39, and the archived 0.5-format compatibility fixture passed four, with zero failures or skips. Counts include initialization and cleanup. Light/dark renders were inspected at 14 and 32 px. The fixture checks preferences, view state, exact note bytes and inode, and coupled read/edit revocation across controller restart; it is not an actual old-process-to-new-process upgrade. Regression tests first reproduced invalid folder/default acceptance, relative-path persistence failure, missing recovery feedback and large-text label/layout faults. The changed workflows passed after their fixes, and bounded source review findings were resolved.

Compact navigation deliberately uses a folder toggle; expanding it reveals labels and New note. At 32 px, setup body text and errors scroll while actions stay available. These observations are not new defects by themselves. All test application data was disposable. No 0.6 package is installed, the installed 0.5 app hash is unchanged, and no real-profile or actual 0.5→0.6 process upgrade was performed. The scoped 0.6 functional checks are complete; the local release candidate is prepared below. Native host Dark-hint behavior and an actual process upgrade remain unverified limitations. Scoped checks do not replace the historical qualification limits below.

## 0.6.0 local release candidate

A local 0.6.0-1 Arch package was prepared on November 8. The exact archive passed 54 payload, dependency, permission, path-leak, desktop/icon and linkage checks with zero failures. Its extracted CLI reports 0.6.0. A private offscreen app/companion smoke verified 0.6 discovery and seven tools, baseline reading, create/save/status with idempotent retry, append and update with exact saved bytes, and a successful search request while preserving the unrelated baseline. Search-result completeness was not asserted by this smoke. It used persisted grant fixtures rather than Settings consent UI; the staged launcher changed only its library prefix to point into the extracted package.

Release-version checks passed the complete CLI suite and four focused plugin version/event cases: 20 QtTest entries, zero failures or skips. Plugin API versions and dependency pins are unchanged. Version assertions use the current build version instead of stale 0.4 literals. At the November 8 package-preparation checkpoint, the installed app remained 0.5.0-1 with its prior hash; no installation, tag, commit, push, signing or public release was performed by those checks. Generated evidence and package outputs remain ignored. The native checks above cover the pre-version-bump UI candidates and matching-source probe; they do not establish an installed 0.6 upgrade or native host Dark-hint behavior.

## 0.5.0 installed verification

As of November 7, 2026, scoped functional acceptance and installed-package checks are complete. User-reported R1 live MCP, edit, undo and workflow checks passed. Follow-up R2 native Hyprland/Wayland checks passed for compact and wide Settings, the Plugins page, and changing text size from 14 to 32 px and back, with notes unchanged and read access off.

The automated popup-selection failure reproduced with Qt combo animations enabled: the test clicked before the popup became visible. The test-only fix passed focused coverage on offscreen (4 QtTest entries), minimal (4), the full Settings test (15), and the existing screen-fixture accessibility test (3): 26 entries total, including repeated selector cases and initialization/cleanup, with no failures or skips. The source packaging check passed, and the scoped test review found no concrete issues. No automated XCB rerun was possible because Xephyr was no longer available and Xvfb was not installed. These results do not establish XCB behavior or full cross-platform qualification.

An earlier candidate run reported 225 QtTest entries across 11 native executables and 14 Node tests. Those are historical results and were not rerun for this update. The installed package reports 0.5.0-1; `/usr/bin/hyprnotes --version` reports 0.5.0, and its SHA-256 matches the prepared package metadata. Host-side `pacman -Qkk hyprnotes` reported 1,133 total files, 0 altered. A private offscreen smoke using the installed app and companion verified initialization and seven-tool discovery, app connection and baseline read, create/save/status/idempotent retry, append and update with exact saved bytes, and search while preserving the immutable baseline. It used persisted grant fixtures and disposable data; it did not test Settings consent UI or real-profile upgrade preservation. Public release entries and signed assets remain pending. The 0.4 checks below remain evidence for the read-only interface and the behavior they actually exercised.

Use disposable notes and private HOME, XDG and HN directories when exercising the app. Keep generated builds, logs, screenshots and investigation reports out of product commits. Test source, fixtures, fuzz seeds and these instructions belong in the repository.

The commands below are recipes; they do not say that a particular run passed. When recording a run, include the source revision, toolchain, failed or skipped cases, and whether it used Qt offscreen or a live compositor. Offscreen results do not establish Wayland behavior.

## Current validation scope

Scoped 0.4 functional acceptance completed on November 1, 2026. It covered assistant grant and revocation, saved and draft reads, paginated search, closed-file index updates, editing and save/reopen, recovery preservation, and the changed Settings workflows. The final focus fix passed both Settings suites (23 QtTest entries). A separate Wayland probe against matching source passed forward and reverse focus cycles at 14 and 32 px, plus both resize focus handoffs. The probe and preview ran as separate processes.

This acceptance was not a new full-repository, sanitizer, performance or cross-machine qualification. Earlier numeric performance and memory failures remain outside its scope; they have not been reclassified as passes. The 0.4.0-1 package was built locally and passed 54 package checks. Focused validation also passed 17 native test executables with 181 QtTest entries, and 14 Node tests (13 runtime checks and one app-backed MCP integration test), with no failures or skips. The integration test used a hand-encoded MCP peer with the SDK-server companion and a real app harness; it is separate from the earlier official SDK 2.4.0 compatibility check listed below. The checks cover the changed index, assistant read path, recovery, editor and Settings behavior; the index check was functional, not a performance run. These are historical 0.4 records. A local 0.4.0 installation is verified; current 0.5.0 installed-package status is above.

## MCP compatibility

The read-only companion was checked with the following clients in isolated profiles, without model turns or persistent client registration:

| Client | Verified version | Scope |
| --- | --- | --- |
| Official MCP SDK client/server | 2.4.0 | Discovery, status, saved/draft reads, bounds, revocation and unavailable-app handling. |
| Independent Python client | Standard-library implementation | Protocol 2025-06-18, status, exact reads and draft-aware search. |
| Codex CLI | 0.160.1 | Status, exact reads and draft-aware search; its protocol revision was not exposed. |

Only Node 26.11.1 was qualified in these runs; the companion declares Node 20 or newer. These results do not establish compatibility with every client or runtime. See [assistant access](assistants.md) for grant behavior, tool limits and deliberate symlink/missing-file restrictions. Concurrent hostile same-user pathname swaps and a live different-user peer rejection were not qualified.

## Ordinary build and tests

```sh
cmake -S . -B build -G Ninja
cmake --build build
ctest --test-dir build --output-on-failure
```

Qt unit tests use the offscreen platform through CMake test properties. This is not a live compositor test.

## Static analysis

```sh
HN_STATIC_OUT="$PWD/build-static-out" tests/static/run.sh
```

Runs parser self-test, GCC and Clang clean builds, clang-tidy, and cppcheck. Clang tools run in Docker tools container. Requires build tools and Docker; container image setup is a separate networked operation (`tests/tools/tools-container.sh image`). `HN_STATIC_STAGES="gcc clang tidy cppcheck"` selects stages. `HN_STATIC_SKIP_BUILD=1` explicitly reuses old logs and is not a gate run.

## Sanitizers

Configure sanitizer trees before invoking runner:

```sh
cmake -S . -B build-asan -G Ninja -DHN_SANITIZE=address,undefined
cmake -S . -B build-tsan -G Ninja -DHN_SANITIZE=thread
HN_SANITIZE_OUT="$PWD/build-sanitize-out" tests/sanitize/run.sh asan
HN_SANITIZE_OUT="$PWD/build-sanitize-out" tests/sanitize/run.sh tsan
HN_SANITIZE_OUT="$PWD/build-sanitize-out" tests/sanitize/run.sh valgrind
HN_SANITIZE_OUT="$PWD/build-sanitize-out" tests/sanitize/run.sh heap
```

ThreadSanitizer needs an instrumented Qt to see Qt-internal synchronisation, so the recorded TSan runs build the product with `-DHN_SANITIZE=thread` against a Qt 6.12 built with `-fsanitize=thread` (QtCore, Network, Gui, Widgets, Test, Sql, Concurrent, DBus; its QtGui must be built against the same md4c as the system, 0.6.0, or the Markdown editor tests fail for toolchain reasons). `tests/sanitize/tsan.supp` has two Qt-internal entries for that setup (`QObjectPrivate::maybeSignalConnected`, `QHttpThreadDelegate::~QHttpThreadDelegate`); `tests/sanitize/tsan-controls.sh QT_PREFIX` proves, with Qt-only reproducers in `tests/sanitize/tsan_controls/`, that each entry hides a Qt defect and nothing of ours: the Qt-only programs are reported without the entries and silent with them, and an int, a `std::string` and a lambda-capture-destructor race are still reported with the file loaded (with and without `ignore_interceptors_accesses`). The unsuppressed product reports are kept with the evidence.

Runner rebuilds sanitizer trees when needed. Valgrind and heap modes use the tools container and configure a container build. `all` runs all four stages. Test counts are guarded so empty or incomplete runs fail.

## Coverage

Coverage uses GCC gcov instrumentation and Debug-like settings:

```sh
cmake -S . -B build-cov -G Ninja -DHN_COVERAGE=ON -DCMAKE_BUILD_TYPE=Debug
cmake --build build-cov
tests/tools/coverage.sh
```

Coverage runner uses `build-cov`, rebuilds, clears old `.gcda` and report files, runs CTest in scratch HOME/XDG/HN directories, then collects line data and HTML/JSON reports. A failed test run still produces diagnostic coverage, but command exits nonzero. Collector needs `gcov` and `gcovr`; install `gcovr` in a disposable Python virtual environment and put that environment's `bin` directory on `PATH`, for example `python3 -m venv "$TMPDIR/hyprnotes-gcovr" && "$TMPDIR/hyprnotes-gcovr/bin/pip" install gcovr && PATH="$TMPDIR/hyprnotes-gcovr/bin:$PATH" tests/tools/coverage.sh`. Do not rely on pre-existing reports or machine-specific log paths.

## Fuzzing

Clang/libFuzzer only:

```sh
cmake -S . -B build-fuzz -G Ninja -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ -DHN_FUZZ=ON
cmake --build build-fuzz
BUILD="$PWD/build-fuzz" tests/fuzz/run.sh 12
```

The argument is minutes per target. The runner keeps artifacts under the build tree, merges observed edge coverage without hit-count features, and checks corpus file and byte caps after merging. A short smoke run is not a full campaign. The Markdown target separately checks export/import/export stability and byte preservation when the editor selects Source mode; neither establishes general semantic equivalence.

## Stress and chaos

```sh
cmake -S . -B build-stress -G Ninja -DHN_STRESS=ON -DCMAKE_BUILD_TYPE=Release
cmake --build build-stress
BUILD_DIR="$PWD/build-stress" OUT="$PWD/build-stress-results" CHAOS_MIN=120 tests/stress/run_all.sh
```

Full default stages include `repo_disk`, `app_soak` (20 minutes), and `chaos` (120 minutes). The runner redirects HOME, XDG, and HN storage into temporary directories and removes session scratch on exit. `QUICK=1` shortens runs and is explicitly not valid for reporting. `SOAK_MIN` and `CHAOS_MIN` configure duration. `repo_disk` stage deletes only `hn-*` under `DISK_TMP`; point it at a dedicated scratch directory, not valuable data. Full run can take hours; avoid overlapping it with measurements.

## Live Wayland / Hyprland checks

Follow [tests/live/README.md](../tests/live/README.md). It uses nested compositor, isolated app state, and scoped cleanup. Live tests require an existing Wayland/Hyprland session and can be invalidated by host display loss. They are opt-in and are not covered by offscreen CTest.
