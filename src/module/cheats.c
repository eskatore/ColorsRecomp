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
        break;
    default:
        break;
    }
}
