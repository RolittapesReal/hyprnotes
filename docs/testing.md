# Testing and validation

Use disposable notes and private HOME, XDG and HN directories when exercising the app. Keep generated builds, logs, screenshots and investigation reports out of product commits. Test source, fixtures, fuzz seeds and these instructions belong in the repository.

The commands below are recipes; they do not say that a particular run passed. When recording a run, include the source revision, toolchain, failed or skipped cases, and whether it used Qt offscreen or a live compositor. Offscreen tests do not establish Wayland behavior.

## Qualification limits

Scoped 0.3 UI acceptance and the Part A functional closeout do not establish full hardening qualification. The earlier ASan/LSan/UBSan aggregate was 87/88; a load-time assertion failed, though there was no sanitizer diagnostic. Historical TSan runs also had failing timing assertions. The recorded stress campaign failed PSS and performance gates. These remain failures. Narrowing the release scope did not turn them into passes.

Compositor results come from one Arch/Hyprland environment. Detailed source manifests, failed runs and audit histories are retained locally. They do not replace rerunning affected checks on a new source snapshot. Source-mode notes are preserved byte for byte; this does not establish general serializer idempotence. Emoji input coverage still has an expected failure. Large source-mode inputs can block the event loop.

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

ThreadSanitizer needs an instrumented Qt to detect Qt-internal synchronization. The recorded runs build the product with `-DHN_SANITIZE=thread` against Qt 6.12 built with `-fsanitize=thread` (QtCore, Network, Gui, Widgets, Test, Sql, Concurrent and DBus). QtGui must use the same md4c as the system, version 0.6.0; otherwise Markdown editor tests fail for toolchain reasons.

That setup uses two Qt-internal entries in `tests/sanitize/tsan.supp`: `QObjectPrivate::maybeSignalConnected` and `QHttpThreadDelegate::~QHttpThreadDelegate`. `tests/sanitize/tsan-controls.sh QT_PREFIX` checks them with Qt-only reproducers in `tests/sanitize/tsan_controls/`. The Qt races appear without the suppressions and disappear with them; separate races involving an `int`, a `std::string` and a lambda-capture destructor remain visible, with and without `ignore_interceptors_accesses`. Unsuppressed product reports are retained with the evidence.

Runner rebuilds sanitizer trees when needed. Valgrind and heap modes use the tools container and configure a container build. `all` runs all four stages. Test counts are guarded so empty or incomplete runs fail.

## Coverage

Coverage uses GCC gcov instrumentation and Debug-like settings:

```sh
cmake -S . -B build-cov -G Ninja -DHN_COVERAGE=ON -DCMAKE_BUILD_TYPE=Debug
cmake --build build-cov
tests/tools/coverage.sh
```

The coverage runner rebuilds `build-cov`, clears old `.gcda` and report files, runs CTest in scratch HOME/XDG/HN directories, then collects line data and HTML/JSON reports. A failed test run still produces diagnostic coverage, but the command exits nonzero. The collector needs `gcov` and `gcovr`; install `gcovr` in a disposable Python virtual environment and add its `bin` directory to `PATH`, for example `python3 -m venv "$TMPDIR/hyprnotes-gcovr" && "$TMPDIR/hyprnotes-gcovr/bin/pip" install gcovr && PATH="$TMPDIR/hyprnotes-gcovr/bin:$PATH" tests/tools/coverage.sh`. Do not rely on pre-existing reports or machine-specific log paths.

## Fuzzing

Clang/libFuzzer only:

```sh
cmake -S . -B build-fuzz -G Ninja -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ -DHN_FUZZ=ON
cmake --build build-fuzz
BUILD="$PWD/build-fuzz" tests/fuzz/run.sh 12
```

The argument sets minutes per target. The runner keeps artifacts under the build tree, merges observed edge coverage without hit-count features, and checks corpus file and byte caps after merging. A short smoke run is not a full campaign. The Markdown target checks export/import/export stability; a separate check covers byte preservation when the editor selects Source mode. Neither establishes general semantic equivalence.

## Stress and chaos

```sh
cmake -S . -B build-stress -G Ninja -DHN_STRESS=ON -DCMAKE_BUILD_TYPE=Release
cmake --build build-stress
BUILD_DIR="$PWD/build-stress" OUT="$PWD/build-stress-results" CHAOS_MIN=120 tests/stress/run_all.sh
```

The default stages include `repo_disk`, `app_soak` (20 minutes) and `chaos` (120 minutes). The runner redirects HOME, XDG and HN storage into temporary directories and removes session scratch on exit. `QUICK=1` shortens runs and is not valid for reporting. `SOAK_MIN` and `CHAOS_MIN` set durations. The `repo_disk` stage deletes only `hn-*` under `DISK_TMP`; point it at a dedicated scratch directory. A full run can take hours, so avoid overlapping it with measurements.

## Live Wayland / Hyprland checks

Follow [tests/live/README.md](../tests/live/README.md). The recipe uses a nested compositor, isolated app state and scoped cleanup. Live tests need an existing Wayland/Hyprland session and can be interrupted if the host display is lost. They are opt-in and are not covered by offscreen CTest.
