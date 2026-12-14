// Fighters in a file, from one computer of the player's to another (import_character.py --export and --import): what
// can go, the page that ticks them, and what is said of fighters whose update needs a new export.

#include "builders.h"
#include "protocol.h"
#include "rules.h"
#include "utf8_path.h"

#include <algorithm>

namespace launcher::model {

// ---------------------------------------------------------------- the rules

std::string file_import_why(const Facts& facts) {
    if (facts.importer.empty() || facts.python.empty())
        return tr("rules.no_importer", "The character importer or Python 3 is missing.");
    if (facts.install.state != InstallState::kInstalled)
        return facts.caps.setup_game ? tr("file.setup_first", "Set up the game first: what the fighters share is made "
                                                              "from it.")
                                     : tr("file.install_first", "Install the game first: what the fighters share is "
                                                                "made from it.");
    if (const std::string older = older_game(facts); !older.empty()) return older;
    if (facts.status) {
        if (facts.caps.prerequisites_listed && (!facts.status->numpy || !facts.status->pillow))
            return tr("rules.no_packages", "Python needs numpy and Pillow to add characters.");
        if (!facts.status->game_error.empty())
            return tr("rules.game_unreadable", "The importer cannot read the installed game: {error}",
                      {{"error", facts.status->game_error}});
    }
    if (facts.task)
        return refusal_sentence(tr("common.task_running", "Another task is running"),
                                tr("file.wait_import", "Wait for it to end, then import fighters."));
    return {};
}

std::vector<const Fighter*> exportable(const Facts& facts) {
    std::vector<const Fighter*> out;
    if (facts.status)
        for (const Fighter& f : facts.status->fighters)
            if (f.exportable) out.push_back(&f);
    return out;
}

std::string file_export_why(const Facts& facts) {
    if (facts.importer.empty() || facts.python.empty())
        return tr("rules.no_importer", "The character importer or Python 3 is missing.");
    if (!facts.status)
        return facts.status_loading ? tr("file.still_looking", "The fighters added here are still being looked at.")
#if defined(__ANDROID__)
                                    : tr("rules.status_failed_android",
                                         "The importer cannot tell what this phone has: {error}",
                                         {{"error", facts.status_error}});
#else
                                    : tr("rules.status_failed", "The importer cannot tell what this PC has: {error}",
                                         {{"error", facts.status_error}});
#endif
    if (exportable(facts).empty()) {
        for (const Fighter& f : facts.status->fighters)
            if (!f.export_error.empty()) return sentence(f.export_error);
        return tr("file.none_added", "No fighter is added yet: there is nothing to export.");
    }
    if (facts.task)
        return refusal_sentence(tr("common.task_running", "Another task is running"),
                                tr("file.wait_export", "Wait for it to end, then export fighters."));
    return {};
}

std::vector<const Fighter*> to_reexport(const Facts& facts) {
    std::vector<const Fighter*> out;
    if (facts.status)
        for (const Fighter& f : facts.status->fighters)
            if (f.reexport) out.push_back(&f);
    return out;
}

std::vector<const Fighter*> reexport_after_update(const Facts& facts) {
    std::vector<const Fighter*> out;
    if (facts.status)
        for (const Fighter& f : facts.status->fighters)
            if (f.added() && !f.game_here && !f.reexport && newer_on_main(facts, f.name)) out.push_back(&f);
    return out;
}

std::string reexport_explain(const Fighter& f) {
    const i18n::Args args = {{"game", game_name(f.game)}};
    const std::string how = tr("reexport.how", "Update them on the computer with the games, export them to a file again "
                                               "there, then import that file here.");
#if defined(__ANDROID__)
    const std::string what =
        f.outdated ? tr("reexport.one_outdated_android", "Their pack is too old for this version: the game leaves them "
                                                         "out. {game}, which they are made from, cannot be used on "
                                                         "this phone.",
                        args)
                   : tr("reexport.one_android", "An update is ready for them, but {game}, which they are made from, "
                                                "cannot be used on this phone. They stay in the game as they are.",
                        args);
#else
    const std::string what =
        f.outdated ? tr("reexport.one_outdated", "Their pack is too old for this version: the game leaves them out. "
                                                 "{game}, which they are made from, cannot be used on this PC.",
                        args)
                   : tr("reexport.one", "An update is ready for them, but {game}, which they are made from, cannot be "
                                        "used on this PC. They stay in the game as they are.",
                        args);
#endif
    return tr("common.two_sentences", "{first} {second}", {{"first", what}, {"second", how}});
}

std::vector<std::string> transfer_choices(const Facts& facts) {
    std::vector<std::string> names;
    if (!facts.transfer) return names;
    if (!facts.transfer->importing) {
        for (const Fighter* f : exportable(facts)) names.push_back(f->name);
    } else if (facts.transfer->contents && facts.transfer->contents->error.empty()) {
        for (const FileFighter& f : facts.transfer->contents->fighters)
            if (f.can) names.push_back(f.name);
    }
    return names;
}

std::vector<std::string> transfer_preselected(const Facts& facts) {
    std::vector<std::string> names = transfer_choices(facts);
    if (facts.transfer && facts.transfer->importing && facts.transfer->contents) {
        std::erase_if(names, [&](const std::string& name) {
            for (const FileFighter& f : facts.transfer->contents->fighters)
                if (f.name == name) return !f.better;
            return true;
        });
    }
    return names;
}

// ---------------------------------------------------------------- what is said

std::string pack_size(uint64_t bytes) {
    if (bytes >= 1000ull * 1000 * 1000) return gigabytes(bytes);
    return tr("units.mb", "{amount} MB",
              {{"amount", i18n::decimal(std::max(1.0, static_cast<double>(bytes) / 1e6), 0)}});
}

std::string own_computers_only() {
#if defined(__ANDROID__)
    return tr("file.own_only_android", "The file holds files made from your own games: it is for your own computers "
                                       "and phones only, never share it.");
#else
    return tr("file.own_only", "The file holds files made from your own games: it is for your own computers only, "
                               "never share it.");
#endif
}

std::optional<ReexportNotice> reexport_notice(const Facts& facts) {
    const auto fighters = to_reexport(facts);
    if (fighters.empty()) return std::nullopt;
    ReexportNotice n;
    std::vector<std::string> out; // (those the game leaves out until then)
    for (const Fighter* f : fighters) {
        n.names.push_back(f->display);
        if (f->outdated) out.push_back(f->display);
    }
    const long long count = static_cast<long long>(fighters.size());
    n.title = trn("reexport.title", count, "{n} fighter needs a new export", "{n} fighters need a new export");
#if defined(__ANDROID__)
    std::string text = trn("reexport.text_android", count,
                           "An update is ready for {names}, but the game they are made from cannot be used on this "
                           "phone. Update them on the computer with the games, export them to a file again there, then "
                           "import that file here.",
                           "An update is ready for {names}, but the games they are made from cannot be used on this "
                           "phone. Update them on the computer with the games, export them to a file again there, then "
                           "import that file here.",
                           {{"names", listed(n.names)}});
#else
    std::string text = trn("reexport.text", count,
                           "An update is ready for {names}, but the game they are made from cannot be used on this PC. "
                           "Update them on the computer with the games, export them to a file again there, then import "
                           "that file here.",
                           "An update is ready for {names}, but the games they are made from cannot be used on this PC. "
                           "Update them on the computer with the games, export them to a file again there, then import "
                           "that file here.",
                           {{"names", listed(n.names)}});
#endif
    const std::string until =
        out.empty()                     ? tr("reexport.stay", "Until then they stay in the game as they are.")
        : out.size() == fighters.size() ? tr("reexport.left_out", "Until then the game leaves them out.")
                                        : tr("reexport.some_left_out",
                                             "Until then they stay in the game as they are, but it leaves out {names}.",
                                             {{"names", listed(out)}});
    n.text = tr("common.two_sentences", "{first} {second}", {{"first", text}, {"second", until}});
    return n;
}

namespace {

Action button(std::string id, std::string label, std::string why = {}) {
    Action a;
    a.id = std::move(id);
    a.label = std::move(label);
    a.enabled = why.empty();
    a.why = std::move(why);
    a.describe.title = a.label;
    a.describe.why = a.why;
    return a;
}

std::string import_title() { return tr("file.import_title", "Import fighters from a file"); }
std::string export_title() { return tr("file.export_title", "Export fighters to a file"); }

// A row of the page: the fighter's check box, their state and what to know about them.
TransferRow row(const Transfer& t, const std::string& id, const std::string& display, bool can, std::string why,
                bool busy) {
    TransferRow r;
    r.tick = button("transfer:" + id, display,
                    !can   ? std::move(why)
                    : busy ? refusal_sentence(tr("common.task_running", "Another task is running"),
                                              tr("common.wait", "Wait for it to end."))
                           : std::string());
    r.tick.kind = ActionKind::kCheck;
    r.tick.checked = can && t.picked.count(id) > 0;
    return r;
}

void said(TransferRow& r) {
    Describe& d = r.tick.describe;
    d.state = r.pill ? r.pill->text : r.tick.checked ? tr("file.ticked", "Ticked") : tr("file.not_ticked", "Not ticked");
    if (r.pill && d.why.empty()) d.explain = r.pill->explain;
}

void add_more(TransferRow& r, uint64_t size, bool outfits) {
    if (size > 0) r.tick.describe.more.push_back(pack_size(size));
    if (outfits) r.tick.describe.more.push_back(tr("file.with_outfits", "With their outfits."));
}

// The states a pack is told by, in a file and among those added here.
Pill older_pill(std::string explain) {
    return {tr("chars.pill_older", "Older version"), PillKind::kWarn, std::move(explain)};
}
Pill stand_in_pill() {
    return {tr("chars.pill_heihachi", "Heihachi's moves"), PillKind::kNeutral,
            tr("file.stand_in", "They fight with Heihachi's moves: their own could not be saved when they were added.")};
}

void file_rows(const Facts& facts, const Transfer& t, TransferView& v) {
    for (const FileFighter& f : t.contents->fighters) {
        TransferRow r = row(t, f.name.empty() ? f.code : f.name, f.display, f.can, f.why, facts.task.has_value());
        if (!f.can)
            r.pill = f.kind == "newer_here"
                         ? Pill{tr("file.pill_newer_here", "Newer here"), PillKind::kNeutral, f.why}
                         : Pill{tr("file.pill_cannot", "Cannot be imported"), PillKind::kBad, f.why};
        else if (f.same)
            r.pill = Pill{tr("file.pill_same", "Added already"), PillKind::kOk,
                          tr("file.same", "The pack added here is this one: importing it again changes nothing.")};
        else if (f.installed && !f.better)
            r.pill = Pill{tr("file.pill_same", "Added already"), PillKind::kOk,
                          tr("file.as_new", "They are added here already, with a pack as new as this one. Importing "
                                            "them replaces it.")};
        else if (f.older)
            r.pill = older_pill(tr("file.older", "Made by an older version: they work as they are. For the newest "
                                                 "pack, update them on the computer with the games, export them again "
                                                 "there and import that file here."));
        else if (f.stand_in)
            r.pill = stand_in_pill();
        else if (f.installed)
            r.pill = Pill{tr("chars.pill_update", "Update ready"), PillKind::kWarn,
                          tr("file.better", "This pack is newer than the one added here, which it replaces.")};
        said(r);
        if (f.can && f.without_subtitles)
            r.tick.describe.more.push_back(tr("file.no_subtitles", "Without their intro and win subtitles."));
        add_more(r, f.size, f.outfits);
        v.rows.push_back(std::move(r));
    }
}

void added_rows(const Facts& facts, const Transfer& t, TransferView& v) {
    for (const Fighter& f : facts.status->fighters) {
        if (!f.installed) continue;
        TransferRow r = row(t, f.name, f.display, f.exportable,
                            f.export_error.empty() ? tr("file.cannot_export", "Their pack cannot be exported.")
                                                   : sentence(f.export_error),
                            facts.task.has_value());
        if (!f.exportable)
            r.pill = Pill{tr("file.pill_cannot_export", "Cannot be exported"), PillKind::kBad, r.tick.why};
        else if (f.stand_in)
            r.pill = stand_in_pill();
        else if (f.reexport)
            r.pill = older_pill(tr("file.export_reexport", "Their pack can be updated, but not on this PC: the file "
                                                           "gets it as it is."));
        else if (f.update_pack)
            r.pill = older_pill(tr("file.export_older", "Update them first: the file gets their pack as it is, and the "
                                                        "other computer cannot update it without the games."));
        said(r);
        add_more(r, 0, f.outfits_added);
        v.rows.push_back(std::move(r));
    }
}

Line warning(const std::string& text) { return note_line(Icon::kWarning, text, true); }

} // namespace

Action import_file_action(const Facts& facts) {
    Action a = button("import-file", tr("file.import", "Import from a File"), file_import_why(facts));
    a.icon = Icon::kDocument;
    a.describe.title = import_title();
    a.describe.explain = tr("file.import_explain",
                            "Adds fighters that Golden Fist Launcher exported to a file on another computer of yours. "
                            "They are finished: neither Tekken 7 or 8 nor Steam is needed here.");
    return a;
}

Action export_file_action(const Facts& facts) {
    Action a = button("export-file", tr("file.export", "Export to a File"), file_export_why(facts));
    a.icon = Icon::kDocument;
    a.describe.title = export_title();
    a.describe.explain = tr("file.export_explain",
                            "Writes fighters added here into one file, to import them on another computer of yours "
                            "with Golden Fist Launcher and the game.");
    a.describe.more.push_back(own_computers_only());
    return a;
}

TransferView transfer_view(const Facts& facts) {
    const Transfer& t = *facts.transfer;
    TransferView v;
    v.importing = t.importing;
    v.loading = t.loading;
    v.title = t.importing ? import_title() : export_title();
    v.close = button("transfer-close", tr("common.back", "Back"));
    v.close.icon = Icon::kBack;
    if (t.importing) {
#if defined(__ANDROID__)
        v.file = shown_file_name(t.file); // (a document: the name its provider gives)
#else
        v.file = path_utf8(t.file.filename());
#endif
        v.other = button("transfer-file", tr("file.another", "Choose Another File"));
        v.other->icon = Icon::kDocument;
#if defined(__ANDROID__)
        v.other->describe.path = shown_file_name(t.file);
#else
        v.other->describe.path = path_utf8(t.file);
#endif
    }
    std::string why = t.importing ? file_import_why(facts) : file_export_why(facts);
    if (t.loading) {
        Line l;
        l.kind = Line::Kind::kSpinner;
        l.text = tr("file.looking", "Looking at the file…");
        l.tone = Tone::kDim;
        v.lines.push_back(l);
        v.start = button("transfer-start", tr("file.import_button", "Import"), l.text);
        v.start.describe.title = v.title;
        return v;
    }
    if (t.importing) v.error = !t.error.empty() || !t.contents ? t.error : sentence(t.contents->error);
    if (!v.error.empty() || (t.importing && !t.contents)) {
        v.start = button("transfer-start", tr("file.import_button", "Import"), v.error);
        v.start.describe.title = v.title;
        return v;
    }
    if (t.importing) file_rows(facts, t, v);
    else if (facts.status) added_rows(facts, t, v);

    const auto choices = transfer_choices(facts);
    size_t picked = 0;
    uint64_t size = 0;
    for (const std::string& name : choices) picked += t.picked.count(name);
    if (!choices.empty()) {
        Action all = button("transfer-all", tr("file.all", "All fighters"),
                            facts.task ? refusal_sentence(tr("common.task_running", "Another task is running"),
                                                          tr("common.wait", "Wait for it to end."))
                                       : std::string());
        all.kind = ActionKind::kCheck;
        all.checked = picked == choices.size();
        all.inconsistent = picked > 0 && picked < choices.size();
        all.describe.state = tr("file.picked_of", "{i} of {n}", {{"i", picked}, {"n", choices.size()}});
        all.describe.explain = t.importing ? tr("file.all_import", "Ticks every fighter of the file that can be "
                                                                   "imported here, or none.")
                                           : tr("file.all_export", "Ticks every fighter added here that a file can "
                                                                   "hold, or none.");
        v.all = all;
    }

    // What the file is, and what to know before starting.
    if (t.importing) {
        const FighterFile& file = *t.contents;
        size_t older = 0;
        for (const FileFighter& f : file.fighters) {
            const bool in = f.can && t.picked.count(f.name);
            if (in) size += f.size;
            older += in && f.older;
        }
        if (!file.date.empty() && !file.launcher.empty())
            v.lines.push_back(text_line(tr("file.exported_by", "Exported on {date} by Golden Fist Launcher {version}.",
                                           {{"date", file.date}, {"version", file.launcher}})));
        else if (!file.date.empty())
            v.lines.push_back(text_line(tr("file.exported_on", "Exported on {date}.", {{"date", file.date}})));
        if (picked == 0 && !choices.empty() && transfer_preselected(facts).empty())
            v.lines.push_back(text_line(tr("file.all_here", "Every fighter of this file that can be imported is added "
                                                            "here already.")));
        const uint64_t needed = size + file.shared_room;
        if (picked > 0 && file.free && *file.free < needed)
            v.lines.push_back(warning(tr("file.no_room", "They need {size} of free space, and {free} is free where the "
                                                         "characters are: make room first.",
                                         {{"size", pack_size(needed)}, {"free", pack_size(*file.free)}})));
        if (older > 0)
            v.lines.push_back(warning(trn("file.some_older", static_cast<long long>(older),
                                          "{n} of them was made by an older version. They work as they are; for the "
                                          "newest pack, update them on the computer with the games, export them again "
                                          "there and import that file here.",
                                          "{n} of them were made by an older version. They work as they are; for the "
                                          "newest packs, update them on the computer with the games, export them again "
                                          "there and import that file here.")));
        v.lines.push_back(text_line(tr("file.then_shared", "After them, the select screen and the other pictures all "
                                                           "added characters share are made again: a minute or two."),
                                    Tone::kDim, true));
    } else {
        std::vector<std::string> stale;
        for (const Fighter* f : exportable(facts))
            if (t.picked.count(f->name) && f->update_pack) stale.push_back(f->display);
        if (!stale.empty())
            v.lines.push_back(warning(tr("file.update_first",
                                         "Update first, then export: {names}. The file gets their packs as they are, "
                                         "and the other computer cannot update them without the games.",
                                         {{"names", listed(stale)}})));
        v.lines.push_back(text_line(tr("file.how_import", "On the other computer: Golden Fist Launcher, Fighters, "
                                                          "Import from a File."),
                                    Tone::kDim, true));
    }
    v.lines.push_back(text_line(own_computers_only(), Tone::kDim, true));

    if (why.empty() && picked == 0) why = tr("file.tick_one", "Tick at least one fighter first.");
    const std::string label =
        picked == 0   ? (t.importing ? tr("file.import_button", "Import") : tr("file.export_button", "Export"))
        : t.importing ? trn("file.import_n", static_cast<long long>(picked), "Import {n} Fighter", "Import {n} Fighters")
                      : trn("file.export_n", static_cast<long long>(picked), "Export {n} Fighter", "Export {n} Fighters");
    v.start = button("transfer-start", label, why);
    v.start.primary = true;
    v.start.describe.title = v.title;
    if (t.importing && size > 0) v.start.describe.state = pack_size(size);
#if defined(__ANDROID__)
    v.start.describe.explain = tr("file.start_import_device", "Puts the fighters ticked into this device's characters. "
                                                              "A fighter here already is replaced only once the new "
                                                              "pack is whole.");
#else
    v.start.describe.explain = t.importing
                                   ? tr("file.start_import", "Puts the fighters ticked into this PC's characters. A "
                                                             "fighter here already is replaced only once the new pack "
                                                             "is whole.")
                                   : tr("file.start_export", "Asks for a folder, then writes the fighters ticked into "
                                                             "one file there.");
#endif
    return v;
}

} // namespace launcher::model
