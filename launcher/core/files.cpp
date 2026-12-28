// Writing the settings files (see files.h).

#include "files.h"

#include "host/display_settings.h"

namespace launcher {

// (The game's own way, for display.ini that both write: one of the runtime's files the launcher is built with.)
bool replace_file(const fs::path& file, std::string_view text, std::string* error) {
    return cafe::host::display::replace_file(file, text, error);
}

} // namespace launcher
