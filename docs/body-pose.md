# Body pose export

FNVVR does nothing with it. For mods that show the player to others, such as a co-op mod, `d3d9.dll`
exports where the player's head and hands are, so that the character the others see can point,
aim and look the way the player does in the headset.

## For mods: the export

```c
struct FNVVR_BodyPose {
    uint32_t size;       /* set by the caller: sizeof(struct FNVVR_BodyPose) */
    uint32_t frame;      /* changes whenever FNVVR writes the pose (at least once per frame) */
    uint32_t valid;      /* bit 0 head, bit 1 left hand, bit 2 right hand, bit 3 body */
    float    head[9];    /* position, look direction, up */
    float    hands[2][9];/* left, right: grip position, pointing direction, up */
    float    bodyHeading;/* the body's heading without the head's yaw (bit 3) */
};

int __stdcall FNVVR_BodyPose(struct FNVVR_BodyPose* pose);
```

Positions are in the game world, in game units; directions are unit vectors in the game world
(x east, y north, z up). The hands' directions are where the controllers point, their positions
where they are held. The function returns 1 with at least one valid part, 0 without one (not in
VR, not tracked, in a menu, a loading screen or a scene that moves the view, such as sitting), and
-1 when `size` is smaller than the first version's structure (without `bodyHeading`). The structure
only grows at its end; FNVVR fills what the caller's `size` holds.

`bodyHeading` (radians, as the game's heading) is where the player's body faces. FNVVR turns the
player's heading in the game with the head (the player walks and aims where they look), so the game's
heading is the body heading plus the head's yaw. To show a turned head on a still body, place the
body along `bodyHeading` and turn only the head.

FNVVR writes the pose on the game's main thread, while it draws a frame; a frame it does not draw in the game
(a loading screen, a menu, the headset taken off) leaves no valid part. It
may be read from any thread, as often as needed (it copies under a lock). Read on the main thread
at the start of the next frame, it matches the player's position of that frame.

A mod looks it up with `GetProcAddress(GetModuleHandleA("d3d9.dll"), "FNVVR_BodyPose")`; without
FNVVR (or with an older FNVVR) the lookup fails and the mod works as before.
