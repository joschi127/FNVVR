# 0009: A spectator view on the monitor

- Status: Accepted
- Date: 2026-12-19
- Decided by: the maintainer

## Context

In VR, FNVVR hides the game's window: the game renders at the headset's resolution for both eyes, and the
interface is on panels that the runtime composites into the headset's view only. People next to the player,
and recordings, saw nothing on the monitor, or only what Virtual Desktop mirrors. The emulator's preview
window (`d3d9.vrPreviewWindow`) shows both eyes side by side and is a test tool, not something to watch.

The maintainer's witcher3-vr project got a spectator view at the same time (branch `feat/spectator-view`): one
eye, undistorted, fullscreen, cropped to a flat field of view, with the HUD off, in 2D or as in VR, menus
whole. FNVVR should have one as good.

Options considered:

- A. Extend the preview window with a spectator mode. Less new code, but the test tool and the view for
  people watching would share their settings and window.
- B. A window of its own next to the preview.

## Decision

B, `VrSpectatorWindow` (`vr_spectator_window.cpp`), with the pure parts in `vr_spectator_view.cpp`
(unit tests in `tests/test_vr_spectator_view.cpp`). Requirements from the maintainer (dialogue 2026-12-19):

- One eye, the right one by default (`d3d9.vrSpectatorEye`). The eye images are undistorted already (the
  runtime corrects for the lenses), so the window shows a crop of the eye: centred on the eye's forward
  axis, with the window's aspect ratio, as wide as `d3d9.vrSpectatorFov` (90 degrees) asks but never past
  the eye's image (0 shows the widest).
- Fullscreen by default: a borderless window over the primary monitor (`d3d9.vrSpectatorFullscreen`,
  `d3d9.vrSpectatorMonitor`), or a window (`d3d9.vrSpectatorWidth`). Its own swapchain on the game's device,
  presented without waiting for the monitor; it never takes the focus (the game pauses without it).
  Closing it asks whether to quit the game (see "Update 2026-12-26" below); minimising it hides it.
- On by default, also in the code (`d3d9.vrSpectator`), with OpenXR and OpenVR, also with a null runtime.
  Off with the emulator, which has its preview.
- Three HUD modes (`d3d9.vrSpectatorHud`), the 2D HUD by default:
  - off: the world and the tiles in it (friends' names);
  - 2d: the HUD at fixed places, as in a flat game: the compass bar of ADR 0008 with health and ammunition at
    the top in the middle, the game's messages and subtitles (the head panel) where the game places them,
    in the window below the compass bar (run c102: at the top left they covered the bar's left end), conversation and chat lines at the bottom in the middle, and the right hand's health
    bar and compass at the bottom left only when the compass bar is off. Panels with no fixed place (the
    terminal, the caravan values, the quick wheel, the Pip-Boy panel's lamp bar and hint) and the tiles in the
    world are drawn where the headset shows them;
  - vr: every panel and the lasers where the headset shows them.
- Menus (the menu panel, also the Pip-Boy on the panel) fill the window in every mode, over the world dimmed by
  `d3d9.vrSpectatorMenuDim`. Screens without the world (main menu, loading screens) fill the window, with black
  bars where the aspect differs.

The windows learn which panels and lasers the backend shows from `VrPanelTracker`, which wraps the backend and
notes each call; the textures are noted where the renderer hands them over (`VrPreviewPanels`). The preview and
the spectator draw them with the same helper (`VrOverlayDraw`). The spectator draws the panels as the backend
had them by the end of the last frame: with `d3d9.vrAsyncSubmit` a frame late, which nobody watching sees.

## Consequences

- The spectator costs a copy of the cropped eye, a few textured quads and a present each frame; it allocates
  only its swapchain and a state block (a monitor-sized back buffer, about 8 MB at 1920x1080 and 33 MB at
  3840x2160). Turn it off with `d3d9.vrSpectator = False`.
- The 2D HUD shows the panels' pictures as they are made for VR, not the game's flat HUD: the head panel's
  texts are where the game puts them on its screen, the compass bar is FNVVR's own.
- Loading screens can be drawn on the game's loading thread; the spectator is then presented from that thread,
  inside the game's own present.

## Update 2026-12-26: a window on the desktop also without the spectator, closing quits

Feedback from playing (2026-12-25): with the spectator off (`d3d9.vrSpectator = False`, as on a PC without a monitor
switched on) the game had no window at all, so nothing on the taskbar and no way to quit it from the desktop. Decided
by the maintainer (recommendations taken, autonomous round 2026-12-26):

- `d3d9.vrStatusWindow` (default True): when FNVVR hides the game's window and neither the spectator nor the
  emulator's preview window is shown, a small window "Fallout: New Vegas - playing in VR" with the text "Playing in
  VR. Close this window to quit the game." It is on the taskbar, shown without activating and never activated by a
  click (`WS_EX_NOACTIVATE`), so the game keeps the focus. It has a thread of its own that pumps its messages
  (`VrStatusWindow`, `vr_status_window.cpp`; the decision when it is shown and the one-question-at-a-time rule are
  pure, `vr_status_window_rules.cpp`, unit tests in `tests/test_vr_status_window.cpp`).
- Closing this window or the spectator window asks with a Windows message box on the desktop: "Quit Fallout: New
  Vegas? Progress that is not saved will be lost." (default button No). The box runs on a short-lived thread of its
  own, so no game thread waits for it; one question at a time. Yes quits the game as the console's `qqq` does: the
  game's main thread sets the quit byte of the game's `OSGlobals` (`VrGame::MainQuitGame`, from xNVSE's
  `GameOSDepend.h`), and the main loop ends after that frame. No keeps everything as it was; the windows stay open.
- Memory: one thread with a 256 KB stack reservation and a font while the window is shown; the question's thread
  only while the box is open.

## Update 2026-12-28: the small window from the start on, with buttons

Decided by the maintainer (dialogue 2026-12-28):

- With `d3d9.vrSpectator = False` (and no emulator preview) the small window opens as soon as `dxvk.conf` is read and
  the VR backend is there, so it is on the desktop while the game still loads, not only from the first VR frame on. If
  the VR session then cannot start, it goes again: the game plays in its own window.
- It has two buttons. "Start spectator view" opens the spectator window with the normal `d3d9.vrSpectator*` settings and
  hides the small window. "Quit game" asks the same question as closing the window. A yes given while the game still
  loads is carried out as soon as the game can be told.
- Closing a spectator window opened with the button does not ask about quitting: the window and its swapchain are
  released, the small window comes back and the game plays on. It can be opened again. With `d3d9.vrSpectator = True`
  nothing changes: no small window, and closing the spectator window asks whether to quit.
- A spectator window opened with the button is on the taskbar, whose menu closes it: fullscreen it has no title bar.
- The main thread opens and closes the spectator window, before a frame of the main loop begins. Asked for earlier
  (intro movies, the game's start) it waits for the main loop, with the button greyed out. The rules are pure
  (`VrDesktopWindows` in `vr_status_window_rules.cpp`).
- While the small window is possible, the panels stay recorded (`VrPreviewPanels`), so that a spectator window opened
  later also shows panels that are not drawn anew. This keeps references to the textures of shown panels only, no copies.
- Measured (run c130, OpenXR null runtime, 2560x1440, AMD): 36 openings in a row leave no handles behind and memory
  levels off. The first opening takes about 340 MB of the game's 32-bit address space once (about 1.9 GB free before),
  which closing the window does not give back; a second opening takes no more. So with little address space left (large
  texture mods), leave the spectator view closed.
