# 0007: Where test automation lives

- Status: Accepted
- Date: 2026-11-22
- Decided by: the maintainer

## Context

[ADR 0002](0002-headless-ai-testing-first.md) asks for tests an agent can run without a headset and without
the maintainer. The first concrete need (2026-11-22): an agent has to run console commands in the running
game itself (add items for a Pip-Boy test, remove them again) and read values and console text back,
instead of asking the maintainer to type them.

Options considered for the game-level part:

- **The co-op mod's lab channel** (a named pipe that runs console lines, compiled into every build of the
  co-op mod, off by default). Works today, but only while the co-op mod is loaded, its reply does not carry
  the console text, and extending it means code under the co-op mod's licence (derived works must use the
  same licence).
- **Inside FNVVR.** FNVVR is a `d3d9.dll` loaded through DXVK, without any dependency on xNVSE; running
  console lines would need its own game addresses for the console and script compiler. It would also be a
  game-level feature in a VR mod whose upstream scope is VR adaptation only (no co-op logic, nothing
  invasive, no new dependencies), and it would widen the fork's distance from upstream.
- **A small xNVSE plugin of our own.** Uses xNVSE's console and script interfaces, works with and without
  FNVVR and the co-op mod, builds like other xNVSE plugins (CMake, Visual Studio, x86), own licence.

## Decision

Test automation is split by what it touches; each part lives where that knowledge already is:

| Part | Lives in | Contents |
|---|---|---|
| VR side | FNVVR (this repository) | The VR test channel ([docs/testing/vr-test-channel.md](../testing/vr-test-channel.md)): `d3d9.vrTestChannel`, off by default, a layer in front of the real backend with its own named pipe; head and hand poses, named actions, sticks, aiming at panels, waiting for frames, captures of eyes and panels. Works with the emulator, SteamVR's null driver, a null OpenXR runtime and a headset. |
| Game side | [FNVVR-Test-Bridge](https://github.com/joschi127/FNVVR-Test-Bridge) (own repository, zlib) | xNVSE plugin: named pipe for the current Windows user on the same PC, runs console lines and `eval` expressions on the main thread, answers with the console text and `ok`/`err`. Off unless its INI says `Enabled=1`. Python tools `tools/fnvtest.py` and `tools/fnvtest/` for both channels. |
| Null OpenXR runtime | [openxr-null-runtime](https://github.com/joschi127/openxr-null-runtime) (own repository, MIT) | Standalone headset-free OpenXR 1.0 runtime (32-bit and 64-bit Windows) for runs of FNVVR's OpenXR backend without a headset or VR software. |
| Co-op side | Co-op mod / [FNVVR-Coop-Compat](https://github.com/joschi127/FNVVR-Coop-Compat) | `fakefriend`, fake lag, second-copy mode, co-op debug commands, as they are. |
| Orchestration | Generic parts public, machine details in the maintainer's local notes | Start a run, back up and restore, collect logs, verdict (ADR 0002). Helper scripts in Python. |

The co-op mod's lab channel is not used; it stays off (`LabChannel=0`).

Both channels are independent of each other and of the co-op mod: the VR channel needs only FNVVR, the
game channel only xNVSE and the bridge. The Python tools (in FNVVR-Test-Bridge) use whichever channels a
test needs; both channels report a frame number, and the tools measure the offset between them so a test
can use one numbering.

Requirements for FNVVR-Test-Bridge (maintainer, 2026-11-22):

- run console commands and read values back (expression results and the console's printed text). Found
  2026-11-22 (run c29): many game commands (`tgm`, `getav`, `getgamesetting`) print only when typed into the
  console itself, so through the bridge they print nothing; values are read with `eval`, which always works,
  and the printed text is captured for everything that prints anyway (`help`, plugin and script messages).
  Maintainer's decision: leave it so;
- usable for FNVVR alone; the co-op mod is optional;
- test changes stay in memory; nothing is saved unless someone saves;
- a memory status of the game process (address space free, largest free block, used; committed and resident
  memory) on request, in both channels, also without the co-op mod;
- talking to the person in the headset (maintainer, 2026-11-22): notifications as the game's HUD message
  with a sound and a chosen time on screen (`notify`, bridge; default 8 s), repeated by the tools after 30 s
  while the person has not reacted (texts kept short: a long one is hard to read in time); questions with up
  to four answer buttons in the game's message box (`ask`/`answer`, bridge; one question at a time); and a
  "done" signal without an open question: both hands held above the head for about a second (a pose, no
  buttons: the sticks' clicks are sneak and VATS), counted by the VR channel (`signal=N` in `state`, hold time
  `d3d9.vrTestSignalHold`) and confirmed by a short HUD notification. It is active only after a test tool
  turned it on through the VR channel (`signal on`, once per test session, in memory only), so it never
  fires while someone plays alone with the channels left on;
- opening the Pip-Boy on its panel testable without a person (maintainer, 2026-11-22): directly
  (`pipboy open|close` in the VR channel, the same path as the gesture, only when the game could open it) and
  by the gesture of looking at the left wrist (the VR channel reports where the Pip-Boy's screen is on the
  left controller and whether it is looked at; the tools compute the hand pose from it);
- clean, short documentation of every implemented feature and how to use it (bridge README and protocol;
  for the VR channel `docs/testing/vr-test-channel.md`), updated in the same commit as the feature;
- **no performance cost**: with `Enabled=0` the plugin does nothing at all; enabled and idle it does one
  atomic load per frame. Measured 2026-11-22 in the headset (bridge and VR channel on and idle against both
  off, standing still at the same spot, 90 fps both): game thread about 6.3 against 6.6 ms per frame, process
  about 1.10 against 1.15 cores, so no measurable cost. Both may stay on while playing (maintainer's
  decision); they are switched off for performance measurements of other changes.

## Consequences

- One more repository and DLL to build (Windows, Visual Studio) and install for test runs. The install is
  part of the test setup, never needed for play.
- FNVVR stays free of game-level test code; its own test additions stay VR-only and upstream-friendly.
- The bridge protocol is plain lines, so the same client serves a test on either PC (on another PC the
  client runs there, for example over SSH, since remote pipe clients are rejected).
- Follow-up: measure the idle cost; add waiting for states (for example "until loaded") when a test needs it.
