# Testing and validation

## 0.8 UI/functionality acceptance

The agreed interface-overhaul scope completed acceptance on December 8, 2026. The decision combines earlier UI/stress checks with focused icon-scaling and Settings follow-ups; these were separate candidate runs, not one combined fresh suite.

| Area | Established coverage | Limits |
| --- | --- | --- |
| Shared interface | Organizer, sticky editor, Settings, menus, toolbar, colour picker and representative reference comparisons. | Approved visual direction, not pixel identity across every state. |
| Responsive controls | Practical native split/tiled layouts, large text, focus/caret visibility and adaptive navigation; simulated ultrawide layouts. | Physical ultrawide hardware was unavailable. |
| Editing and recovery | Exact mode-switch bytes, Undo/Redo, integrated editing/layout/handoff cycles, save Retry and conflict-copy preservation. | Each scenario retains its original controlled-fixture scope. |
| Pointer, keyboard and motion | Enabled/inert/editor cursor roles, popup selection and focus return, folder/tag hover, interruption checks and a bounded normal/reduced-motion comparison. | No frame-identical timing, frame-rate or exhaustive transition claim; AT-SPI/screen-reader coverage remains unverified. |
| Settings transactions | Cross-page drafts, repeated Apply, Discard, Reset, close choices, failed-save retention, external changes, assistant grant handling and plugin preference persistence. | Native Reset used an empty-learning profile; nonempty-learning preservation and library-change refusal also have automated coverage. |

The icon follow-up passed three affected suites and was confirmed working in native use. The final Settings correction passed six full Qt suites and two selected Settings accessibility cases with Qt 6.12.1/offscreen: all eight CTest entries passed. The app-backed MCP product regression passed with no skips. These socket-dependent runs used private profiles and local UNIX-socket permission.

Focused Wayland checks passed draft navigation, Discard, Apply/persistence, Reset and pending-dismissal choices. The corrected candidate then passed no-change disabled actions, ordinary Close/reopen, Apply from dismissal, window-close → Discard → reopen, 32 px Settings at 840×720 and 960×650, and staged/discarded/applied/revoked synthetic assistant consent. All seven note fixtures retained exact bytes. The optional native folder-transfer variant was not run; related automated regressions remain separate evidence.

The accepted UI candidates preceded the final 0.8.0 version stamp. Release-package checks use the commands below and do not imply a real system install, upgrade or removal transaction. Publication and support for additional environments are separate from UI acceptance. The [Settings guide](settings.md) describes the user-facing behavior.

## 0.7 editing and smart-formatting coverage

The 0.7 source includes note-local Find/Replace, improved sticky-to-Organizer search, and opt-in smart formatting. Scoped automated and native Wayland checks have passed. This is not a claim that every desktop, package upgrade or accessibility tool has been qualified.

| Area | Checked behavior | Limits |
| --- | --- | --- |
| Find/Replace | Visual and Source searching, wrapping, case sensitivity, stale-match refusal, literal replacement, undo/redo, formatting and link-target preservation, invalid-UTF-8 refusal and mode/note switching. | Native runs covered selected workflows rather than every appearance combination. |
| Everyday editing | Recovery traversal, ordinary Markdown links, tag editing/filtering and exact save/reopen. | Wiki-link activation remains unverified in the native follow-up. |
| Organizer search | Search all notes from sticky and Organizer palette routes, Ctrl+Shift+F, and hide/re-show with a verified compositor IPC connection. | First Organizer show initiated from sticky UI was not tested. Offscreen activation tests alone do not establish Wayland focus. |
| Smart formatting | Basic checklist conversion, safe feedback Undo preserving later wording, Keep/Dismiss keyboard routes, post-Dismiss editing and saving, and readable feedback without overlap in an ordinary sticky. | AT-SPI names/tree inspection remains unverified. Tiny-window regressions remain automated safeguards, rather than a continuing visual-polish campaign. |
| Learning and rules | Personalized manual Heading 3 learning, preference persistence and use after restart, reset preserving rules/mode, Basic no-learning, and fixed-rule controls. | Small Explore samples establish compatible proposals, not statistical learning quality. |
| Formatting guards | Paste/load, active Find, selections, focus loss, Source typing and overlap with manual correction. | Source switching cleared old feedback; a native stale-feedback action on another document could not be exercised. Automated document/protection guards have separate coverage. |

The feedback-lifecycle fix passed seven affected offscreen suites: 211 QtTest entries passed, none failed, and two optional sample-note screenshot rows were skipped. Counts include setup and cleanup. Fresh follow-up checks passed ten feedback-action rows at default and ordinary window sizes, plus the save/recovery and editor lifecycle suites. Native Keep, Undo and Dismiss retests on the corrected build completed without the earlier teardown crash. Supervised runs quit through the app with status 0. One later feature-smoke relaunch lost its supervisor; its exact exit status is unknown and is not counted as a clean-exit pass.

Earlier smart-formatting integration passed 15 private/offscreen suites with 374 passing entries, no failures and two optional link screenshot skips. Those runs cover policy, configuration, editor history, Markdown round trips, Settings and the archived upgrade fixture. They are historical checks for their tested source, not a fresh full-suite run of each later UI revision.

All native development checks used synthetic notes and isolated app state. An actual old-process-to-development-process compatibility smoke preserved note bytes, view state and disabled assistant grants. Earlier package extraction and CMake install/remove checks do not establish a pacman transaction or qualify the final package containing later formatting fixes. The local package checks below use the final executable. Ordinary-use beta feedback and system package transactions remain separate from these scoped results.

## Local 0.7.0 package checks

The December 4 source passed 14 affected Qt suites with 281 passing entries, no failures and no skips. Counts include setup and cleanup. The sandbox initially prevented three suites from creating private UNIX sockets; the same suites and assertions passed with local socket access. Separate MCP checks passed 14 tests, including the real app bridge. The signing-bootstrap fixture passed 15 cases with throwaway keys and fake pacman; it installed nothing.

The 0.7.0-1 Arch archive passed 57 checks for required files, dependency pins, permissions, desktop assets, ELF linkage and host-path leaks. It includes the smart-formatting guide. A private offscreen smoke of the extracted app and companion checked tool discovery, baseline reading, create/save/status, idempotent retry, append and update with exact bytes, and a search request. That search request did not assert result completeness.

An actual 0.6 process created a synthetic note, and the extracted 0.7 app read and appended it in the same disposable profile. The check preserved an unrelated CRLF/Unicode note, view-state fixtures and preferences. A separate profile kept assistant grants disabled across the old app, new app and restart; no endpoint or unintended write appeared. Grants were seeded fixtures, not a new Settings consent test. These checks do not establish a real pacman upgrade/removal, final native package acceptance or cross-machine compatibility. No system installation or public release was performed.

## Previous releases and qualification limits

The 0.6 setup/recovery changes passed scoped native checks for folder validation and persistence, correctable errors, save Retry, failed-save close refusal and conflict-copy preservation. Large-text setup/navigation checks and a separate matching-source forced-Dark probe passed. Forced-Dark rendering in a test process does not prove the host's native appearance hint works. The archived 0.5-format fixture is a compatibility test, not an actual old-process upgrade.

The 0.5 assistant-editing release passed scoped functional and installed-package checks, including a private app/companion smoke. The compact Settings selector failure was traced to a test clicking before an animated popup became visible; focused offscreen, minimal and accessibility checks passed after correcting test timing. An XCB rerun was not available. The 0.4 read-only interface passed grant/revocation, draft/saved reads, pagination invalidation, closed-file indexing, recovery and Settings focus checks, plus an app-backed MCP integration test.

These records do not replace broader qualification. Earlier sanitizer, performance, memory and cross-machine work has not been reclassified as passing because later functional checks passed. Original performance/memory budgets are outside the current functional acceptance scope. Failed, interrupted, partial and unrun campaigns remain distinguishable from successful scoped runs. Detailed command journals, private profiles and investigation reports stay outside the product repository; reusable tests, fixtures and runner instructions belong here.

## MCP compatibility

The local companion was checked in isolated profiles without model turns or persistent client registration:

| Client | Verified version | Scope |
| --- | --- | --- |
| Official MCP SDK client/server | 2.4.0 | Discovery, status, saved/draft reads, bounds, revocation and unavailable-app handling. |
| Independent Python client | Standard-library implementation | Protocol 2025-06-18, exact reads and draft-aware search. |
| Codex CLI | 0.160.1 | Status, exact reads and draft-aware search; protocol revision was not exposed. |

Only Node 26.11.1 was qualified in these runs; the companion declares Node 20 or newer. See [assistant access](assistants.md) for tool limits and symlink/missing-file restrictions. Concurrent hostile same-user pathname swaps and live different-user peer rejection were not qualified. No built-in model or network service is involved in smart formatting.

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

Follow [tests/live/README.md](https://github.com/RolittapesReal/hyprnotes/blob/main/tests/live/README.md). It uses nested compositor, isolated app state, and scoped cleanup. Live tests require an existing Wayland/Hyprland session and can be invalidated by host display loss. They are opt-in and are not covered by offscreen CTest.

## Release package checks

Build unprivileged with staged companion dependencies, then check the exact archive printed by that run:

```sh
python3 packaging/tests/check_source.py
CMAKE_BUILD_PARALLEL_LEVEL=1 MAKEFLAGS=-j1 packaging/build-package.sh
python3 packaging/tests/check_package.py packaging/out/run.YOUR_BUILD/pkg/hyprnotes-0.8.0-1-x86_64.pkg.tar.zst
```

The package script does not install anything and invokes makepkg with `--nocheck`; the build is not a test-suite pass. The source/package checks cover tool and version agreement, required docs and licences, installed-guide links, metadata, permissions, assets, ELF linkage and private-path/artifact leaks. App/companion smoke tests must run the extracted payload with isolated HOME/XDG/Hyprnotes state; running the installed launcher would test a different payload. Retain the exact archive checksum with the release results.
