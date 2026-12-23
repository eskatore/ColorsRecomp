// Cheats for SNCE8P. The addresses and effects follow the codes that
// Thomas83Lin published on the WiiRd forum. Those patch instructions, which
// would push the patched functions out of the translated code, so here the
// translated code asks at each address instead (see hooks.txt).

#include "cheats.h"

#include "core/cpu.h"

#if defined(_WIN32)
#define COLORS_CHEATS_EXPORT __declspec(dllexport)
#else
#define COLORS_CHEATS_EXPORT __attribute__((visibility("default")))
#endif

COLORS_CHEATS_EXPORT u32 colors_cheats = 0;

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
    default:
        break;
    }
}
