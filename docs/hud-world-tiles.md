# HUD tiles anchored in the world

How another mod gets a text tile of the HUD shown at a place in the world in VR, such as a name above a
character. FNVVR draws such a tile in each eye at its place; without FNVVR the game ignores the extra values,
so the mod keeps working unchanged in the flat game. Decision: [ADR 0003](adr/0003-coop-markers-in-vr.md).

## For the other mod

Put a text tile directly into `HUDMainMenu` (as usual, for example with JIP LN NVSE's `InjectUIXML`) and set
these traits, which the game itself does not use:

| Trait | Value |
|---|---|
| `user5` | `1` while the tile should be shown at its place, `0` otherwise |
| `user2`, `user3`, `user4` | the anchor's position in the game world (X east, Y north, Z up, game units) |
| `user6` | optional: `1` marks the tile as a person's, such as a friend's name; FNVVR's compass then shows a mark for it |
| `user7` | optional, on a person's tile: their health as a share from `0` to `1`; negative or not set: not known |

Text and colour come from the tile as on the flat screen: its `string` (lines broken at CR or LF), and
`systemcolor` (non-zero: the HUD's colour) or `red`, `green` and `blue`.

Set the text and the anchor also while the anchor is off the flat screen: in VR the head may look elsewhere
than the flat camera. Keep the flat traits (`visible`, `x`, `y`, `user0`, ...) as they are for the flat game;
FNVVR hides every tile with `user5` set from all its interface passes, whatever `visible` says.

Example in a script (for a tile `HUDMainMenu/MyMark`):

```
SetUIFloat "HUDMainMenu/MyMark/user2" fX
SetUIFloat "HUDMainMenu/MyMark/user3" fY
SetUIFloat "HUDMainMenu/MyMark/user4" fZ
SetUIFloat "HUDMainMenu/MyMark/user5" 1
```

## What FNVVR does

- Reads the HUD's top-level tiles once per frame on the game's main thread; up to 9 anchored tiles are shown.
- Draws each tile's text with the game's font on its own panel at the anchor, facing the head
  (`d3d9.vrWorldTile*` in `dxvk.conf`). The panel has a fixed size in the world, so it grows and shrinks with
  the person it stands over; beyond 50 m it is not shown. It stands at its anchor, so it moves with the person when the head moves. The panels have no depth test: like the flat HUD, a tile shows through walls.
- A person's tile (`user6` = 1) is drawn in the friends' colour (`d3d9.vrFriendColour`, the green of an old
  phosphor screen, the same as their mark on the compass); in a colour of its own (a downed friend's red) it is
  drawn in `d3d9.vrFriendAlertColour`, a red like the Pip-Boy's lamps. The image stands on the anchor: text and
  mark are above it. A last line that is only `v` (the flat screen's pointer under a name) is
  replaced by the friend's mark of the compass (a small person with the initial of the first line).
- A person's health (`user7` from 0 to 1) is a thin bar under the name and under their mark on the compass, in the
  colours of the player's health bar: green, yellow below half (`d3d9.vrHealthBarLow`), red below a quarter
  (`d3d9.vrHealthBarCritical`); a faint track shows the rest. Without `user7`, or with a negative value, there is no
  bar (`d3d9.vrFriendHealth = False` hides it always).
- Shows them while the HUD is shown in the world; hides them in menus.

Screen-fixed tiles of other mods (a chat line, a progress text) can be kept on the HUD panel in front of the
head and off the hand panels with `d3d9.vrHudHeadTiles` (a list of name prefixes).

## Users

- [FNVVR-Coop-Compat](https://github.com/joschi127/FNVVR-Coop-Compat) sets the traits on New Vegas True
  Co-op's name plates (`NVCoopMark0..3`, marked as a person's) and chat above heads (`NVCoopAbove0..4`), see its
  [behaviour.md](https://github.com/joschi127/FNVVR-Coop-Compat/blob/vr-compat/docs/behaviour.md).

## Screen-fixed lines standing in the room

Some mods put lines of text in a corner of the HUD, such as New Vegas True Co-op's lines of what other players say
in conversations (`NVCoopTalk0..3`) and its chat (`NVCoopChat`). On the HUD panel in front of the head they are small
and follow the head. With `d3d9.vrHudStandTiles = NVCoopTalk,NVCoopChat` FNVVR hides them from the flat HUD and draws
their lines larger on a panel of their own, in the tiles' colour, on a dark area (`d3d9.vrHudStandOpacity`):

- A tile named like an entry, or an entry and a number, is a line; its text, or the text of its first child that has
  one (a rect holding a text), is shown while it is visible and not transparent. Other tiles whose names start with an
  entry (`NVCoopTalkEdge0x1`, `NVCoopTalkBar0`) are the lines' decoration and only hidden.
- The lines are in the order of the list, then from the top of the screen down; long lines wrap, the newest eight are kept.
- The panel appears in the middle of the view, `d3d9.vrHudStandBelow` degrees below it and `d3d9.vrHudStandDistance`
  metres away, when the first line appears, and then stands still in the room the headset tracks, so that the head can
  turn to read it; walking and turning with the stick take it along. It comes back to the middle of the view once all
  lines were gone. (Bringing it back when a line changed after turning far away was dropped after headset session h16:
  not needed, since it comes along anyway.)
- Nothing changes for the other mod: it keeps drawing its tiles as on the flat screen.
