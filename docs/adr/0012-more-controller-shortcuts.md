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

## Consequences

- No new game addresses: the Jump control is pressed through the game's own
  gamepad binding, like every other action.
- A real gamepad (flat play) is unchanged: only the VR controllers' turn stick
  is read.
