// Translated game code relies on the compiler's view of floating point, also
// for plain integers: Clang stores the pair 0x7fffffff, 0xffffffff as a vector
// constant that it negates with FNEG. In the mode Dolphin's JIT uses, FNEG
// leaves the sign of a NaN alone. That turned all films black.
#include "Common/FPURoundMode.h"

#include <cstdint>

#if defined(__aarch64__) && !defined(_MSC_VER)
namespace
{
std::uint64_t NegateNanPattern()
{
  std::uint64_t result;
  __asm__ volatile("mvni v0.2s, #128, lsl #24\n"
                   "fneg d0, d0\n"
                   "fmov %0, d0"
                   : "=r"(result)
                   :
                   : "v0");
  return result;
}
}  // namespace

int main()
{
  Common::FPU::g_guest_code_is_compiled = true;
  Common::FPU::SetSIMDMode(Common::FPU::ROUND_NEAR, true);
  const std::uint64_t result = NegateNanPattern();
  Common::FPU::LoadDefaultSIMDState();
  return result == 0xffffffff7fffffffu ? 0 : 1;
}
#else
int main()
{
  return 0;
}
#endif
