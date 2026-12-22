#pragma once

#include <string>

namespace m1 {

void VfsModInit();
void VfsModReload();
void VfsModShutdown();
std::string VfsFieldworksPath();

// Resolves a relative game path (e.g. "World\\Iraq\\objects.txt") through the active VFS mod load order.
// Returns true and sets outFullPath if an active enabled mod overrides the file.
bool VfsResolvePath(const std::string& relPath, std::string& outFullPath);

} // namespace m1
