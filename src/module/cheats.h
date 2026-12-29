// Cheats, as bits of colors_cheats. The runtime sets them at any time.

#ifndef COLORS_CHEATS_H
#define COLORS_CHEATS_H

#include <stdint.h>

enum {
    COLORS_CHEAT_BOOST = 1 << 0,
    COLORS_CHEAT_RINGS = 1 << 1,
    COLORS_CHEAT_INVINCIBLE = 1 << 2,
    COLORS_CHEAT_LIVES = 1 << 3,
    COLORS_CHEAT_FREEZE_TIME = 1 << 4,
    COLORS_CHEAT_MOON_JUMP = 1 << 5,
    COLORS_CHEAT_UNLOCK_STAGES = 1 << 6,
    COLORS_CHEAT_SUPER_SONIC = 1 << 7,
    // Not a cheat: the picture is wider than 16:9, and the game knows.
    COLORS_WIDE_PICTURE = 1 << 8,
    // Not a cheat either: the camera of the stages stays closer to Sonic.
    COLORS_CLOSER_CAMERA = 1 << 9,
    // Always on: the cameras follow Sonic at the speed they have at 30 fps.
    COLORS_CAMERA_SPEED = 1 << 10,
};

#endif
