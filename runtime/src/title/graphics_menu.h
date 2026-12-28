#pragma once

// The port's settings in the main menu's OPTIONS, changed while the game
// runs: the screen GRAPHICS, and rows more in DISPLAY SETTINGS. The menus'
// file gets them from title/menudata.h, their rules and words are
// title/graphics_rows.h's.
//
// The title's menus draw them and move their values; their scripts tell the
// port when a screen comes, is there and goes. Each frame it is there, the
// values are read: one the player has moved is taken (or put back, where it
// cannot be chosen), and once it has stood for a moment it is saved in
// display.ini and handed to the renderer (host/display_settings.h's
// request()), the window or the part of the title it is for.

#include <cstdint>
#include <optional>
#include <vector>

namespace cafe::title {

// The menus' file (entry 4615C394) with them, in the language set. Null when it is not as expected.
std::optional<std::vector<uint8_t>> with_graphics_menu(const std::vector<uint8_t>& file);

} // namespace cafe::title
