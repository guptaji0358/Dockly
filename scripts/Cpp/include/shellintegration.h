#pragma once

#include <QString>

// File Explorer entries that hand files and folders to Dockly: the "Add to Dockly" right-click entry
// (files and folders, current user only) and "Send to > Dockly". Both start Dockly with the paths.
namespace ShellIntegration {
// Adds or removes both. The two locations are parameters so tests can use throwaway ones; empty
// means the real ones. False when something could not be written.
bool apply(bool on, const QString &exe, const QString &classesKey = {}, const QString &sendToDir = {});
}
