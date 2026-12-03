# Roadmap and Deferred Work

Updated 2 December 2026 against integrated `main` at `d67902c` and the hardening work recorded in `docs/HANDOFF.md`.
This page lists remaining work, without promising dates. Scope and owner decisions are in `docs/spec-addendum-v0.2.md`;
qualification limits are in `docs/KNOWN_LIMITATIONS.md`. Test and integration evidence belongs in the handoff and linked CI runs.

## Open owner decisions

| Item | Question | Where |
|---|---|---|
| Q-01, Q-02 | Is a physical legacy fixture available for the 800 MHz and 512 MB tier, or is that floor dropped? | Addendum, `research-deferred` section 7 |
| Q-03 | Which broadcast receivers and USB-DMX models must be supported? | Addendum |
| Signing | Budget and publisher identity for Windows and macOS signing | `research-deferred` section 8 |
| True-peak | Supply a music/codec corpus and qualify the opt-in limiter; synthetic tests exist | `dynamics` spec |
| DEC-10 | A key-detection corpus. Accuracy on real music is unknown. | Addendum, `KNOWN_LIMITATIONS` L-03 |
| CLAP host | Which host is the first officially supported one (REAPER is suggested) | `research-deferred` section 9 |

The owner selected existing commercial JUCE licensing and requested standalone, VST3 and CLAP release targets on 22 October.
No StageSignal source license is granted by this repository. See `docs/DISTRIBUTION.md`; AGPL is not an outstanding product decision.

## Implemented foundation

All 19 portable modules exist, including audio, MIDI, routing, media, recording, broadcast, performance tools, Show Doctor and
the command palette. The JUCE application has operator controls, audience windows, audio/MIDI/UDP adapters, native display identity,
optional external FFmpeg media/recording/broadcast paths, and OS secret-store adapters. Native camera support is implemented on
Windows/macOS; Linux reports Unsupported. Implementation and automated tests do not qualify physical hardware or live services.

## Remaining engineering work

| Area | Remaining work |
|---|---|
| Recording and broadcast timing | Verify processed-audio delay compensation through the actual encoder/muxer; raw-pipe runners do not consume per-block capture timestamps. Measure one-hour drift on devices. |
| Credential handling | FFmpeg arguments still expose resolved stream credentials to sufficiently privileged local processes (P-10). Redaction of supported diagnostic formats does not recognize arbitrary unlabelled secret text. |
| Filesystem recovery | Harden native temporary-file creation, backup rotation on interrupted saves, external restore-path races and cleanup-error propagation. Memory-filesystem fault tests do not establish OS power-loss durability. |
| Benchmark | BEN-01/02 execute real raster/compositor workloads. BEN-03 through BEN-06 and physical BASE-tier qualification remain incomplete. |
| Operator controls | Text placement/size remain preference-only. Complete accessibility and host-specific input checks against actual devices and assistive tools. |
| Optional USB-DMX | Select the first adapter and implement/qualify its serial transport. Core frame builders are not a working serial adapter. |
| Distribution | Signed/notarised builds, supported-host validation and release qualification remain open. |

The earlier claim that the app is a placeholder and the core modules are missing is obsolete. Avoid rebuilding those features from
historical roadmap text; start with the current source, handoff and CI.

## Deferred by owner or research

| Item | Status |
|---|---|
| WebRTC (WHIP) | Deferred. Only through FFmpeg if wanted later. |
| RTP and RTCP contribution | P2/later. Draft PR #28 preserves a separate Win32 prototype; it is not integrated into the JUCE architecture. |
| projectM renderer | Optional, off by default, no presets shipped |
| Audience sound moments and silhouettes | Needs a written privacy decision first |
| MIDI 2.0 | Deferred |
| Projection mapping, all-output recording | Non-goals |
| Legacy-OS shell for the 800 MHz floor | No-go for v0.2 |

## Evidence still missing

These need a person and real equipment, and are recorded in `docs/TRACEABILITY.md` as manual:

- Hardware qualification for each DMX node and adapter (L-02)
- Sync measured over an hour on real devices (L-05)
- Four-hour soak on every OS (L-06)
- Live broadcast receivers (L-07)
- Assistive technology pass (L-08)
- Music-corpus accuracy (L-03)

## How this list changes

When an item moves, update the module spec's Status, the traceability row, and the matching limitation, in one PR. Nothing moves to Implemented on a spec-only change.
