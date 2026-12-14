#pragma once

// What all added fighters share (<characters folder>/shared/), made again for the packs there, as
// tools/characters/ttt2char/shared.py's build() and importer.make_shared() make it, from each pack's copy of what it
// takes from its game (source/) and the installed game's own entries.

#include <filesystem>
#include <functional>
#include <string>

namespace fighters::shared {

// The installed game's title folder (code/, content/, meta/): `folder` or its game/ (InputError: none there).
std::filesystem::path title_folder(const std::filesystem::path& folder);

// importer.make_shared: shared/ made again for the packs in `folder` (log: its lines, as Python prints them;
// progress(done, total) as it goes; stop() between pieces). InputError: why it cannot be.
void make(const std::filesystem::path& game, const std::filesystem::path& folder,
          const std::function<void(const std::string&)>& log,
          const std::function<void(long long, long long)>& progress, const std::function<void()>& stop);

} // namespace fighters::shared
