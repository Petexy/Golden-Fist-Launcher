#pragma once

// The view builders: pure functions from the facts to what the player sees
// (view.h). Every text is the old launchers' (the GTK
// app's sources; Windows-only parts from launcher/windows/window.py), and
// the goldens (tests/golden) hold them to it.

#include "facts.h"
#include "rules.h"
#include "view.h"

#include <string>

namespace launcher::model {

// "Another task is running: wait for it to end, then install." and the like:
// the refusal a disabled item would give, as one sentence for its why.
std::string refusal_sentence(const std::string& title, const std::string& why);

Banner banner_view(const Facts& facts);
Header header_view(const Facts& facts, bool in_settings);
GameView game_view(const Facts& facts);
// What Home's UPDATE does, part by part, as the blue side says it (and what it leaves for later).
std::vector<UpdatePart> update_parts(const Facts& facts, const UpdatePlan& plan);
// A path as the window shows it: the home folder ($HOME) as "~".
std::string shown_path(const fs::path& path);
CharactersView characters_view(const Facts& facts);
NoticeView notice_view(const Facts& facts);
// Fighters whose update is a new export from another computer (rules.h to_reexport), none without any.
std::optional<ReexportNotice> reexport_notice(const Facts& facts);
// Fighters > Import from a File, Export to a File, and the page each opens (facts.transfer).
Action import_file_action(const Facts& facts);
Action export_file_action(const Facts& facts);
TransferView transfer_view(const Facts& facts);
// "652 MB", "1.2 GB".
std::string pack_size(uint64_t bytes);
// What every export and every file says: it is for the player's own computers only.
std::string own_computers_only();

// Dialogs.
struct UninstallChoice {
    bool saves = false, characters = false;
};
Dialog uninstall_view(const Facts& facts, const fs::path& saves, bool saves_custom, const UninstallChoice& choice);
Dialog remove_all_view(const Facts& facts, const std::string& game);
// Settings > Display's Remove Neural Rendering and Remove FSR 4 (dialog "remove-made"); frees: made_bytes().
Dialog remove_made_view(const Facts& facts, Made what, uint64_t frees);
// Remove's question for one character: Keep (focused, Escape) or Remove; whether they can be added again now.
Dialog remove_view(const Facts& facts, const Fighter& fighter);
Dialog stop_and_quit_view(const std::string& task_title);
Dialog task_running_view(); // Windows: closing refused while a task runs
Dialog setup_confirm_view();
Dialog message_view(const std::string& title, const std::string& text); // a refusal while a task runs

// The command (or hint) that installs `packages` on this distribution: a
// command line, or a text when there is none (image_based_hint / fallback).
Line install_hint(const Distro& distro, const std::vector<Package>& packages, const std::string& what,
                  const std::string& fallback);

} // namespace launcher::model
