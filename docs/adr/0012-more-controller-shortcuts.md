# 0012: More controller shortcuts: right stick up jumps, quick wheel up, button legend, wait menu buttons

- Status: Accepted
- Date: 2026-12-26
- Decided by: the maintainer (feedback from the first co-op evening, 2026-12-25)

## Context

After [ADR 0010](0010-sprint-and-right-stick-sneak.md) the right stick pulled down
sneaks. Playing together showed a few more wishes for the VR controllers: a jump
on the right stick as the counterpart of sneaking, a quick wheel that does not
clash with that sneak, a legend of the controllers' face buttons for players new
to them, and a wait menu that closes and confirms with the buttons near the one
that opened it.

## Decision

### Right stick up jumps (`d3d9.vrStickUpJump`, default `False`)

- Pushing the right stick straight up presses the game's Jump control for a short
  pulse, with the same detector as the sneak shortcut mirrored (deflection 0.65,
  release under 0.35, cone ratio 1.5, one pulse per push).
- The same exceptions as for the sneak shortcut: only in game, not while the
  right stick is taken (quick wheel open) and not while a right-hand loot list
  scrolls. With the physical crouch the push works too, but not while the head
  is down in a crouch.
- B keeps jumping. Off by default, as the maintainer asked: the push changes how
  the quick wheel is reached (below).

### The quick wheel opens with the right stick up

- While pulling the right stick down sneaks (always, unless the physical crouch
  is on), the quick wheel opens with the stick pushed up (from 0.6) instead of
  pulled down. Once open it works as before: it stays open while the stick is
  held any way past 0.3, and the right hand picks a cell.
- With the physical crouch the pull down does not sneak, and the wheel opens
  with it as before.
- With `d3d9.vrStickUpJump = True` and the sneak shortcut, both ways are taken:
  the right stick does not open the wheel. The wheel has no other way to open,
  so it is then effectively off; `d3d9.vrQuickWheel = False` remains the way
  to turn it off on purpose.
- The change is decided every frame, so switching the physical crouch in the
  game's VR settings moves the wheel at once. The log names the way.

### A legend of the face buttons (`d3d9.vrButtonLegend`, default `False`)

- For players new to the VR controllers: the two face buttons of a hand, upper
  one first (left Y above X, right B above A), in the game's own gamepad button
  images tinted in the HUD's colour (the letters in the game's font while the
  images are not loaded), a little above the controller, upright and facing the
  head.
- Shown only while the player looks at that hand: within 20 degrees of the
  view's centre and 1 m of the head, after 0.15 s; hidden 0.4 s after looking
  away. Of two hands the one nearer the view's centre. In game only.
- Off by default and shown only when switched on, as the maintainer asked. Its
  width: `d3d9.vrButtonLegendSize` (default 0.026 m; 0.022 with a wider gap
  between the two buttons was a little too small in the headset, 2026-12-28).
- One small panel (64 x 136 pixels), drawn again only when it moves to the other
  hand. It is the last panel: with a runtime short of layers it is, after the world
  tiles, the first one left out.

### The wait menu closes with Y and confirms with X

- The wait menu (the game's SleepWaitMenu, also for sleeping) opens with Y. While
  it is shown, Y closes it as B does and X waits as A does, so one hand can open,
  set and close it. A and B keep working. No option: the game gives X and Y no
  meaning there.
- Only for that menu: in other menus X and Y keep their own meaning. The Y press
  that opened the menu does not close it again, as presses held across the change
  from game to menu wait for their release (VrActionFilter).

## Consequences

- No new game addresses: the Jump control is pressed through the game's own
  gamepad binding, like every other action.
- A real gamepad (flat play) is unchanged: only the VR controllers' turn stick
  is read.
