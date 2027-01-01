#pragma once

#include <string>
#include <vector>

// Opens folders as tabs of one File Explorer window (Windows 11). Windows has no official call for
// this: a new tab is asked for with an undocumented Explorer command, then pointed at the folder.
// Whatever cannot be done that way is opened in the ordinary way, so no folder is lost.
namespace ExplorerTabs {
// Blocks until done (seconds). Returns how many folders ended up as tabs of the first one's window.
int openBlocking(const std::vector<std::wstring> &folders);
// The same on a background thread.
void open(std::vector<std::wstring> folders);
}
