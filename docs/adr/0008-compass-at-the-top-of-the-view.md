# 0008: A compass along the top of the view, in the look of the game's

- Status: Accepted
- Date: 2026-11-22
- Decided by: the maintainer

## Context

In FNVVR the game's compass is only on the back of the right hand (a crop of the HUD's HitPoints group), so
the player has to look at the hand to find a direction or the quest's target. The maintainer wants a compass
at the top edge of the view: marks with the directions N, NE, E, SE, S, SW, W, NW and a marker for the
current quest's target.

Options considered:

- A. Show the game's compass (the crop the hand panel already has) on a panel at the top of the view. Little
  work and every marker of the game (enemies, companions, map markers). But the game turns it with the
  player's heading at game time, a frame or two behind the head, and not at all where the head does not turn
  the player (V.A.T.S., furniture, dialogues).
- B. Draw a compass of FNVVR's own on a panel fixed to the head, from the head's heading when the frame is
  drawn, in the look of the game's compass.

## Decision

B, drawn with the game's own pictures so that it looks and feels like the game's compass
(`vr_compass_layout.cpp`, `vr_compass.cpp`):

- The game's direction strip (`glow_hud_comp_direction_strip.dds`, with its marks and the English labels
  N to NW), tinted in the HUD's colour, about 120 degrees wide as on the game's HUD, fading out towards its
  ends, on a light dark band for contrast against the sky. Its middle is the heading, as on the game's HUD.
- Below it, the game's markers, told apart by shape and colour: the active quest objective's targets as the
  game's filled arrow (`glow_hud_compass_objective_marker.dds`); a target in another place points at the
  door that leads there, as on the game's compass. The marker the player placed on the map as the game's
  hollow arrow (`glow_hud_compass_pc_marker.dds`). Friends in co-op as the game's mark of a person
  (`glow_hud_tick_mark.dds`) in a phosphor green, the colour of their name plates, with their initial; friends come from
  HUD tiles marked as a person's ([docs/hud-world-tiles.md](../hud-world-tiles.md)), so the compass works
  the same without the co-op mod. Markers outside the strip stay at its nearer end, fainter.
- In an interior the cell's own north is used, as on the game's compass.
- The compass on the hand stays.
- **Requirement: a good default** for the strip's size and place (width and top edge shares, distance, the
  band behind it), settled together in guided headset sessions, so that other players start with a compass
  that fits without changing `dxvk.conf`. Guided session h05 (2026-11-22): size and height fitted, the quest
  marker fitted, the markers' gap fitted with the band and was wanted nearer without it (-18). The maintainer
  then set the defaults: no band (with its nearer gap) and a 1.5 times wider strip (0.68 of the field of
  view); to be confirmed in the next session. After playing with it (2026-11-26) the maintainer asked for a
  smaller compass, about 75 to 80 percent: the default width is now 0.53 of the field of view (78 percent of
  0.68). Markers and gaps are drawn in the strip's image, so they shrink by the same factor.
- Lighter look (2026-11-27): in the headset the game's strip looked heavy, beside the player's health bar
  (the game's thin HP meter, below the compass at its right end) even more so. The maintainer chose a strip
  drawn in the look of the HP meter by default: a thin line with a faint glow, tick marks rising from it
  every 5 degrees (taller every 15) and the labels in the line, in the game's font and the HUD's colour. The
  strip is also flatter (0.7 of its height) with smaller markers (0.65); the health bar thins with the strip.
  The game's picture stays an option (`d3d9.vrCompassGameStrip`), as do the strip's height and the markers'
  size (`d3d9.vrCompassStripHeight`, `d3d9.vrCompassMarkerSize`). Confirmed in the headset (h14).
  The health bar is then drawn the same way (line, glow and tick width of the strip, ticks as dense as on
  the game's HP meter), so that both weigh alike; the HP meter picture is an option
  (`d3d9.vrHealthBarGamePicture`).
- Ammunition (2026-11-27): in the same row at the strip's left end, as a counterpart to the health bar, the
  drawn weapon's rounds in the HUD's colour: loaded of the clip's size ("2/6"), a frame with an area per
  round between dividers that reach the frame, the loaded ones from the left filled faintly and the spent ones
  empty (after a sketch of the maintainer; ten areas filled as a share for clips over 30), and the rounds left
  in the inventory. It is narrower than the health bar (0.22 of the strip) and looks different from it. The clip turns yellow when a reload is due
  (a quarter of its size, at least its last round) and red when empty; the rounds left turn yellow below one
  clip and red at none. A second style shows the numbers only (`d3d9.vrAmmoCounterStyle = numbers`); the
  maintainer asked for both, switchable. Shown only while a weapon that takes ammunition is drawn.
- Cartridges (2026-11-29, the maintainer's wish; the default, to be confirmed in the headset): a third style
  draws a row of standing cartridges between the numbers, the loaded ones filled and the spent ones as
  outlines, ten cartridges as tenths for clips over 30 (any rounds left fill one). The frame stays as
  `d3d9.vrAmmoCounterStyle = frame` (`bars`, its earlier name, still works), the numbers as `numbers`.
  Headset session h18 (2026-11-29): the cartridges are readable, the outlines visible, and preferred over the
  frame, so they stay the default. The warning colours changed at the maintainer's wish: a low clip turns red
  instead of yellow when no rounds are left to reload (the rounds left are red), as urgent as an empty one.
- Headset session h14 (2026-11-27, OpenXR): the lighter strip, the health bar's size and its gap to the
  markers, the red pulse at 15 percent and the ammo frame were all confirmed as defaults; the maintainer
  prefers the frame over the numbers. The orange at 40 percent health should be another colour: the warning
  colour is now yellow (E8D848, chosen from a comparison), for health and ammunition alike. The red pulse
  faded the bar to grey, which hardly stood out against the sky; it now beats like a heart instead: the bar
  stays opaque, red most of the time with two quick beats once a second that blend smoothly to anthracite
  (3A3E42) and back, 0.16 s each, 0.08 s apart; no hard switch (the maintainer's wish) (`d3d9.vrHealthBarPulseColour`, `...PulsePeriod`, `...PulseBeat`, `...PulseGap`).
- ECG trace (2026-11-27; the default since headset session h15, the tick marks stay an option): instead of the tick marks the
  health bar's full part can show an ECG trace (flat, P wave, QRS spike, T wave), a beat per quarter of the
  bar, after a sketch the maintainer liked. It runs to the left like a monitor, one beat per 1.4 s, 0.8 of
  that when low and the pulse's period when critical (`d3d9.vrHealthBarEcg`, `...EcgScroll`, `...EcgBeat`,
  `...EcgPeriod`). Running, the image is drawn again up to 32 times a beat. Headset session h15 (OpenXR):
  the look, the running trace (preferred over a still one), yellow at 40 % and the heartbeat at 15 % were all
  good, and the ECG was preferred over the tick marks, so it became the default (`d3d9.vrHealthBarEcg = False`
  brings back the ticks). No measurable frame rate cost in the emulator.
- Distance to markers (2026-11-28, the maintainer's wish): the quest's target and the own map marker show their distance
  small beside the marker ("237m", from a kilometre "1.2km"), on the ground as on the map; friends do not (their name plates
  are there). Beside rather than below, so that the health row keeps its place. Redrawn only when the text changes. Off with
  `d3d9.vrCompassMarkerDistance = False`. To be tried in the headset. The number may overlap a marker right
  beside it (such as a friend's); the maintainer is fine with that (2026-11-28), it only keeps clear of the image's edge.
  Headset session h16 (2026-11-29): too small; its own size `d3d9.vrCompassDistanceSize` (factor, default 1.5
  for now), the default to be chosen from emulator images of 1.25, 1.5 and 2. Headset session h19 (2026-11-29): 1.5
  chosen over 1.25 and 2, so it stays the default.
- Action points (2026-12-26, the maintainer's wish after playing): a row below the health bar, in its look and
  width, with the label "AP" and the player's action points of their full value (the permanent value, with perks
  and worn items), in a pale blue like an old display's (8CB4D2, not neon), beside the health's green and the
  Pip-Boy's amber. The labels of the rows share one width, so that the bars line up. Off with
  `d3d9.vrActionPointsBar = False`, colour `d3d9.vrActionPointsBarColour`.
- Radiation (2026-12-26, same wish): a row "RAD" below the action points with the rads taken of the deadly 1000,
  tick marks at the stages of radiation sickness (200, 400, 600, 800), in a yellow green like the game's RAD meter
  (C8D860). Shown only while there are rads (the maintainer chose this over always). While they rise it flashes
  (dim and bright four times a second, `d3d9.vrRadiationBarFlash` seconds after the last rise), as the flat HUD
  shows a pointer while radiation is taken. `d3d9.vrRadiationBar`, `d3d9.vrRadiationBarColour`.
- Quest text (2026-12-26, the maintainer's wish): the active quest's title and its current objective, in a relatively
  small font in the left column under the ammo counter (first planned above the strip; the maintainer moved it there
  after the first screenshot so that the compass keeps its place, and asked for a slightly smaller font). The objective is the newest one the game shows for the active quest and has not completed (PlayerCharacter
  keeps the active quest and the list of its shown objectives, see `vr_game_addresses.h`). Long texts end in "...".
  `d3d9.vrCompassQuestText`, `d3d9.vrCompassQuestTextSize`.
- Smaller (2026-12-26): with the meters and the quest's text more is on the panel, so the maintainer asked for
  everything on it at about 80 percent of its size. The default width is now 0.42 of the field of view (80 percent
  of 0.53); strip, markers, health, meters, ammunition and texts are drawn in the panel's image, so they all shrink
  by the same factor and keep their proportions.
- After the first screenshot (2026-12-26, the maintainer): the quest's text moved under the ammo counter in a
  slightly smaller font, so that the strip stays where it was; the action points and the radiation share one smaller
  row below the health bar, side by side (each half its width, action points left, radiation right; an empty half
  when there are no rads); the radiation bar is red (E0705A) instead of yellow green.
- After the second screenshot (2026-12-26, the maintainer): the quest's text a bit smaller again, both lines (title
  and objective) in one font, size and colour, and some space between the ammo counter and the text. It stays
  switchable with `d3d9.vrCompassQuestText` (default on).
- Friends' distance (2026-12-26, the maintainer's wish): friends' markers show their distance too, after the
  initial (`d3d9.vrCompassFriendDistance`). All distances a bit smaller: `d3d9.vrCompassDistanceSize` 1.2 instead
  of 1.5 (with the smaller panel about two thirds of their size before).
- Actors (2026-12-26, the maintainer's wish, as on the game's compass): every living actor within 100 m
  (`d3d9.vrCompassActorRange`; the game keeps actors only in the cells loaded around the player, about 117 m each
  way) is a small dot in the markers' row: red (E0705A) when it fights the player (in combat with the player as its
  target or one of its targets), grey otherwise. Companions (the game's teammates) and co-op friends' stand-ins
  (an actor right below a person's tile) are left out; there is no line of sight test. The game's process lists
  (high and middle-high level) are read a few times a second into room kept for at most 40 dots; their bearings
  follow the player each frame. Dots beyond the strip's span are not held at its ends. `d3d9.vrCompassActors`,
  `...ActorDotSize`, `...HostileColour`, `...NeutralColour`.
- Quest target in the world and its level (2026-12-26, the maintainer's wish: the compass did not tell when a
  target is a floor up or down): the compass's arrow, pointing down, stands in the world 2.2 m over the nearest
  target of the active objective (or the door that leads there, as on the compass), always (decided: "always, with
  distance, in the room"), with the distance above it. Panels are drawn over the scene, so a target a floor up or
  down is seen through the floor at its place, in perspective. It has a width of 0.6 m in the world and keeps at
  least 4 degrees in the view far away (2.5 made its distance unreadable in the emulator run c113); it stands at most 50 m from the head (farther targets along the line,
  as much smaller) and is hidden nearer than 3 m. A target more than 3 m higher or lower than the player gets a
  small triangle pointing up or down beside its distance, on the marker and on the compass
  (`d3d9.vrQuestLevelMetres`). `d3d9.vrQuestWorldMarker`, `...Height`, `...Width`, `...MinAngle`,
  `...MinDistance`, `...MaxDistance`, `...HideDistance`. One marker, for the nearest target: an objective with
  several targets shows the others on the compass only.
- Friends' health (2026-12-26, the maintainer's wish: "a small bar at the name plate and the compass"): a person's
  tile may carry the health as a share in trait `user7` (docs/hud-world-tiles.md; FNVVR-Coop-Compat writes it).
  Then a thin bar under the friend's name on the world tile and under their mark on the compass shows it, in the
  player's health bar colours (green, yellow below 50 %, red below 25 %, the same options). Drawn anew in steps
  of 2 %. `d3d9.vrFriendHealth`.
- Wide again (2026-12-26, the maintainer): the 80 percent should not make the panel narrower. The panel is now
  0.56 of the field of view (a little wider than the 0.53 before), its image 1024 pixels wide instead of 768, so
  texts, markers, the friend's figure, bars and rows keep the 80 percent size while the strip spans the full width
  with the same 120 degrees (its ticks further apart). The health bar's and the ammo counter's width shares shrink
  by the same factor (0.24 and 0.165), so there is more room between the ammo counter on the left and health,
  action points and radiation on the right, and the quest's text is cut less. The strip's height and its place stay.
- Friend's mark as a figure (2026-12-26, the maintainer, after a screenshot where the mark, the initial, the distance
  and the health bar sat on top of each other): instead of the game's mark of a person, a small person drawn by FNVVR,
  a round head over shoulders, with the initial small and dark inside the upper body; the health bar thin and as wide
  as the figure right under it; the distance beside it with the same gap as the quest arrow's. The name plates over
  friends show the same figure under the name.
- Larger again (2026-12-28, headset session h31): the maintainer found the panel's width right (0.56 stays) but its
  texts, markers, bars and rows too small. The image is now 896 pixels wide instead of 1024, so everything on it is
  1.14 times as large (about 91 percent of the size before 2026-12-26 instead of 80) at the same total width; the
  health bar's and the ammo counter's width shares grow by the same factor (0.274 and 0.189).
- And once more (2026-12-29, the maintainer's wish after h31): the image is 812 pixels wide, so the elements have the
  size they had before 2026-12-26 (100 percent) again, still at the total width of 0.56; the width shares are 0.302 and
  0.208. Between the ammo counter and the health bar 45 percent of the width stay free.
- Quest marker in the world (2026-12-28, headset session h31): its arrow is drawn at 60 percent of its size; the
  distance keeps its size and stands right above the arrow, the tip stays where it was.
- Friend's mark on the compass (2026-12-28, headset session h31): slimmer (0.62 of its height wide instead of 0.9)
  and without the health bar. The name plate over a friend keeps its health bar and its figure's proportions.
- Not done (2026-11-27): syncing the critical pulse with the game's low-health heartbeat sound. The pulse looks
  right as it is, and the bar is small enough that the missing sync goes unnoticed.
- Size and place follow the field of view the headset reports (the maintainer often plays with a field of
  view reduced in Virtual Desktop): the width is a share of the horizontal field of view, the top edge a share
  of its upper half. `dxvk.conf` overrides them in degrees (`auto` or not set: from the field of view); the dark
  band behind the strip can be switched off and its opacity set. Colours too are `dxvk.conf` options
  (`d3d9.vrCompass*`); on by default.
- Requested and rejected: labels set in `dxvk.conf` (for example German N, NO, O, ...). The game's strip has
  its labels drawn in; the maintainer chose its look over changeable labels (the own strip, now the default,
  keeps the same English labels). Without the strip picture the
  compass draws marks and English labels of its own in the same style.

Where the game keeps the data (the quest targets and the placed marker in PlayerCharacter, the interior's
north in ExtraNorthRotation) is listed in `vr_game_addresses.h`, from the public plugin headers of xNVSE and
JIP LN NVSE.

## Consequences

- The compass turns with the head at once and is right in V.A.T.S., on furniture and in dialogues.
- It shows fewer markers than the game's (no map markers or companions of the player; since 2026-12-26 dots for
  the actors near by).
- The sign of an interior's north rotation is taken from public plugin sources and has to be checked against
  the game's compass in an interior.
- Test: emulator runs that turn the head to known headings, with a quest target, a placed marker and a
  fakefriend; captures compared with the compass on the hand.
