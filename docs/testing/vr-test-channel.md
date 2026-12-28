# VR test channel

Lets test tools drive FNVVR's VR input and look at what it shows, without a person in the headset. Part
of the test split in [ADR 0007](../adr/0007-where-test-automation-lives.md): the VR side lives here in
FNVVR, the game side (console commands, values) in
[FNVVR-Test-Bridge](https://github.com/joschi127/FNVVR-Test-Bridge), whose Python tools speak both
channels. Each channel works on its own: this one needs neither xNVSE nor the bridge nor the co-op mod.
With a person in the headset, the tools run a guided session (HUD steps, questions, the hands-up signal
counted here): see FNVVR-Test-Bridge's [guided headset sessions](https://github.com/joschi127/FNVVR-Test-Bridge/blob/main/docs/headset-sessions.md).

## Switching it on

```
d3d9.vrTestChannel = True            # dxvk.conf; default False
d3d9.vrTestPipeName = FNVVR-Test-VR  # optional
```

FNVVR then puts a test layer in front of the real backend (emulator, OpenVR or OpenXR). With no requests it only
passes everything through. The DXVK log names the pipe (`VR: Test channel listening on ...`). Leave it off
on while playing if convenient: idle it costs no measurable frame time (measured 2026-11-22); switch it off
for performance measurements of other changes.

It works with every backend:

- **Emulator**: the usual case for automated tests. With the test channel on, the emulator's controllers drive
  the game as a headset's do (actions, sticks, the laser on the menu panel); without it the emulator keeps its
  keyboard gamepad. Set `d3d9.vrEmulatorRunWithoutFocus = True` as well, or the game stalls whenever another
  window has the focus.

  What the screen shows in the emulator: the game's window shows a flat view of the world, and the preview
  window ("VR preview") the two eye images FNVVR hands to the VR runtime. In VR the menus, the Pip-Boy on a
  panel, the HUD and the lamp bar are not drawn into those images but handed over as separate panels, which a
  real runtime (SteamVR) composites into the headset's view. The emulator has no compositor of its own, so its
  preview window draws the panels and the lasers itself (`d3d9.vrPreviewPanels`, default on); the game's
  window shows neither. `capture panel <panel> <file>` gives a panel's own image, `capture eyes` the eyes
  without panels, both at full resolution; a screenshot of the preview window shows everything together, as
  sharp as `d3d9.vrPreviewWidth` (default 1000 pixels for both eyes) makes it.
- **OpenVR with SteamVR's null driver**: the real OpenVR path without a headset.
- **OpenXR with a null runtime**: the real OpenXR path without a headset or VR software, with
  [openxr-null-runtime](https://github.com/joschi127/openxr-null-runtime), chosen for
  the game's process only (`XR_RUNTIME_JSON`).
- **OpenVR or OpenXR with a headset**: allowed, for example to press actions while a person watches. A set head
  pose makes the image disagree with the real head, so leave the head alone there.

Tests do not need a screen to look at: captures are read back from the GPU, so `capture eyes` and
`capture panel` give full images with the monitor switched off or showing another input (tried with the
emulator and the null OpenXR runtime; in VR the game's window is hidden). Only screenshots of a window, such
as the emulator's preview, need the window to be shown. A PC with no display at all reported by Windows is
untested.

## Protocol

Named pipe `\\.\pipe\FNVVR-Test-VR`. One tool at a time, only the Windows user running the game, no
remote clients. One request line in (`\n`), answer lines back; the last answer line is `ok ...` or
`err ...`. Requests are handled on the render thread when the next frame polls its input. A request
without an answer after 60 seconds gets an `err` (split longer waits).

Poses are `<x> <y> <z> <yaw> <pitch> [roll]`: metres in tracking space (+Y up, -Z forward) and degrees
(yaw turns left, pitch looks up, roll tilts left).

| Request | Answer | What it does |
|---|---|---|
| `ping` | `ok pong fnvvr-test-vr 1` | |
| `memory` | `ok vfree=<MB> vlargest=<MB> vused=<MB> vtotal=<MB> private=<MB> workingset=<MB>` | The game process's address space (free, largest free block, used, total) and committed / resident memory; answered on the pipe's thread, so also during loading screens |
| `state` | `ok frame=<n> backend=<name> context=<game\|menu> panels=<shown> head=<real\|set> left=... right=... move=... turn=... actions=<held> signal=<n\|off> repeat=<n\|off>` | `frame` counts VR frames since start (during loading screens and movies, each present counts as a frame) |
| `head <pose>` | `ok` | Sets the head until released; the eyes keep their place relative to the head |
| `hand left\|right <pose>` | `ok` | Sets a controller's grip and aim pose until released |
| `release head\|left\|right\|move\|turn\|all` | `ok` | Gives it back to the real backend (`all` also lets go of held actions) |
| `press <action>` | `ok` | Action down for 4 frames, so menus see it |
| `hold <action>` / `up <action>` | `ok` | Action down until `up` |
| `stick move\|turn <x> <y>` | `ok` | Replaces the stick (-1..1, +X right, +Y forward) until released |
| `aim left\|right <panel> <u> <v>` | `ok target <x> <y> <z>` | Sets the hand so its laser points at that point of the panel (u: 0 left .. 1 right, v: 0 top .. 1 bottom); the hand stays where it is |
| `wait <frames>` | `ok frame=<n>` | Answers after that many frames |
| `waitframe <n>` | `ok frame=<n>` | Answers once frame `n` is reached |
| `capture eyes <prefix>` | `ok <prefix>-left.png <prefix>-right.png` | Both eye images of the next frame, full resolution |
| `capture panel <panel> <file>` | `ok <file>` | The panel's image the next time it is submitted (at once for panels drawn from system memory) |
| `pipboy` | `ok state=<closed\|changing\|open> looking=<0\|1> screen <f> <u> <r> facing <f> <u> <r>` | Where the Pip-Boy's screen is on the left controller (metres forward, up and right of it, and the way it faces) and whether the wrist is looked at; `screen unknown` before the game placed it |
| `pipboy open` / `pipboy close` | `ok asked; ...` | Opens it the way looking at the wrist does (only when the game could open it then), or closes it as B or the close sign do (also on the panel); `pipboy` shows the result a few frames later |
| `compass` / `compass <name> <value>` | `ok width=... top=... angle=... topdeg=... distance=... span=... backdrop=... opacity=... gap=... quest=...` / `ok asked; ...` | The compass's settings, or changes one in memory (for tuning its defaults in a headset session): `width`, `top` (shares of the field of view), `angle`, `topdeg` (degrees or `auto`), `distance` (metres), `span` (degrees), `backdrop on\|off`, `opacity`, `gap` (markers' distance from the strip, image pixels, negative nearer), `quest` (quest marker size); `topdeg 0` reads back as 0.01, as 0 means `auto`. The values match `dxvk.conf`'s `d3d9.vrCompass*` |
| `postprocess` / `postprocess <name> <value>` | `ok enabled=<0\|1> sharpen=... exposure=... contrast=... saturation=... vibrance=... tonemap=... bloom=... bloom_threshold=... lut_strength=... state=<on\|off\|failed> images=<none\|output\|output+bloom> lut_size=<n> lut=<path\|none>` / `ok asked; ...` | The settings and status of the eyes' post-processing (`d3d9.vrPostProcess`), or changes one from the next frame in game on, in memory only: `enabled` (`0 1 true false`), `sharpen`, `tonemap`, `bloom`, `bloom_threshold`, `lut_strength` (0 to 1), `exposure` (0.25 to 4), `contrast`, `saturation` (0 to 2), `vibrance` (-1 to 1), `lut` (a path as in `d3d9.vrPostLut`, may hold spaces, or `none` / `""`). Values out of range are refused. `state=off` also when the settings change nothing; `failed`: the log says why, the next change is a new try. `images` and `lut_size` (entries per axis, 0: none loaded) show what is in video memory: images only exist while the settings need them |
| `signal on` / `signal off` | `ok signal=<n\|off>` | Counts the person's "done" signal from now on: both hands held above the head for `d3d9.vrTestSignalHold` seconds (default 1), once per raise; `state` shows `signal=<n>`. Also counts "repeat": the left hand alone above the head for the same time while the right hand stays at least 25 cm below the head (raising both hands together, or lowering the right hand first after "done", does not count as repeat; holding the left hand up alone for the hold time does); `state` shows `repeat=<n>`. Off by default and after each start, in memory only |

Actions are FNVVR's named actions, not controller buttons (bindings are the runtime's business):
`attack twohandgrip activate jump reload sneak pausehold vats pause grab wait magazine menuselect
menuback menualternate menuoption menuprevious menunext menulefttrigger menurighttrigger`. Actions set by
the channel are added to the real controllers' (a real button still works); poses and sticks that are set
replace the real ones.

Panels: `menu world0 ... world8 questmarker compass hudstand hudhead hudwrist hudprompt hudcharge hudammo quickwheel terminal caravanvalues pipboyhint
pipboylampbar buttonlegend`. The Pip-Boy on a panel ([ADR 0006](../adr/0006-pipboy-on-a-panel.md)) is shown on `menu`.

Captures cost one stalled frame each (the image is copied back from the GPU); without a capture request
nothing is copied. The rows go from the GPU's staging buffer straight into the file, so the game's address
space only holds that buffer (the size of one image, about 9 MB at 1440x1600) for the moment of the
capture. The PNG is stored uncompressed. Floating-point images are converted from linear to sRGB. Paths
may contain spaces; the folder has to exist.

A request the pipe gave up on (after 60 seconds) is dropped by the render thread too, so a long `wait`
does not block later requests.

## Frame numbers across both channels

The bridge counts game frames on the game side, this channel counts VR frames; both report `frame=<n>`.
They start counting at different moments, so the Python tools in FNVVR-Test-Bridge measure the fixed
offset once (to about one frame) and offer one frame number for both.

## Code

`src/d3d9/vr/vr_test_*`: commands and input merging (`vr_test_commands`, `vr_test_input`, unit tested in
`tests/test_vr_test_channel.cpp`), the pipe (`vr_test_pipe`), GPU read-back (`vr_test_capture`), PNG files
(`vr_test_png`) and the layer in front of the backend (`vr_test_backend`), created in `vr_system.cpp`.
