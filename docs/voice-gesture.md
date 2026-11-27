# Voice gesture

FNVVR has no voice chat. For mods that have one, such as a co-op mod, it offers a gesture to talk:
the right hand at the Pip-Boy on the left forearm, then A.

- `d3d9.vrVoiceGesture = toggle`: each press switches talking on or off.
- `d3d9.vrVoiceGesture = hold`: talking while A is held (push to talk).
- `d3d9.vrVoiceGesture = off` (default): no gesture, A at the Pip-Boy activates as anywhere else.

While the gesture is on, A pressed with the right hand at the Pip-Boy never reaches the game. A press
is decided when it starts: moving the hand away while A is held does not hand the press to the game.

## For mods: the export

`d3d9.dll` exports

```c
int __stdcall FNVVR_VoiceGesture(void);
```

It returns -1 without the gesture (the option is off, or the game runs without VR), 0 while the
player does not want to talk, and 1 while they do. It may be called from any thread, as often as
needed (it reads one value). A mod looks it up with `GetProcAddress(GetModuleHandleA("d3d9.dll"),
"FNVVR_VoiceGesture")`; without FNVVR the lookup fails and the mod works as before. The mod decides
what talking means (open its microphone, show its talking icon, tell the player it switched).

Why an export and not a key the mod already knows: mods typically read their push-to-talk key with
`GetAsyncKeyState`, and only while the game's window is in front. FNVVR cannot press such a key
reliably, and in VR the game's window is often not in front.
