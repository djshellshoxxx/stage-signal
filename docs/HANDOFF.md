# Engineering handoff

Updated 2 December 2026 (America/Los_Angeles). This is the current engineering ledger. October handoffs and `GAP_AUDIT.md` are historical evidence, not a current assignment list.

## Repository and integration

- Work started from `main` at `d67902c8b076d264e8b03a9a5540e66e6c7d163a`. Its six CI jobs passed in [run 46855292877](https://github.com/djshellshoxxx/stage-signal/actions/runs/46855292877).
- The hardening work reuses `feat/app-contract` in [PR #29](https://github.com/djshellshoxxx/stage-signal/pull/29); no direct changes to `main` or force pushes. That PR and its exact head checks are the authoritative merge record. Implementation and independent source review have finished; the integration lead owns the remaining CI/merge gate. Do not merge a new head using an older head's checks.
- Before the final follow-up, head `357e785` had Ubuntu core passing in [run 47028271565](https://github.com/djshellshoxxx/stage-signal/actions/runs/47028271565); Windows/macOS core and both macOS app jobs were still queued, with Linux app waiting on core. The superseded run was cancelled and no competing active repository run was found. The queue cause was not established.
- PR #15 is already merged into main. Its former integration branch is not the current development base. The native display identity, VST3 matrix, media/camera work and commercial JUCE decision are integrated; do not rebuild them based on old handoffs.
- At the branch audit, 27 of 30 non-main branches were ancestral to main. The three unique draft PRs were #26 (`33ad9463`, old README/CHANGELOG/TODO/roadmap), #27 (`b85db498`, historical handoff) and #28 (`8d6b837d`, an alternative Win32 implementation).
- #26's useful roadmap correction and #27's useful implementation/gap history are consolidated here and in `docs/wiki/Roadmap-and-Deferred-Work.md`. Their historical claims that main lacks the app, that the UI is a placeholder, or that AGPL is still an owner decision are superseded. Preserve their branches until the replacement documentation is integrated.
- Preserve #28 and `claude/jolly-hawking-608dbp`. Its 22 unique commits/316-file diff include incompatible Win32/GDI, RTP/RTCP and serial/media prototypes. Do not merge it wholesale or delete its unique work. RTP remains P2/later and optional USB-DMX still needs a selected adapter.

## Implemented in this execution

| Area | Changes and verification boundary |
|---|---|
| Persistence | Preserve unreadable, oversized and newer-format primary saves; reject invalid numeric conversions and raw NUL in JSON; protect occupied restore paths in serialized use; verify bundled show checksum and media references. Legacy unknown media size remains compatible in either duplicate-reference order. |
| Native file ownership | Reserve save/settings/autosave/backup temporary siblings exclusively, preserve occupied files and links, and retry bounded alternate names. Native writes sync their original open handle. Recording folder probes remove only their own created file; WAV segments and session journals refuse occupied names. |
| Recording integrity | A failed first segment leaves the recorder stopped. WAV and journal paths use native UTF-8 conversion; recovery is tested in a Unicode folder. Journal CRC lookup is immutable, checksum parsing retains its input string, and native sync errors are returned. |
| Archive and diagnostic security | Overflow-safe exact archive expansion/total checks. Redact complete Authorization and Proxy-Authorization fields, including horizontal whitespace and multi-parameter schemes. |
| Broadcast | Apply the shared redactor; retain only complete sanitized stderr lines, bounded to an 8 KiB tail; discard lines over 16 KiB through their delimiter. Cover every two-read split of representative URL/Bearer/header credentials, both exit paths and adapter startup-error output. Arbitrary unlabelled secrets and FFmpeg argument exposure remain outside this fix. |
| Show/output policy | Route BPM/key toggles through normal show actions, with target, finite-value, trigger and revision checks; persist one flag per logical output and expose it in snapshots. Reject overflowing output-selection values before narrowing. |
| Desktop integration | Replace policies when reloading reused output IDs, reject unsupported router layouts before replacing active state, serialize show load/tick/reconfigure publication, report plugin-state failures. Setup reads each output's actual flag and exposes controls for Audience, Independent and Duplicate routes; Controls remains informational. |
| Live text | The action and operator button clear only the requested output, with unknown IDs refused. The renderer retains desired text separately for each configured output, preserving distinct updates between frames and ordering global/targeted requests by sequence. Reconfiguration retains existing replay behavior and blocks stale requests from reviving old text. |
| Build | Compile the identical doctest implementation once as an OBJECT target, with all 19 CTest executables still linking their own test cases. No assertion, warning or CI gate was removed. |
| Processed-audio timing | Trim DSP startup padding, timestamp delivered samples at their original capture position, preserve the raw analysis clock, reset across gaps/rate changes, and report the full true-peak delay. Reject future source mappings before delay compensation. This fixes the processed tap, not the FFmpeg muxer timeline. |
| Documentation | Correct the About license text, refresh the roadmap, label historical contract/audit status clearly, retain owner scope and unqualified capabilities. |

Worker source commits: UI `94fad8e` and `e31ad22`; security `a5aa5d9` and `9eac4fc`; persistence `9db12be` and `ddd0bc1`; broadcast `87b9890` and reviewed framing repair `adca08e`. Independent review caught and repaired the legacy-size compatibility regression and partial-line credential leak before publication. Local source/cherry-pick IDs record provenance and may not be reachable from origin; the published PR head/tree is authoritative.

Audio timing source commits: `0396068`, `214d93a` and boundary repair `fb78a18`. Independent review checked discontinuity/gap semantics, raw versus processed clocks and downstream WAV/FFmpeg consumers.

Later source commits: exclusive saves `e4995d8`, WAV preservation `6b7e12d`, folder probe `3a2b74b`, targeted clear `f91aa97`, journal integrity `691b76a`, renderer state `7a4339d` plus registry integration `62a867f`. The final locally integrated code commit is `c8c2ee1`; its tree `1d72815c75eadfa202e335cd730fbfcc0d5aff4f` matched the app build worktree. Subsequent ledger edits change documentation only. A fresh independent reviewer found no integration blockers in the complete follow-up delta.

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
- Follow-up persistence: the old writer removed an occupied temporary file. The exclusive writer passed **78 cases / 914 assertions**, three runs, including native Linux hard links, symbolic/dangling links, Unicode names, bounded exhaustion and crash retry. Removing automatic stale-file cleanup reduces the number of mutating operations traversed by the fault tests; the assertions still cover every remaining mutation.
- Follow-up recording: the original WAV backend failed 2 cases / 8 assertions; the original journal failed its collision case / 15 assertions. The final recorder passed **43 cases / 12,723 assertions** three times, including Unicode WAV/journal recovery and independent concurrent writers. The final Release CMake recorder target also passed three times. Sync-error propagation and the checksum input-lifetime repair were source-reviewed; no injected native sync failure or sanitizer run is claimed. Automatic review stopped the original journal worker's turn; the coordinator completed ordinary filesystem and concurrency verification.
- App regressions: the old text-clear handler failed rendered target isolation; the old recording-folder probe changed an existing `.ss_write_test` during a successful recording. The repaired cases passed three runs. All three new renderer tests failed against the old host, then passed with the repair: pending updates to two outputs, global/target ordering, and stale delivery across reconfiguration.
- **Final integrated code:** all **19/19 portable CTest suites passed**, Standalone/VST3/CLAP built, and **50/50 selected display-free app tests passed**. The eight focused renderer/text/recording cases passed three consecutive runs. These include real file and process paths where stated, with fake devices/encoders where specified; they are not a full local Xvfb or hardware qualification run.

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
2. Complete interrupted backup rotation, atomic no-replace restore commit, cleanup-error propagation and directory-entry durability. Exclusive creation now protects the temporary/segment/journal leaf at open time; later reads, renames and cleanup assume a trusted directory. Restore still has an existence-check/commit race. Stream/file flushing and in-memory faults do not prove power-loss durability. Saving preserves occupied temp names and can exhaust its 16 candidates; maintenance must distinguish abandoned files from another writer's files.
3. Keep stream credentials out of FFmpeg process arguments (P-10). Pattern redaction handles tested forms, not arbitrary unlabelled text from a child.
4. Complete BEN-03 through BEN-06, text placement/size controls and supported-host validation. The MediaWorker loaded-item count still uses one text expiry aggregate, so targeted clears are not a per-output text inventory. Preserve honest Incomplete/Unsupported states.
5. Run actual audio/MIDI/camera/DMX/display loss/hotplug tests, OS credential-store round trips, live RTMPS/SRT receiver tests, assistive technology, one-hour sync and four-hour soak per supported OS. No named device or receiver is qualified here.
6. Supply licensed music/codec corpora for tempo/key and limiter qualification; qualify BASE hardware; arrange signing/notarisation. No source license grant was added. The owner selected commercial JUCE and standalone/VST3/CLAP targets on 22 October; AU is outside scope.

## Execution-ready continuation

Fetch current main and PR #29's head; use an isolated checkout of that remote head, rather than assuming local provenance commits are a fast-forward continuation of origin. Check its exact CI first, diagnose failures, and merge only when required checks and review pass. Then close superseded documentation PRs #26/#27 without discarding their preserved history; keep #28's unique prototype. Read WORKER_RULES, addendum, this ledger, KNOWN_LIMITATIONS and the relevant module specs. Next, reproduce one remaining backup/restore transaction defect or verify actual encoder PTS/gap handling with a local recording. Acceptance: old-version repro, narrow implementation, native/fault/edge tests appropriate to the change, independent review, integrated core/app verification and exact-head CI. Do not repeat the completed exclusive-create, targeted-clear or renderer mailbox work. Preserve owner exclusions and truthful qualification boundaries. Update this ledger with actual results, integration SHAs and active ownership.
