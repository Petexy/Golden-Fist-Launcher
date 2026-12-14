// What all added fighters share, made again (see shared_build.h).

#include "shared_build.h"

#include "errors.h"

namespace fighters::shared {

namespace fs = std::filesystem;

fs::path title_folder(const fs::path& folder) {
    std::error_code ec;
    if (!folder.empty() && fs::is_regular_file(folder, ec))
        throw InputError("--game must be the folder Tekken Tag Tournament 2 is installed in, not the file " +
                         folder.filename().string());
    if (!folder.empty())
        for (const fs::path& title : {folder, folder / "game"})
            if (fs::is_regular_file(title / "content" / "hdd" / "data000.ofs", ec)) return title;
    throw InputError((folder.empty() ? std::string("the --game folder") : folder.string()) +
                     " is no installed Tekken Tag Tournament 2 (no content/hdd in it or its game/): --game must be "
                     "the folder the game is installed in");
}

void make(const fs::path&, const fs::path&, const std::function<void(const std::string&)>&,
          const std::function<void(long long, long long)>&, const std::function<void()>&) {
    throw InputError("making what the packs share is not in the C++ importer yet");
}

} // namespace fighters::shared
