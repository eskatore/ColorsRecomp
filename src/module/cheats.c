// Cheats for SNCE8P. The addresses and effects follow the codes that
// Thomas83Lin published on the WiiRd forum. Those patch instructions, which
// would push the patched functions out of the translated code, so here the
// translated code asks at each address instead (see hooks.txt).

#include "cheats.h"

#include "core/cpu.h"

#include <math.h>
#include <string.h>

#if defined(_WIN32)
#define COLORS_CHEATS_EXPORT __declspec(dllexport)
#else
#define COLORS_CHEATS_EXPORT __attribute__((visibility("default")))
#endif

COLORS_CHEATS_EXPORT u32 colors_cheats = 0;

static float read_float(CPUState* ctx, u32 address)
{
    const u32 bits = mem_read32(ctx, address);
    float value;
    memcpy(&value, &bits, sizeof(value));
    return value;
}

static void write_float(CPUState* ctx, u32 address, float value)
{
    u32 bits;
    memcpy(&bits, &value, sizeof(bits));
    mem_write32(ctx, address, bits);
}

// The scenery of the area maps ends right outside a 16:9 picture, so a wider one
// shows nothing but black at its sides. Narrows the view until the scenery fills
// the width, and looks down a little further: the lowest stages lie just above the
// bar along the bottom and have to stay there. The game goes by this camera for
// the scenery, the paths and the symbols alike.
static void fill_picture_with_area_map(CPUState* ctx, u32 camera)
{
    // All area maps are seen from this one spot, and nothing else is.
    const float map_angle = 0.479966f;
    const float map_height = 108.651f;
    const float map_pitch = 0.572805f;

    const float angle = (float)ctx->fpr[1];
    const float aspect = (float)ctx->fpr[2];
    if (!(aspect > 1.8f && aspect < 7.0f) || fabsf(angle - map_angle) > 0.0001f)
        return;
    const float cosine = read_float(ctx, camera + 0x14);
    const float sine = read_float(ctx, camera + 0x24);
    const float up = read_float(ctx, camera + 0x1C);
    const float back = read_float(ctx, camera + 0x2C);
    if (fabsf(read_float(ctx, camera + 0x0C)) > 0.01f ||
        fabsf(cosine * up + sine * back + map_height) > 0.01f ||
        fabsf(sine * up - cosine * back) > 0.01f)
        return;

    // A little less than 16:9, where a corner of Planet Wisp is still missing.
    const float zoom = aspect / 1.72f;
    // The bar takes up the lowest 15 percent of the picture.
    const float bar = 0.7f * tanf(angle * 0.5f);
    const float pitch = map_pitch + atanf(bar) - atanf(bar / zoom);
    write_float(ctx, camera + 0x14, cosf(pitch));
    write_float(ctx, camera + 0x18, -sinf(pitch));
    write_float(ctx, camera + 0x1C, -cosf(pitch) * map_height);
    write_float(ctx, camera + 0x24, sinf(pitch));
    write_float(ctx, camera + 0x28, cosf(pitch));
    write_float(ctx, camera + 0x2C, -sinf(pitch) * map_height);
    ctx->fpr[1] = 2.0f * atanf(tanf(angle * 0.5f) / zoom);
}

// The part of its distance that the camera moves in. The places with a wide view
// need it, so the further away the camera is, the less that is. A camera right at
// its target follows a path, and Sonic is somewhere else.
static float camera_approach(float distance)
{
    static const float steps[][2] = {
        {10.0f, 0.0f}, {30.0f, 0.12f}, {40.0f, 0.12f}, {130.0f, 0.08f}, {320.0f, 0.0f}};
    const int count = sizeof(steps) / sizeof(steps[0]);
    if (!(distance > steps[0][0] && distance < steps[count - 1][0]))
        return 0.0f;
    int i = 1;
    while (distance > steps[i][0])
        ++i;
    const float along = (distance - steps[i - 1][0]) / (steps[i][0] - steps[i - 1][0]);
    return steps[i - 1][1] + along * (steps[i][1] - steps[i - 1][1]);
}

// Moves the camera of a stage towards Sonic. That is a movement and not a narrower
// view, so the scenery keeps its size and its perspective, and Sonic stays at the
// same height in the picture. Boosting widens the view by up to 30 degrees, which
// makes him little more than half as large, so half of that has to do.
static void bring_stage_camera_closer(CPUState* ctx, u32 camera, u32 manager)
{
    // The camera looks at a point this far above Sonic.
    const float above_sonic = 10.8f;
    // Cameras with a higher priority belong to the start, the goal and the bosses.
    const u32 last_playing_priority = 3001;
    // This one watches Sonic fall, from where the camera was before.
    const u32 falling_priority = 6001;

    static u32 active_before = 0;
    static float share_before = 0.0f;
    static float share = 0.0f;

    const u32 entry = mem_read32(ctx, manager + 0x4C);
    const u32 active = mem_read32(ctx, entry + 8);
    const u32 priority = mem_read32(ctx, entry + 12);
    if (active != active_before) {
        active_before = active;
        share_before = share;
    }
    if (priority != falling_priority) {
        // The game fades from one camera to the next with this weight.
        const float weight = read_float(ctx, active + 0x54);
        const float wanted = priority <= last_playing_priority ? 1.0f : 0.0f;
        share = weight >= 0.0f && weight < 1.0f
                    ? share_before + weight * (wanted - share_before)
                    : wanted;
    }

    float square = 0.0f;
    for (u32 i = 0; i < 12; i += 4) {
        const float difference =
            read_float(ctx, manager + 0xB8 + i) - read_float(ctx, manager + 0xA0 + i);
        square += difference * difference;
    }
    const float distance = sqrtf(square);
    const float approach = share * camera_approach(distance);
    if (approach > 0.0f) {
        // The manager keeps a copy of the matrix.
        const u32 matrices[] = {camera, manager + 0x50};
        for (int i = 0; i < 2; ++i) {
            const u32 up = matrices[i] + 0x1C;
            const u32 back = matrices[i] + 0x2C;
            write_float(ctx, up, read_float(ctx, up) + approach * above_sonic);
            write_float(ctx, back, read_float(ctx, back) + approach * distance);
        }
    }

    const float boost = read_float(ctx, manager + 0xD4);
    if (boost > 0.0f)
        ctx->fpr[1] -= 0.5f * boost * 0.0174532925f;
}

// In a few places the cameras cover a fixed share of the remaining distance with
// every picture. The game was made for 30 pictures per second. With 60 they would
// catch up twice as fast, and starting to boost would no longer leave them behind.
// This is the share that stays as far behind something moving at a steady speed.
static void keep_camera_speed(CPUState* ctx, int share, float frame_time)
{
    const float pictures = frame_time * 30.0f;
    const float wanted = (float)ctx->fpr[share];
    if (pictures > 0.0f && pictures < 0.99f && wanted > 0.0f && wanted < 1.0f)
        ctx->fpr[share] = wanted / (wanted + (1.0f - wanted) / pictures);
}

void colors_run_cheat(CPUState* ctx, u32 address)
{
    const u32 cheats = colors_cheats;
    switch (address) {
    case 0x80055E5Cu:
        // The gauge is at 8, its size at 20.
        if (cheats & COLORS_CHEAT_BOOST)
            mem_write32(ctx, ctx->gpr[30] + 8, mem_read32(ctx, ctx->gpr[30] + 20));
        break;
    case 0x80055DA4u:
        if (cheats & COLORS_CHEAT_BOOST)
            mem_write32(ctx, ctx->gpr[31] + 8, mem_read32(ctx, ctx->gpr[31] + 20));
        break;
    case 0x80055E90u:
        if (cheats & COLORS_CHEAT_RINGS)
            mem_write32(ctx, ctx->gpr[31] + 8, 9999);
        break;
    case 0x80055DC8u:
        if (cheats & COLORS_CHEAT_RINGS)
            mem_write32(ctx, ctx->gpr[30] + 8, 9999);
        break;
    case 0x8004E24Cu:
        if (cheats & COLORS_CHEAT_INVINCIBLE)
            mem_write8(ctx, ctx->gpr[31] + 19, 2);
        break;
    case 0x8001BE64u:
    case 0x8024CBB4u:
        if (cheats & COLORS_CHEAT_LIVES)
            ctx->gpr[0] += 1;
        break;
    case 0x8001CEA4u:
        // Store the old time again.
        if (cheats & COLORS_CHEAT_FREEZE_TIME)
            ctx->fpr[0] -= ctx->fpr[31];
        break;
    case 0x8004E270u:
        // Bit 0 of this halfword is the jump button of the GameCube controller.
        if ((cheats & COLORS_CHEAT_MOON_JUMP) && (mem_read16(ctx, 0x807C6512u) & 1))
            mem_write32(ctx, ctx->gpr[3] + 16, 0x42D96A3Fu);
        break;
    case 0x8015ED24u:
        if (cheats & COLORS_CHEAT_UNLOCK_STAGES)
            ctx->gpr[4] = 0xFFFFFFFFu;
        break;
    case 0x8027E744u:
        if (cheats & (COLORS_CHEAT_UNLOCK_STAGES | COLORS_CHEAT_SUPER_SONIC))
            mem_write8(ctx, ctx->gpr[31] + 288, 1);
        break;
    case 0x8005DEDCu:
        if (cheats & COLORS_WIDE_PICTURE)
            fill_picture_with_area_map(ctx, ctx->gpr[3]);
        // Called from where the stages place their camera.
        if ((cheats & COLORS_CLOSER_CAMERA) && ctx->lr == 0x8002B830u)
            bring_stage_camera_closer(ctx, ctx->gpr[3], ctx->gpr[30]);
        break;
    // The 3D camera has the time since the last picture in f30.
    case 0x80028048u:
        // It compares the distance Sonic covers per picture with fixed numbers, to
        // tell how fast he is.
        if ((cheats & COLORS_CAMERA_SPEED) && ctx->fpr[1] > 0.0 && ctx->fpr[1] < 1.0 / 30.0)
            ctx->fpr[1] = 1.0f / 30.0f;
        break;
    case 0x80028298u:
    case 0x80028644u:
    case 0x800286C0u:
        if (cheats & COLORS_CAMERA_SPEED)
            keep_camera_speed(ctx, 28, (float)ctx->fpr[30]);
        break;
    case 0x80028774u:
    case 0x8002885Cu:
    case 0x800288C4u:
        if (cheats & COLORS_CAMERA_SPEED)
            keep_camera_speed(ctx, 4, (float)ctx->fpr[30]);
        break;
    case 0x800280D8u:
    case 0x80028100u:
        if (cheats & COLORS_CAMERA_SPEED)
            keep_camera_speed(ctx, 1, (float)ctx->fpr[30]);
        break;
    case 0x80046040u:
        if (cheats & COLORS_CAMERA_SPEED)
            keep_camera_speed(ctx, 1, read_float(ctx, ctx->gpr[30]));
        break;
    default:
        break;
    }
}
