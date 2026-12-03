# Engineering handoff

Updated 2 December 2026 (America/Los_Angeles). This is the current engineering ledger. October handoffs and `GAP_AUDIT.md` are historical evidence, not a current assignment list.

## Repository and integration

- Work started from `main` at `d67902c8b076d264e8b03a9a5540e66e6c7d163a`. Its six CI jobs passed in [run 46855292877](https://github.com/djshellshoxxx/stage-signal/actions/runs/46855292877).
- The hardening work reuses `feat/app-contract` in [PR #29](https://github.com/djshellshoxxx/stage-signal/pull/29); no direct changes to `main` or force pushes. That PR and its exact head checks are the authoritative merge record. At publication, implementation workers have finished; the integration lead owns the remaining CI/merge gate.
- PR #15 is already merged into main. Its former integration branch is not the current development base. The native display identity, VST3 matrix, media/camera work and commercial JUCE decision are integrated; do not rebuild them based on old handoffs.
- At the branch audit, 27 of 30 non-main branches were ancestral to main. The three unique draft PRs were #26 (`33ad9463`, old README/CHANGELOG/TODO/roadmap), #27 (`b85db498`, historical handoff) and #28 (`8d6b837d`, an alternative Win32 implementation).
- #26's useful roadmap correction and #27's useful implementation/gap history are consolidated here and in `docs/wiki/Roadmap-and-Deferred-Work.md`. Their historical claims that main lacks the app, that the UI is a placeholder, or that AGPL is still an owner decision are superseded. Preserve their branches until the replacement documentation is integrated.
- Preserve #28 and `claude/jolly-hawking-608dbp`. Its 22 unique commits/316-file diff include incompatible Win32/GDI, RTP/RTCP and serial/media prototypes. Do not merge it wholesale or delete its unique work. RTP remains P2/later and optional USB-DMX still needs a selected adapter.

## Implemented in this execution

| Area | Changes and verification boundary |
|---|---|
| Persistence | Preserve unreadable, oversized and newer-format primary saves; reject invalid numeric conversions and raw NUL in JSON; protect occupied restore paths in serialized use; verify bundled show checksum and media references. Legacy unknown media size remains compatible in either duplicate-reference order. |
| Archive and diagnostic security | Overflow-safe exact archive expansion/total checks. Redact complete Authorization and Proxy-Authorization fields, including horizontal whitespace and multi-parameter schemes. |
| Broadcast | Apply the shared redactor; retain only complete sanitized stderr lines, bounded to an 8 KiB tail; discard lines over 16 KiB through their delimiter. Cover every two-read split of representative URL/Bearer/header credentials, both exit paths and adapter startup-error output. Arbitrary unlabelled secrets and FFmpeg argument exposure remain outside this fix. |
| Show/output policy | Route BPM/key toggles through normal show actions, with target, finite-value, trigger and revision checks; persist one flag per logical output and expose it in snapshots. Reject overflowing output-selection values before narrowing. |
| Desktop integration | Replace policies when reloading reused output IDs, reject unsupported router layouts before replacing active state, serialize show load/tick/reconfigure publication, report plugin-state failures. Setup reads each output's actual flag and exposes controls for Audience, Independent and Duplicate routes; Controls remains informational. |
| Build | Compile the identical doctest implementation once as an OBJECT target, with all 19 CTest executables still linking their own test cases. No assertion, warning or CI gate was removed. |
| Processed-audio timing | Trim DSP startup padding, timestamp delivered samples at their original capture position, preserve the raw analysis clock, reset across gaps/rate changes, and report the full true-peak delay. Reject future source mappings before delay compensation. This fixes the processed tap, not the FFmpeg muxer timeline. |
| Documentation | Correct the About license text, refresh the roadmap, label historical contract/audit status clearly, retain owner scope and unqualified capabilities. |

Worker source commits: UI `94fad8e` and `e31ad22`; security `a5aa5d9` and `9eac4fc`; persistence `9db12be` and `ddd0bc1`; broadcast `87b9890` and reviewed framing repair `adca08e`. These were integrated into the reused branch with cherry-picks; consult its history for integration SHAs. Independent review caught and repaired the legacy-size compatibility regression and partial-line credential leak before publication.

Audio timing source commits: `0396068`, `214d93a` and boundary repair `fb78a18`. Independent review checked discontinuity/gap semantics, raw versus processed clocks and downstream WAV/FFmpeg consumers.

## Verification record

- GCC 14.2 / Linux x86-64 / Release: integrated portable build and **19/19 CTest suites passed**. Broadcast, persist, security and show also passed three consecutive integrated repetitions. Compile database confirms exactly one doctest implementation compilation.
- Persistence: original-library regression runs failed 10 cases/42 assertions; follow-up regression run failed 4 cases/7 assertions. Final **73 cases / 918 assertions passed**, three full repetitions.
- Security: **29 cases / 1,203 assertions passed**, three full repetitions; numeric and credential regressions were observed failing before the fixes.
- Broadcast: complete-field baseline failed, then split-input baseline failed 3 cases/72 assertions. Final **68 cases / 2,944 assertions passed**, three full repetitions.
- Root reproduced the original show defects with a native linked probe: overlay rejected as unhandled and `4294967297` selected output 1 after narrowing. The new integrated show suite passes.
- Timing: the original worker failed all three new fake-ingress/consumer cases. The repaired worker passed 3/3 three times; dynamics passed **47 cases / 325,607 assertions** three times after reproducing 240 reported versus 271 prepared true-peak delay samples. The additional near-future timestamp boundary passed in the linked app's three focused runs.
- The portable **19/19 suite result was repeated after the dynamics integration**.
- Linux desktop: **Standalone, VST3 and CLAP all built successfully**. The two new Setup tests were run against the original Setup implementation and failed with the expected checkbox and Independent-control errors, then passed with the fixes. The initial render fixture incorrectly expected an Independent route to auto-select a scene; it was corrected to select that scene explicitly and wait for frames produced after CONTROL reports selection. Active scene, black background, per-output state and rendered-label assertions remain enforced.
- **11/11 focused app tests passed three consecutive runs**: per-output composer policy/text, controller actions, saved/restored overlays, reused-ID reload and rejection preservation, three audio-timing cases and two Setup regressions. **27/27 additional app integration tests passed**: startup, plugin state/overrides, opt-in limiter, recovery, persistence, secondary mode, stuck-writer shutdown, MIDI/lighting/music wiring, zero-allocation capture, fake camera privacy, native process pipes, media, WAV recording and fake-FFmpeg recording/broadcast.
- Local Xvfb cannot start because this executor denies Unix-domain stream socket creation (`EPERM` before bind). The tests above used the supported display-free path (`DISPLAY=stagesignal-no-display`); a full local Xvfb suite is **not claimed**. PR #29's exact-head CI owns the full desktop self-test and platform matrix gate. No check was weakened to accommodate this environment.

Rebuild commands (use the pinned dependencies in `cmake/ss_deps.cmake`):

```sh
cmake -S . -B build -G Ninja -DSS_BUILD_APP=OFF -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel 1
ctest --test-dir build --output-on-failure
cmake -S . -B build-app -G Ninja -DSS_BUILD_APP=ON -DSS_BUILD_TESTS=OFF -DCMAKE_BUILD_TYPE=Release
cmake --build build-app --target StageSignal_Standalone StageSignal_VST3 StageSignal_CLAP --parallel 1
xvfb-run -a build-app/app/StageSignal_artefacts/Release/Standalone/StageSignal --selftest all
```

Constrained hosts should set `CMAKE_BUILD_PARALLEL_LEVEL=1` during JUCE configuration too, because the `juceaide` helper builds during configure. Local dependency preparation used CMake 4.5.1, Ninja 1.13.2, pinned JUCE `ea77444750de45e036e0279bb0291144bf8e3688` and clap-juce-extensions `7adee3a1bd4684d4caa5601100e364abccff4b4d` with submodules. Native Windows/macOS verification belongs to CI and actual platform testing, not this Linux run.

## Remaining work and limits

1. Verify the actual record/broadcast encoder timeline using the corrected processed-audio timestamps. Raw-pipe runners do not consume per-block PTS; end-of-stream flushing, encoder priming, one-hour A/V sync and drift qualification remain open.
2. Harden native filesystem semantics: exclusive/no-follow temporary creation, interrupted backup rotation, atomic no-replace restore commit, and cleanup-error propagation. The current restore existence check does not exclude another process creating a path between check and commit. Stream flushing is not proof of power-loss durability.
3. Keep stream credentials out of FFmpeg process arguments (P-10). Pattern redaction handles tested forms, not arbitrary unlabelled text from a child.
4. Complete BEN-03 through BEN-06, text placement/size controls and supported-host validation. Preserve honest Incomplete/Unsupported states.
5. Run actual audio/MIDI/camera/DMX/display loss/hotplug tests, OS credential-store round trips, live RTMPS/SRT receiver tests, assistive technology, one-hour sync and four-hour soak per supported OS. No named device or receiver is qualified here.
6. Supply licensed music/codec corpora for tempo/key and limiter qualification; qualify BASE hardware; arrange signing/notarisation. No source license grant was added. The owner selected commercial JUCE and standalone/VST3/CLAP targets on 22 October; AU is outside scope.

## Execution-ready continuation

Start from current main and this integration PR's exact head/status, not the October branch descriptions. Read WORKER_RULES, addendum, current HANDOFF, KNOWN_LIMITATIONS and relevant module specs; preserve #28's unique prototype. Use isolated worktrees, keep one integration PR and do not bypass checks. Reproduce the highest-priority remaining defect, specify the narrow change, implement and test it, obtain independent review, repair/retest, then integrate only after exact-head CI. For filesystem work, require fault-injection plus native tests of target preservation and no-follow/no-replace semantics; for audio timing, test discontinuities, startup padding, sample-rate changes and real encoder PTS before calling REQ-R03 complete. Update this ledger with actual commands/results, integration SHAs and remaining limitations.
