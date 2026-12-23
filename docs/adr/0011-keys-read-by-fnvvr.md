# 0011: Recenter and quicksave keys read by FNVVR

- Status: Accepted
- Date: 2026-12-23
- Decided by: the maintainer

## Context

FNVVR recentered the view only once, when the headset was first tracked. A
player who turns their chair or drifts in the room had no way to set it again
short of restarting. Controller tools such as DS4Windows turn buttons or
touchpad swipes into keys, a common way to recenter in VR games.

Test run c110 showed that keys sent to Fallout: New Vegas (SendInput, as such
tools do) do not reach the game under FNVVR, whatever window is in front. The
game's own quicksave key therefore does not work that way either.

## Decision

- FNVVR reads two optional keys itself with GetAsyncKeyState, whatever window is
  in front: `d3d9.vrRecenterKey` and `d3d9.vrQuicksaveKey`. Both are empty by
  default (no key), so nothing changes for players who do not set them.
- The recenter key does what the start does: the current view direction becomes
  ahead and the head's position becomes the centre. A short HUD message
  "Recentered" confirms it.
- The quicksave key does what the quicksave gesture does (the game's own
  quicksave, with the same checks: not in a menu, not dead, not loading); with a
  co-op mod it behaves like the gesture.
- Only the press counts, once; holding the key does nothing more. FNVVR does
  not take the key away from other programs.

## Consequences

- Keys are read even when the game window is not in front, which is what a VR
  player needs, but also means a key typed into another program triggers it.
  That is why there is no default key.
- Key names are a short fixed list (Space, F1 to F12, letters, digits and a few
  others), enough for controller tools.
