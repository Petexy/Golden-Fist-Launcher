#pragma once

namespace cafe::host {

// The calling thread, and it alone, works for later: those the game waits for come first.
void step_back();

} // namespace cafe::host
