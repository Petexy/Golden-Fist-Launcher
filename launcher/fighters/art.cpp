// The added fighters' pictures in the title's screens (see art.h).

#include "art.h"

#include "errors.h"

namespace fighters::art {

std::map<std::string, std::string> shared_files(game::Archives&, const game::Rpx&, const std::vector<Fighter>&, bool,
                                                const std::set<std::string>&,
                                                const std::function<void(const std::string&)>&,
                                                const std::function<void(int, int)>&) {
    throw InputError("the pictures of what the packs share are not in the C++ importer yet");
}

} // namespace fighters::art
