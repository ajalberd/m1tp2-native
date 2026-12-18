#pragma once
#include <cstdint>
#include <cstddef>

namespace m1 {

bool WriteBytes(uint32_t addr, const void* data, size_t len);
bool InstallJump(uint32_t addr, void* target);
bool InstallCall(uint32_t addr, void* target);
// Redirects an existing `call rel32` at `site` only if it currently calls `expectedTarget`.
bool InstallCallVerified(uint32_t site, uint32_t expectedTarget, void* target);

// Hook 2D tactical map overlay pass to also render terrain==7 water/lake tiles.
void InstallMapLakesHook();

// Guard 3DZ renderer (0x44E6F5 -> 0x44D950) against invalid ctx+0x58 angle-array pointers (fixes F8 crash at 0x44DA8C).
void Install3dzAnglesGuardHook();

} // namespace m1
