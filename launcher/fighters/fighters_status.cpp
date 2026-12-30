// launcher.py status on a device without the games (see fighters_status.h): its fighters' part as launcher.py works
// it out, the rest as it answers where nothing of the PC is there (no Python packages, no Steam, no Tekken 7 or 8, no
// Tekken 3 or 3DS image chosen: the launcher's Android backend asks nothing of those).

#include "fighters_status.h"

#include "definitions.h"
#include "errors.h"
#include "packs.h"
#include "pyjson.h"
#include "shared_build.h"

#include <algorithm>
#include <map>
#include <set>
#include <vector>

namespace fighters {

namespace {

#include "generated/languages.inc"

namespace fs = std::filesystem;
using pyjson::Value;

Value str_or_null(const std::string& s, bool null) { return null ? Value() : Value::string(s); }

// subtitles_missing(p): the languages an import reads subtitles in that the pack was made without.
std::vector<std::string> subtitles_missing(const packs::Pack& p) {
    std::vector<std::string> out;
    for (const char* lang : kSubtitleLanguages) {
        const bool have = p.subtitle_languages &&
                          std::find(p.subtitle_languages->begin(), p.subtitle_languages->end(), lang) !=
                              p.subtitle_languages->end();
        if (!have) out.push_back(lang);
    }
    return out;
}

// subtitles_made(p, tekken8_fighter): (made without its subtitles, made with only some of the game's languages).
std::pair<bool, bool> subtitles_made(const packs::Pack& p, bool tekken8_fighter) {
    const auto& languages = p.subtitle_languages;
    const bool without = p.without_subtitles ||
                         (!tekken8_fighter && languages &&
                          std::find(languages->begin(), languages->end(), "en") == languages->end());
    bool from_game = false;
    for (const std::string& lang : subtitles_missing(p))
        from_game = from_game || std::none_of(std::begin(kTekken7OwnLanguages), std::end(kTekken7OwnLanguages),
                                              [&](const char* own) { return lang == own; });
    const bool partial = !without && !tekken8_fighter && languages && from_game;
    return {without, partial};
}

} // namespace

std::string status_json(const fs::path& folder_in, const fs::path& game) {
    const fs::path folder = packs::absolute(folder_in.empty() ? packs::default_folder() : folder_in);
    // {code: 'current' (one is loaded), else 'newer' or 'outdated'}
    std::map<std::string, int> state; // (0 outdated, 1 newer, 2 current)
    const std::vector<packs::Pack> installed = packs::installed(folder);
    std::map<std::string, const packs::Pack*> loaded;
    for (auto [k, p] : packs::loaded(installed)) loaded[p->code] = p;
    for (const packs::Pack& p : installed) {
        const int s = p.current ? 2 : p.newer ? 1 : 0;
        auto it = state.find(p.code);
        if (it == state.end() || s >= it->second) state[p.code] = s;
    }
    // (none of their games can be read here, and the C++ shared/ is made from the packs' copies only: a pack without
    // its copy of their pictures needs its game, as Python's needs_game says where neither the game nor shared/ has
    // them)
    std::set<std::string> copyless;
    for (const Definition& d : definitions())
        if (loaded.count(d.code) && !packs::carries_source(loaded[d.code]->path, d)) copyless.insert(d.code);
    const std::set<std::string> unshared = packs::unshared(folder, installed);
    const char* look_game = nullptr; // (the first definition with a 3DS look: its game)
    for (const Definition& d : definitions())
        if (d.look3ds_game && !look_game) look_game = d.look3ds_game;

    Value fighters = Value::array();
    for (const Definition& d : definitions()) {
        const std::string game_of = d.game;
        const bool tekken8 = game_of == "tekken8", tekken3 = game_of == "tekken3";
        const packs::Pack* p = loaded.count(d.code) ? loaded[d.code] : nullptr;
        const auto [without, partial] = p ? subtitles_made(*p, tekken8) : std::pair<bool, bool>{false, false};
        const auto st = state.find(d.code);
        bool update = p && (p->revision < d.revision || p->without_subtitles || !subtitles_missing(*p).empty());
        Value f = Value::object();
        f.set("name", Value::string(d.name));
        f.set("display", Value::string(display_of(d)));
        f.set("code", Value::string(d.code));
        f.set("dlc", d.dlc ? Value::integer(d.dlc) : Value());
        f.set("installed", Value::boolean(st != state.end()));
        f.set("outdated", Value::boolean(st != state.end() && st->second == 0));
        f.set("newer", Value::boolean(st != state.end() && st->second == 1));
        f.set("update", Value::boolean(update));
        f.set("without_subtitles", Value::boolean(without));
        f.set("partial_subtitles", Value::boolean(partial));
        // (Tekken 7's movesets are saved on a PC with the game: none here)
        f.set("moveset_saved", Value::boolean(tekken8 || tekken3));
        f.set("outfits", Value::integer(d.outfits));
        f.set("outfits_added", Value::boolean(p && p->outfits > 0));
        // (a Tekken 3 fighter's models come no sharper: nothing an update would bring)
        f.set("improved", Value::boolean(p && (tekken3 || packs::has_improved(p->path, d.code))));
        f.set("needs_game", Value::boolean(copyless.count(d.code) != 0));
        bool look_update = false;
        if (tekken8) {
            // (a moveset of their own is saved from Tekken 8 on a PC: none here; its build is not known either)
            const bool own = d.own_moveset8;
            f.set("moveset_saved", Value::boolean(!own));
            const bool stand_in = p && !p->stand_in.empty();
            f.set("stand_in", Value::boolean(stand_in));
            if (stand_in && own && !update) {
                update = !own;
                f.set("update", Value::boolean(update));
            }
            f.set("game", Value::string("tekken8"));
        } else if (tekken3) {
            f.set("game", Value::string("tekken3"));
            if (d.look3ds_game) {
                // (no 3DS image chosen: the look an import gives now is Tekken 3's; none chosen, nothing to change)
                f.set("look", p ? str_or_null(p->look, p->look.empty()) : Value());
                f.set("look_update", Value::boolean(look_update));
            }
        } else {
            f.set("subtitles_saved", Value::boolean(false)); // (saved on a PC with Tekken 7: none here)
        }
        const bool outdated = st != state.end() && st->second == 0;
        // (no game of theirs here: an update is a new export from the computer with the games)
        const bool reexport = update || outdated;
        f.set("game_here", Value::boolean(false));
        f.set("reexport", Value::boolean(reexport));
        const bool update_pack = (update || look_update) && !reexport;
        f.set("update_pack", Value::boolean(update_pack));
        f.set("export", Value::boolean(false)); // (no export here: the launcher on a phone offers none)
        f.set("export_error", Value());
        const bool not_shared = p && unshared.count(d.code);
        f.set("unshared", Value::boolean(not_shared));
        f.set("update", Value::boolean(update_pack || not_shared));
        fighters.push(std::move(f));
    }

    Value out = Value::object();
    Value python = Value::object();
    python.set("version", Value());
    python.set("numpy", Value::boolean(false));
    python.set("pillow", Value::boolean(false));
    python.set("packages", Value());
    out.set("python", std::move(python));
    Value tools = Value::object();
    for (const char* t : {"gamescope", "pactl", "helper", "tekken8_helper", "cc"}) tools.set(t, Value());
    out.set("tools", std::move(tools));
    Value steam = Value::object();
    steam.set("installed", Value::boolean(false));
    steam.set("running", Value::boolean(false));
    steam.set("path", Value());
    steam.set("sandbox", Value());
    out.set("steam", std::move(steam));
    Value t7 = Value::object();
    t7.set("found", Value::boolean(false));
    t7.set("path", Value());
    t7.set("error", Value::string("Steam is not on this device"));
    t7.set("readable", Value::boolean(false));
    out.set("tekken7", std::move(t7));
    Value t8 = Value::object();
    t8.set("found", Value::boolean(false));
    t8.set("path", Value());
    t8.set("error", Value::string("Tekken 8 is not installed in any Steam library"));
    t8.set("run_error", Value());
    t8.set("unpack_error", Value());
    t8.set("build_known", Value());
    out.set("tekken8", std::move(t8));
    Value t3 = Value::object();
    t3.set("found", Value::boolean(false));
    t3.set("path", Value());
    t3.set("title", Value());
    t3.set("kind", Value::string("none"));
    t3.set("error", Value::string("No Tekken 3 disc image chosen"));
    out.set("tekken3", std::move(t3));
    Value l3 = Value::object();
    l3.set("found", Value::boolean(false));
    l3.set("path", Value());
    l3.set("title", look_game ? Value::string(look_game) : Value());
    l3.set("kind", Value::string("none"));
    l3.set("error", Value::string("No 3DS game image chosen"));
    out.set("look3ds", std::move(l3));
    out.set("packs_folder", Value::string(folder.string()));
    Value movesets = Value::object();
    movesets.set("folder", Value());
    movesets.set("heihachi", Value::boolean(false));
    out.set("movesets", std::move(movesets));
    out.set("fighters", std::move(fighters));
    if (!game.empty()) {
        Value g = Value::object();
        try {
            g.set("path", Value::string(shared::title_folder(game).string()));
            g.set("error", Value());
        } catch (const InputError&) {
            g.set("path", Value());
            g.set("error", Value::string(game.string() + " is no installed Tekken Tag Tournament 2 (no content/hdd in it "
                                                         "or its game/)"));
        }
        out.set("game", std::move(g));
    }
    return pyjson::dumps(out);
}

} // namespace fighters
