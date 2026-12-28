# ADR 0010: VR sprinting on left stick click and right-stick-down sneak shortcut

- **Status:** Accepted
- **Date:** 2026-12-21

## Context

Vanilla *Fallout: New Vegas* has no sprinting and maps sneaking to left stick click (L3) on an Xbox gamepad. In VR and modern controller layouts, L3 is the standard sprint input, while the right stick's vertical axis is unused during normal gameplay (only horizontal turning is used, except when scrolling a right-hand loot list or in menus/minigames).

External sprint mods (such as Just Vanilla Sprint / JAM) require xNVSE plugins, ESPs installed on every co-op machine, and modify `SpeedMult` or first-person weapon animations/FOV, which can clash with VR hand rendering or bake modified speed values into saves.

## Decision

Implement lightweight sprinting and a right-stick-down sneak shortcut directly in FNVVR:

1. **Right-stick-down sneak shortcut (always active when free):**
   Pulling the right stick straight down (`turn.y <= -0.65`, cone ratio `|y| >= 1.5 * |x|`, release hysteresis `turn.y >= -0.35`) pulses the game's Sneak control. It is suppressed while physical crouching is enabled, while the right stick is taken by another feature, or while a right-hand loot list is shown.
2. **Sprinting on left stick click (L3, on by default, configurable in `dxvk.conf`):**
   - `d3d9.vrSprint` (`True` by default): when enabled, L3 sprints instead of sneaking. When `False`, L3 sneaks as before.
   - `d3d9.vrSprintHold` (`False` by default): toggle mode by default (press L3 while pushing forward, or up to 0.3 s before; stops on stick release, 0 AP, sneaking, or a second L3 press), or hold mode when `True`.
   - `d3d9.vrSprintSpeed` (`1.75` by default since 2026-12-26, before `1.45`; clamped 1.0–3.0): scales the player's forward horizontal displacement inside the existing `MobileObject::Move` hook (`VrRoomscale::movePlayer`) before roomscale displacement is added. Vertical movement (`z`) is untouched, and `SpeedMult` is never modified, so saves cannot be corrupted.
   - `d3d9.vrSprintApPerSecond` (`10` by default since 2026-12-29, before `4` and first `12`; `0` disables AP drain; the game regenerates about 7 AP per second meanwhile, so `4` cost nothing visible and `10` costs about 3 per second on balance) and `d3d9.vrSprintMinAp` (`10` by default): drains action points via `PlayerCharacter::DamageActionPoints` (skipped in god mode).
   - Starting a sprint while button-sneaking automatically pulses Sneak to stand up; physical crouching blocks sprinting without pulsing Sneak.
   - Sprinting is refused while dead, sitting, knocked out, overencumbered, swimming, or when movement controls are disabled.

## Consequences

- No new game addresses or hooks are required; all game checks and hooks already existed in `vr_game_addresses.h` and `VrRoomscale`.
- Savegames stay clean even if the player saves or crashes mid-sprint.
- The same pull opened the quick wheel (right stick down from -0.6), so both happened together. Headset session h30 (2026-12-25) found this; `d3d9.vrQuickWheel = False` turns the quick wheel off so the pull only sneaks. Since [ADR 0012](0012-more-controller-shortcuts.md) the wheel opens with the right stick pushed up while the pull down sneaks.
- Compatible with New Vegas True Co-op without protocol changes or ESP requirements on both PCs. The other machines' copy of the player catches up by raising its speed, but the original co-op mod stops at 135 %, below the default sprint speed (145 %, now 175 %): there the copy falls behind during a sprint and catches up afterwards (with `d3d9.vrSprintApPerSecond = 0` the gap can keep growing). FNVVR-Coop-Compat raises that limit (150 %, since 2026-12-26 180 %) so the copy keeps up (not yet tested with two players).
- Memory footprint is a few dozen bytes of per-session state with no heap buffers.
