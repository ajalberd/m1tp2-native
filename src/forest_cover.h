#pragma once

namespace m1 {
inline bool IsDenseForest(int type) { return type == 6 || type == 14; }
void InstallForestCoverHooks();
} // namespace m1
