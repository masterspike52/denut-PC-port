#pragma once

// The Xbox could only load what the bundles of the current world hold, and stopped for good when anything else was
// asked for. Mods may want all that's installed, so this brings in the rest, one by one, after every bundle was asked.
void InstalledDatabase_Mount(); // more than once does nothing

// While one exists, the main thread's questions whether there is an asset have the same answer as its loads.
class InstalledAssetsScope
{
public:
    InstalledAssetsScope();
    ~InstalledAssetsScope();
    InstalledAssetsScope(const InstalledAssetsScope&) = delete;
    InstalledAssetsScope& operator=(const InstalledAssetsScope&) = delete;
};
