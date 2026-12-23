// ColorsRecomp: fast paths for the translated game code.
//
// generated.h includes this header (DOLRECOMP_HOST_HEADER) before any chunk is
// compiled. It does two things:
//
//   1. Chunks jump straight to each other. Without it every guest branch
//      returns through the batching dispatcher and the module's chunk lookup,
//      which cost more than the translated instructions themselves.
//   2. The floating-point and paired-single helpers get inline versions of
//      their common case. Every input the shortcut does not cover (NaN,
//      denormals, misaligned addresses, quantized formats, ...) calls the
//      original helper, so the numeric results stay bit-identical.
//
// The shortcuts do not maintain the FPSCR result-class bits (FPRF, FI, FR).
// Dolphin's JIT leaves them out by default too, and this game runs on it.

#ifndef COLORS_FAST_CPU_H
#define COLORS_FAST_CPU_H

#include "core/cpu.h"

#include <string.h>

// ---------------------------------------------------------------------------
// Cheats
// ---------------------------------------------------------------------------

extern u32 colors_cheats;
void colors_run_cheat(CPUState* ctx, u32 address) __attribute__((cold));

#define DOLRECOMP_HOOK(ctx, address)                                           \
    do {                                                                       \
        if (__builtin_expect(colors_cheats != 0, 0))                           \
            colors_run_cheat((ctx), (address));                                \
    } while (0)

// ---------------------------------------------------------------------------
// Direct chunk-to-chunk jumps
// ---------------------------------------------------------------------------

// Guest cycles one dispatch may run before control returns to the chassis, which
// then handles interrupts and timers. About 0.35 microseconds of Wii time.
#define COLORS_BATCH_CYCLES_LIMIT 256

// Host code that needs the batch to end early (see batch_dispatch.c) charges
// this much on top. The jump condition below then fails without a second test.
#define COLORS_SLOW_PENALTY ((s64)1 << 40)

// The CRI file functions that cpk_hle.c replaces, and the return address of the
// kernel idle loop. Both must be seen by the dispatcher, so chunks containing
// them are only ever entered through it and never branch within themselves.
#ifdef COLORS_CPK_HLE
#define COLORS_HLE_FIRST 0x80545BD4u
#define COLORS_HLE_LAST 0x805546D4u
#else
#define COLORS_HLE_FIRST 0xFFFFFFFFu
#define COLORS_HLE_LAST 0u
#endif
#define COLORS_IDLE_RETURN 0x803EBF50u
#define COLORS_CHUNK_BYTES 0x4000u

#define COLORS_CHUNK_CONTAINS(start, first, last) \
    ((start) <= (last) && (start) + COLORS_CHUNK_BYTES > (first))
#define COLORS_EXACT_CHUNK(start)                                      \
    (COLORS_CHUNK_CONTAINS(start, COLORS_HLE_FIRST, COLORS_HLE_LAST) || \
     COLORS_CHUNK_CONTAINS(start, COLORS_IDLE_RETURN, COLORS_IDLE_RETURN))

#define COLORS_LIKELY(x) __builtin_expect(!!(x), 1)
#define COLORS_UNLIKELY(x) __builtin_expect(!!(x), 0)
#define COLORS_BUDGET_LEFT(ctx) COLORS_LIKELY((ctx)->downcount > -(s64)COLORS_BATCH_CYCLES_LIMIT)

#ifndef COLORS_SINGLE_BLOCK
#define DOLRECOMP_STAY(ctx, chunk) (!COLORS_EXACT_CHUNK(chunk) && COLORS_BUDGET_LEFT(ctx))
#endif

// Guaranteed tail calls keep the host stack flat however long a batch gets, and
// preserve_none spares each chunk from saving registers its caller never uses.
#if defined(__clang__) && defined(__has_attribute) && !defined(COLORS_SINGLE_BLOCK)
#if __has_attribute(musttail) && __has_attribute(preserve_none)
#define COLORS_DIRECT_JUMPS 1
#endif
#endif

#ifdef COLORS_DIRECT_JUMPS
#define DOLRECOMP_CHUNK __attribute__((preserve_none))
typedef DOLRECOMP_CHUNK void (*ColorsChunk)(CPUState* ctx);
extern const ColorsChunk g_colors_chunks[];

#define DOLRECOMP_NEXT(ctx)                                                                \
    do {                                                                                   \
        const u32 next_ = ((ctx)->pc - DOLRECOMP_REGULAR_BASE) / DOLRECOMP_REGULAR_STRIDE; \
        if (COLORS_BUDGET_LEFT(ctx) && next_ < DOLRECOMP_REGULAR_COUNT)                         \
            __attribute__((musttail)) return g_colors_chunks[next_](ctx);                  \
        return;                                                                            \
    } while (0)
#endif

// ---------------------------------------------------------------------------
// Floating point
// ---------------------------------------------------------------------------

static inline bool colors_fp_available(CPUState* cpu, u32 cia) {
    if (COLORS_LIKELY(cpu->msr & PPC_MSR_FP))
        return true;
    return ppc_fp_available(cpu, cia);
}

// The multiplier of single-precision products loses its low 28 bits on real
// hardware. A value that has none of them set is unaffected.
static inline bool colors_fits_multiplier(f64 value) {
    return COLORS_LIKELY((f64_bits(value) & 0x0FFFFFFFull) == 0);
}

// Exactly between two singles: the fused result needs the helper's tie fix.
static inline bool colors_is_tie(f64 value) {
    return COLORS_UNLIKELY((f64_bits(value) & 0x1FFFFFFFull) == 0x10000000ull);
}

static inline bool colors_is_nan(f64 value) {
    return COLORS_UNLIKELY(value != value);
}

static inline void colors_set_single(CPUState* cpu, u8 d, f64 value) {
    const f64 rounded = (f64)(f32)value;
    cpu->fpr[d] = rounded;
    cpu->ps1[d] = rounded;
}

static inline void colors_fadds(CPUState* cpu, u8 d, u8 a, u8 b) {
    const f64 r = cpu->fpr[a] + cpu->fpr[b];
    if (colors_is_nan(r)) {
        ppc_fadds(cpu, d, a, b);
        return;
    }
    colors_set_single(cpu, d, r);
}

static inline void colors_fsubs(CPUState* cpu, u8 d, u8 a, u8 b) {
    const f64 r = cpu->fpr[a] - cpu->fpr[b];
    if (colors_is_nan(r)) {
        ppc_fsubs(cpu, d, a, b);
        return;
    }
    colors_set_single(cpu, d, r);
}

static inline void colors_fmuls(CPUState* cpu, u8 d, u8 a, u8 c) {
    const f64 multiplier = cpu->fpr[c];
    const f64 r = cpu->fpr[a] * multiplier;
    if (!colors_fits_multiplier(multiplier) || colors_is_nan(r)) {
        ppc_fmuls(cpu, d, a, c);
        return;
    }
    colors_set_single(cpu, d, r);
}

static inline void colors_fdivs(CPUState* cpu, u8 d, u8 a, u8 b) {
    const f64 divisor = cpu->fpr[b];
    const f64 r = cpu->fpr[a] / divisor;
    if (COLORS_UNLIKELY(divisor == 0.0) || colors_is_nan(r)) {
        ppc_fdivs(cpu, d, a, b);
        return;
    }
    colors_set_single(cpu, d, r);
}

static inline void colors_fadd(CPUState* cpu, u8 d, u8 a, u8 b) {
    const f64 r = cpu->fpr[a] + cpu->fpr[b];
    if (colors_is_nan(r)) {
        ppc_fadd(cpu, d, a, b);
        return;
    }
    cpu->fpr[d] = r;
}

static inline void colors_fsub(CPUState* cpu, u8 d, u8 a, u8 b) {
    const f64 r = cpu->fpr[a] - cpu->fpr[b];
    if (colors_is_nan(r)) {
        ppc_fsub(cpu, d, a, b);
        return;
    }
    cpu->fpr[d] = r;
}

static inline void colors_fmul(CPUState* cpu, u8 d, u8 a, u8 c) {
    const f64 r = cpu->fpr[a] * cpu->fpr[c];
    if (colors_is_nan(r)) {
        ppc_fmul(cpu, d, a, c);
        return;
    }
    cpu->fpr[d] = r;
}

static inline void colors_fdiv(CPUState* cpu, u8 d, u8 a, u8 b) {
    const f64 divisor = cpu->fpr[b];
    const f64 r = cpu->fpr[a] / divisor;
    if (COLORS_UNLIKELY(divisor == 0.0) || colors_is_nan(r)) {
        ppc_fdiv(cpu, d, a, b);
        return;
    }
    cpu->fpr[d] = r;
}

static inline void colors_fmadd_op(CPUState* cpu, u8 d, u8 a, u8 c, u8 b, bool single,
                                   bool subtract, bool negative) {
    const f64 multiplier = cpu->fpr[c];
    const f64 addend = subtract ? -cpu->fpr[b] : cpu->fpr[b];
    const f64 r = __builtin_fma(cpu->fpr[a], multiplier, addend);
    if (colors_is_nan(r) ||
        (single && (!colors_fits_multiplier(multiplier) || colors_is_tie(r)))) {
        ppc_fmadd_op(cpu, d, a, c, b, single, subtract, negative);
        return;
    }
    if (single) {
        const f32 rounded = (f32)r;
        colors_set_single(cpu, d, (f64)(negative ? -rounded : rounded));
    } else {
        cpu->fpr[d] = negative ? -r : r;
    }
}

static inline void colors_frsp(CPUState* cpu, u8 d, u8 b) {
    const f64 value = cpu->fpr[b];
    if (colors_is_nan(value)) {
        ppc_frsp(cpu, d, b);
        return;
    }
    colors_set_single(cpu, d, value);
}

static inline void colors_fctiw_op(CPUState* cpu, u8 d, u8 b, bool toward_zero) {
    const f64 value = cpu->fpr[b];
    if (!toward_zero || !(value > -2147483648.0 && value < 2147483647.0)) {
        ppc_fctiw_op(cpu, d, b, toward_zero);
        return;
    }
    const u32 result = (u32)(s32)value;
    const u64 negative_zero = (result == 0 && (f64_bits(value) >> 63)) ? 0x100000000ull : 0ull;
    cpu->fpr[d] = f64_value(0xFFF8000000000000ull | result | negative_zero);
}

static inline void colors_fcmp(CPUState* cpu, u8 crfd, f64 a, f64 b, bool ordered) {
    if (COLORS_UNLIKELY(__builtin_isunordered(a, b))) {
        ppc_fcmp(cpu, crfd, a, b, ordered);
        return;
    }
    const u32 compare = a < b ? 0x8u : (a > b ? 0x4u : 0x2u);
    const u32 shift = 4u * (7u - crfd);
    cpu->cr = (cpu->cr & ~(0xFu << shift)) | (compare << shift);
}

// ---------------------------------------------------------------------------
// Paired singles
// ---------------------------------------------------------------------------

static inline void colors_set_pair(CPUState* cpu, u8 d, f64 ps0, f64 ps1) {
    cpu->fpr[d] = (f64)(f32)ps0;
    cpu->ps1[d] = (f64)(f32)ps1;
}

static inline void colors_ps_add_op(CPUState* cpu, u8 d, u8 a, u8 b) {
    const f64 r0 = cpu->fpr[a] + cpu->fpr[b];
    const f64 r1 = cpu->ps1[a] + cpu->ps1[b];
    if (COLORS_UNLIKELY(__builtin_isunordered(r0, r1))) {
        ppc_ps_add_op(cpu, d, a, b);
        return;
    }
    colors_set_pair(cpu, d, r0, r1);
}

static inline void colors_ps_sub_op(CPUState* cpu, u8 d, u8 a, u8 b) {
    const f64 r0 = cpu->fpr[a] - cpu->fpr[b];
    const f64 r1 = cpu->ps1[a] - cpu->ps1[b];
    if (COLORS_UNLIKELY(__builtin_isunordered(r0, r1))) {
        ppc_ps_sub_op(cpu, d, a, b);
        return;
    }
    colors_set_pair(cpu, d, r0, r1);
}

// Both lanes times c0 and c1. False when the original helper has to do it.
static inline bool colors_ps_multiply(CPUState* cpu, u8 d, u8 a, f64 c0, f64 c1) {
    const f64 r0 = cpu->fpr[a] * c0;
    const f64 r1 = cpu->ps1[a] * c1;
    if (!colors_fits_multiplier(c0) || !colors_fits_multiplier(c1) ||
        COLORS_UNLIKELY(__builtin_isunordered(r0, r1)))
        return false;
    colors_set_pair(cpu, d, r0, r1);
    return true;
}

static inline void colors_ps_mul_op(CPUState* cpu, u8 d, u8 a, u8 c) {
    if (!colors_ps_multiply(cpu, d, a, cpu->fpr[c], cpu->ps1[c]))
        ppc_ps_mul_op(cpu, d, a, c);
}

static inline void colors_ps_muls0(CPUState* cpu, u8 d, u8 a, u8 c) {
    if (!colors_ps_multiply(cpu, d, a, cpu->fpr[c], cpu->fpr[c]))
        ppc_ps_muls0(cpu, d, a, c);
}

static inline void colors_ps_muls1(CPUState* cpu, u8 d, u8 a, u8 c) {
    if (!colors_ps_multiply(cpu, d, a, cpu->ps1[c], cpu->ps1[c]))
        ppc_ps_muls1(cpu, d, a, c);
}

static inline bool colors_ps_fused(CPUState* cpu, u8 d, u8 a, f64 c0, f64 c1, u8 b,
                                   bool subtract, bool negative) {
    const f64 b0 = subtract ? -cpu->fpr[b] : cpu->fpr[b];
    const f64 b1 = subtract ? -cpu->ps1[b] : cpu->ps1[b];
    const f64 r0 = __builtin_fma(cpu->fpr[a], c0, b0);
    const f64 r1 = __builtin_fma(cpu->ps1[a], c1, b1);
    if (!colors_fits_multiplier(c0) || !colors_fits_multiplier(c1) || colors_is_tie(r0) ||
        colors_is_tie(r1) || COLORS_UNLIKELY(__builtin_isunordered(r0, r1)))
        return false;
    const f32 s0 = (f32)r0;
    const f32 s1 = (f32)r1;
    cpu->fpr[d] = (f64)(negative ? -s0 : s0);
    cpu->ps1[d] = (f64)(negative ? -s1 : s1);
    return true;
}

static inline void colors_ps_madd_op(CPUState* cpu, u8 d, u8 a, u8 c, u8 b, bool subtract,
                                     bool negative) {
    if (!colors_ps_fused(cpu, d, a, cpu->fpr[c], cpu->ps1[c], b, subtract, negative))
        ppc_ps_madd_op(cpu, d, a, c, b, subtract, negative);
}

static inline void colors_ps_madds0(CPUState* cpu, u8 d, u8 a, u8 c, u8 b) {
    if (!colors_ps_fused(cpu, d, a, cpu->fpr[c], cpu->fpr[c], b, false, false))
        ppc_ps_madds0(cpu, d, a, c, b);
}

static inline void colors_ps_madds1(CPUState* cpu, u8 d, u8 a, u8 c, u8 b) {
    if (!colors_ps_fused(cpu, d, a, cpu->ps1[c], cpu->ps1[c], b, false, false))
        ppc_ps_madds1(cpu, d, a, c, b);
}

static inline void colors_ps_sum0(CPUState* cpu, u8 d, u8 a, u8 c, u8 b) {
    const f64 r0 = cpu->fpr[a] + cpu->ps1[b];
    const f64 r1 = cpu->ps1[c];
    if (COLORS_UNLIKELY(__builtin_isunordered(r0, r1))) {
        ppc_ps_sum0(cpu, d, a, c, b);
        return;
    }
    colors_set_pair(cpu, d, r0, r1);
}

static inline void colors_ps_sum1(CPUState* cpu, u8 d, u8 a, u8 c, u8 b) {
    const f64 r0 = cpu->fpr[c];
    const f64 r1 = cpu->fpr[a] + cpu->ps1[b];
    if (COLORS_UNLIKELY(__builtin_isunordered(r0, r1))) {
        ppc_ps_sum1(cpu, d, a, c, b);
        return;
    }
    colors_set_pair(cpu, d, r0, r1);
}

// ---------------------------------------------------------------------------
// Floating-point loads and stores
// ---------------------------------------------------------------------------

// Left to the compiler: forcing these inline made the module a quarter larger
// and cost 8% more processor time in act 1.
#define COLORS_INLINE inline

// Zero and normal numbers convert exactly with a plain cast. Denormals must not
// go through it: the host flushes them to zero while the guest runs in non-IEEE
// mode, and signalling NaNs would come out quiet.
static COLORS_INLINE f64 colors_single_to_double(u32 bits) {
    const u32 exponent = (bits >> 23) & 0xFFu;
    if (COLORS_LIKELY(exponent - 1u < 254u || (bits << 1) == 0)) {
        f32 value;
        memcpy(&value, &bits, sizeof(value));
        return (f64)value;
    }
    return f64_value(convert_to_double(bits));
}

static COLORS_INLINE bool colors_lfs_op(CPUState* cpu, u8 d, u32 ea, u32 cia) {
    if (COLORS_UNLIKELY(ea & 3u))
        return ppc_lfs_op(cpu, d, ea, cia);
    const f64 value = colors_single_to_double(mem_read32(cpu, ea));
    cpu->fpr[d] = value;
    cpu->ps1[d] = value;
    return true;
}

static COLORS_INLINE bool colors_lfd_op(CPUState* cpu, u8 d, u32 ea, u32 cia) {
    if (COLORS_UNLIKELY(ea & 3u))
        return ppc_lfd_op(cpu, d, ea, cia);
    cpu->fpr[d] = f64_value(mem_read64(cpu, ea));
    return true;
}

static COLORS_INLINE bool colors_stfs_op(CPUState* cpu, u8 s, u32 ea, u32 cia) {
    if (COLORS_UNLIKELY(ea & 3u))
        return ppc_stfs_op(cpu, s, ea, cia);
    mem_write32(cpu, ea, convert_to_single(f64_bits(cpu->fpr[s])));
    return true;
}

static COLORS_INLINE bool colors_stfd_op(CPUState* cpu, u8 s, u32 ea, u32 cia) {
    if (COLORS_UNLIKELY(ea & 3u))
        return ppc_stfd_op(cpu, s, ea, cia);
    mem_write64(cpu, ea, f64_bits(cpu->fpr[s]));
    return true;
}

// Format 0 (plain floats) covers matrices and vertices; packed integer formats
// go to the helper.
static COLORS_INLINE bool colors_psq_load(CPUState* cpu, u8 d, u32 ea, bool w, u8 gqr, bool indexed,
                                   u32 cia) {
    if (COLORS_UNLIKELY((cpu->gqr[gqr & 7u] & 0x00070000u) != 0 ||
                        (!indexed && !(cpu->hid2 & PPC_HID2_LSQE))))
        return ppc_psq_load(cpu, d, ea, w, gqr, indexed, cia);
    const f64 ps0 = colors_single_to_double(mem_read32(cpu, ea));
    const f64 ps1 = w ? 1.0 : colors_single_to_double(mem_read32(cpu, ea + 4u));
    cpu->fpr[d] = ps0;
    cpu->ps1[d] = ps1;
    return true;
}

static COLORS_INLINE bool colors_psq_store(CPUState* cpu, u8 s, u32 ea, bool w, u8 gqr, bool indexed,
                                    u32 cia) {
    if (COLORS_UNLIKELY((cpu->gqr[gqr & 7u] & 7u) != 0 ||
                        (!indexed && !(cpu->hid2 & PPC_HID2_LSQE))))
        return ppc_psq_store(cpu, s, ea, w, gqr, indexed, cia);
    mem_write32(cpu, ea, convert_to_single_ftz(f64_bits(cpu->fpr[s])));
    if (!w)
        mem_write32(cpu, ea + 4u, convert_to_single_ftz(f64_bits(cpu->ps1[s])));
    return true;
}

// Generated code calls the helpers by their runtime names.
#define ppc_fp_available colors_fp_available
#define ppc_fadds colors_fadds
#define ppc_fsubs colors_fsubs
#define ppc_fmuls colors_fmuls
#define ppc_fdivs colors_fdivs
#define ppc_fadd colors_fadd
#define ppc_fsub colors_fsub
#define ppc_fmul colors_fmul
#define ppc_fdiv colors_fdiv
#define ppc_fmadd_op colors_fmadd_op
#define ppc_frsp colors_frsp
#define ppc_fctiw_op colors_fctiw_op
#define ppc_fcmp colors_fcmp
#define ppc_ps_add_op colors_ps_add_op
#define ppc_ps_sub_op colors_ps_sub_op
#define ppc_ps_mul_op colors_ps_mul_op
#define ppc_ps_muls0 colors_ps_muls0
#define ppc_ps_muls1 colors_ps_muls1
#define ppc_ps_madd_op colors_ps_madd_op
#define ppc_ps_madds0 colors_ps_madds0
#define ppc_ps_madds1 colors_ps_madds1
#define ppc_ps_sum0 colors_ps_sum0
#define ppc_ps_sum1 colors_ps_sum1
#define ppc_lfs_op colors_lfs_op
#define ppc_lfd_op colors_lfd_op
#define ppc_stfs_op colors_stfs_op
#define ppc_stfd_op colors_stfd_op
#define ppc_psq_load colors_psq_load
#define ppc_psq_store colors_psq_store

#endif  // COLORS_FAST_CPU_H
