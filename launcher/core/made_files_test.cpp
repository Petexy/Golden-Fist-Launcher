// Removing what Get Neural Rendering and Get FSR 4 made (made_files.h), on made-up files below DIR, on Linux and on
// Windows (Wine): whole, damaged and unlisted files, files the player put there, links out of the folder, a list that
// names files outside it, a file in use, and what killed runs left.
//
//   launcher_made_files_test DIR

#include "made_files.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <functional>

namespace {

using namespace launcher;

int g_failures = 0, g_checks = 0;
std::string g_current;

void check(bool ok, const std::string& what) {
    ++g_checks;
    if (ok) return;
    std::printf("FAIL %s: %s\n", g_current.c_str(), what.c_str());
    std::fflush(stdout);
    ++g_failures;
}

bool there(const fs::path& p) {
    std::error_code ec;
    return fs::exists(fs::symlink_status(p, ec));
}

void put(const fs::path& p, const std::string& text = "1234") {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << text;
}

// A folder's link: a symbolic one, on Windows a junction (which needs no rights).
bool link_folder(const fs::path& to, const fs::path& at) {
#ifdef _WIN32
    const std::wstring command = L"cmd /c mklink /J \"" + fs::path(at).make_preferred().wstring() + L"\" \"" +
                                 fs::path(to).make_preferred().wstring() + L"\" >nul 2>nul";
    return _wsystem(command.c_str()) == 0 && there(at);
#else
    std::error_code ec;
    fs::create_directory_symlink(to, at, ec);
    return !ec;
#endif
}

constexpr const char* kList =
    R"({"format": 1, "files": [{"path": "libttt2_nr.so", "size": 4}, {"path": "DLSSNR-AMD-LICENSE", "size": 4},
        {"path": "root/ttt2-nr-root.txt", "size": 4}, {"path": "root/dlssnr-amd/shaders/g_a.spv", "size": 4},
        {"path": "root/dlssnr-amd/shaders/runtime/r.spv", "size": 4},
        {"path": "root/dlssnr-amd/shaders/temporal/shader-constants.txt", "size": 4},
        {"path": "root/other/table.bin", "size": 4}, {"path": "model/CC_SILVER_AARDWOLD.bin", "size": 1000}]})";

struct Case {
    fs::path top, data;
    MadePlaces places;
};

// The data folder with Neural Rendering's files, the cache with what Get and the plugin keep there.
Case dlss5(const fs::path& root, const std::string& name) {
    g_current = name;
    Case c;
    c.top = root / name;
    fs::remove_all(c.top);
    c.data = c.top / "data";
    c.places = {c.data / "dlss5", c.top / "cache" / "dlss5", c.top / "cache" / "nr"};
    const fs::path& f = c.places.folder;
    for (const char* n : {"libttt2_nr.so", "DLSSNR-AMD-LICENSE", "DLSSNR-AMD-THIRD_PARTY.md", "starting.txt",
                          "root/ttt2-nr-root.txt", "root/dlssnr-amd/shaders/g_a.spv",
                          "root/dlssnr-amd/shaders/runtime/r.spv",
                          "root/dlssnr-amd/shaders/temporal/shader-constants.txt", "root/other/table.bin"})
        put(f / n);
    put(f / "model/CC_SILVER_AARDWOLD.bin", std::string(1000, 'm'));
    put(f / "dlss5.json", kList);
    put(c.places.work / "downloads/34bbefc099f8ffd2-dlssnr-amd.tar.gz");
    put(c.places.work / "build-ab_c1234/engine/a/b.cpp");
    put(c.places.cache / "engine/dlssnr-amd/pipeline.cache");
    put(c.data / "characters/keep.txt");
    return c;
}

// Everything of ours is gone, and nothing beside it.
void check_clean(const Case& c) {
    check(!there(c.places.folder), "the folder is gone");
    check(!there(c.places.work), "the downloads and builds are gone");
    check(!there(c.places.cache), "the plugin's cache is gone");
    check(there(c.data / "characters/keep.txt"), "the rest of the data folder stays");
}

void in_use(const fs::path& root) {
    Case c = dlss5(root, "in use");
    const fs::path& f = c.places.folder;
#ifdef _WIN32
    // (Open without leave to delete, as a loaded DLL or a file the game reads is.)
    const auto hold = [](const fs::path& p) {
        return CreateFileW(p.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    };
    fs::rename(f / "libttt2_nr.so", f / "ttt2_nr.dll");
    HANDLE held = hold(f / "ttt2_nr.dll");
    const auto let_go = [&] { CloseHandle(held); };
    const char* const plugin = "ttt2_nr.dll";
#else
    // (A folder that cannot be written holds all its files. Root can: nothing to test then.)
    const auto lock = [](const fs::path& p, bool on) {
        fs::permissions(p, on ? fs::perms::owner_read | fs::perms::owner_exec : fs::perms::owner_all);
    };
    lock(f, true);
    const auto let_go = [&] { lock(f, false); };
    const char* const plugin = "libttt2_nr.so";
    if (std::ofstream(f / "root-can")) {
        let_go();
        return;
    }
#endif
    RemoveMadeReport r = remove_made(Made::kDlss5, c.places);
    let_go();
    check(!r.changed && r.problems.size() == 1 && r.problems[0].path == f / plugin && !r.problems[0].why.empty(),
          "the plugin in use: refused");
    check(there(f / "model/CC_SILVER_AARDWOLD.bin") && there(f / "dlss5.json") && there(c.places.work),
          "all as it was");
    // The network's file in use: the rest goes, the list stays, and Remove works once it is let go.
#ifdef _WIN32
    held = hold(f / "model/CC_SILVER_AARDWOLD.bin");
#else
    lock(f / "model", true);
    const auto let_go2 = [&] { lock(f / "model", false); };
#endif
    r = remove_made(Made::kDlss5, c.places);
#ifdef _WIN32
    let_go();
#else
    let_go2();
#endif
    check(r.changed && r.problems.size() == 1 && r.left.empty(), "one file stays, and is said");
    check(!there(f / plugin) && there(f / "dlss5.json") && made_there(Made::kDlss5, f), "still there to remove");
    r = remove_made(Made::kDlss5, c.places);
    check(r.changed && r.problems.empty(), "tried again");
    check_clean(c);
}

void run(const fs::path& root) {
    {
        Case c = dlss5(root, "whole");
        // (The plugin's cache links to the network's file where it can: it is freed once.)
        const fs::path twin = c.places.cache / "engine/dlssnr-amd/CC_SILVER_AARDWOLD.bin";
        std::error_code ec;
        fs::create_hard_link(c.places.folder / "model/CC_SILVER_AARDWOLD.bin", twin, ec);
        check(made_there(Made::kDlss5, c.places.folder), "there");
        const uint64_t bytes = made_bytes(Made::kDlss5, c.places);
        check(bytes == 9 * 4 + 1000 + std::string(kList).size() + 3 * 4, "bytes: " + std::to_string(bytes));
        const RemoveMadeReport r = remove_made(Made::kDlss5, c.places);
        check(r.changed && r.problems.empty() && r.left.empty(), "removed");
        check_clean(c);
        check(!made_there(Made::kDlss5, c.places.folder), "no longer there");
        check(made_bytes(Made::kDlss5, c.places) == 0, "nothing more to free");
        const RemoveMadeReport again = remove_made(Made::kDlss5, c.places);
        check(!again.changed && again.problems.empty(), "a second time: nothing to do");
        check(!made_there(Made::kDlss5, {}) && made_bytes(Made::kDlss5, {}) == 0, "no folder known");
    }
    {
        Case c = dlss5(root, "foreign");
        for (const char* n : {"notes.txt", "nvngx_dlssnr.dll", "root/mine.txt", "root/dlssnr-amd/shaders/mine.spv",
                              "model/mine.bin"})
            put(c.places.folder / n);
        put(c.places.work / "mine/a.txt");
        put(c.places.work / "downloads/mine.zip");
        put(c.data / ".dlss5-notes");
        const RemoveMadeReport r = remove_made(Made::kDlss5, c.places);
        check(r.problems.empty(), "no problem");
        check((r.left == std::vector<std::string>{"model", "notes.txt", "nvngx_dlssnr.dll", "root"}), "what is left is said");
        for (const char* n : {"notes.txt", "nvngx_dlssnr.dll", "root/mine.txt", "root/dlssnr-amd/shaders/mine.spv",
                              "model/mine.bin"})
            check(there(c.places.folder / n), std::string("kept: ") + n);
        check(there(c.places.work / "mine/a.txt") && there(c.places.work / "downloads/mine.zip"), "kept in the cache");
        check(there(c.data / ".dlss5-notes"), "kept beside the folder");
        for (const char* n : {"libttt2_nr.so", "dlss5.json", "starting.txt", "root/ttt2-nr-root.txt", "root/other",
                              "root/dlssnr-amd/shaders/g_a.spv", "root/dlssnr-amd/shaders/runtime",
                              "model/CC_SILVER_AARDWOLD.bin"})
            check(!there(c.places.folder / n), std::string("gone: ") + n);
        check(!made_there(Made::kDlss5, c.places.folder), "the player's own files are none of ours");
    }
    for (const char* text : {"{\"files\": [", "", "[]", "{\"files\": \"x\"}"}) {
        // (No list to go by: by the names Get gives its files; what only the list knew stays, with its folder.)
        Case c = dlss5(root, "broken list");
        put(c.places.folder / "dlss5.json", text);
        fs::remove(c.places.folder / "libttt2_nr.so");
        put(c.places.folder / "root/dlssnr-amd/shaders/mine.png");
        check(made_there(Made::kDlss5, c.places.folder), "damaged, but there");
        const RemoveMadeReport r = remove_made(Made::kDlss5, c.places);
        check(r.problems.empty() && r.left == std::vector<std::string>{"root"}, "removed by name");
        check(there(c.places.folder / "root/dlssnr-amd/shaders/mine.png") && there(c.places.folder / "root/other/table.bin"),
              "what is not known to be ours stays");
        check(!there(c.places.folder / "root/dlssnr-amd/shaders/g_a.spv") && !there(c.places.folder / "model") &&
                  !there(c.places.folder / "dlss5.json"),
              "ours is gone");
    }
    {
        Case c = dlss5(root, "paths out of the folder");
        put(c.top / "outside.txt");
        put(c.data / "characters/a.txt");
        put(c.places.folder / "mine.txt");
        std::string absolute = path_utf8_generic(fs::absolute(c.top / "outside.txt"));
        std::string list = "{\"files\": [";
        for (const std::string& p :
             {std::string("../characters/a.txt"), std::string("root/../../characters/a.txt"), std::string("model/../mine.txt"),
              std::string("root/./../mine.txt"), absolute, "root/" + absolute, std::string("root//../mine.txt"),
              std::string("root\\\\..\\\\mine.txt"), std::string("root/.. /mine.txt"), std::string("mine.txt"),
              std::string("root"), std::string("root/"), std::string("model/x:y"), std::string("")})
            list += "{\"path\": \"" + p + "\", \"size\": 4}, ";
        put(c.places.folder / "dlss5.json", list + "{\"path\": 7}, 5, {\"path\": \"model/CC_SILVER_AARDWOLD.bin\"}]}");
        const RemoveMadeReport r = remove_made(Made::kDlss5, c.places);
        check(r.problems.empty(), "no problem");
        check(there(c.top / "outside.txt") && there(c.data / "characters/a.txt") && there(c.places.folder / "mine.txt"),
              "nothing outside, nothing of the player's");
        check(!there(c.places.folder / "model") && !there(c.places.folder / "libttt2_nr.so"), "ours is gone");
    }
    {
        Case c = dlss5(root, "links inside");
        // (model and a shader folder moved to another drive by the player, the shaders' files with the listed names.)
        const fs::path away = c.top / "away";
        fs::create_directories(away);
        fs::rename(c.places.folder / "model", away / "model");
        fs::rename(c.places.folder / "root/dlssnr-amd/shaders/runtime", away / "runtime");
        put(away / "engine/keep.txt");
        put(away / "build/keep.txt");
        fs::remove_all(c.places.cache / "engine");
        if (link_folder(away / "model", c.places.folder / "model") &&
            link_folder(away / "runtime", c.places.folder / "root/dlssnr-amd/shaders/runtime") &&
            link_folder(away / "engine", c.places.cache / "engine") &&
            link_folder(away / "build", c.places.work / "build-ab_c1234/engine/a/away")) {
            check(made_bytes(Made::kDlss5, c.places) < 1000, "what is behind a link is not freed");
            const RemoveMadeReport r = remove_made(Made::kDlss5, c.places);
            check(r.problems.empty() && r.left.empty(), "removed");
            check_clean(c);
            for (const char* n : {"model/CC_SILVER_AARDWOLD.bin", "runtime/r.spv", "engine/keep.txt", "build/keep.txt"})
                check(there(away / n), std::string("behind a link, kept: ") + n);
        } else {
            std::printf("(no links to folders here: that part is not tested)\n");
        }
    }
    {
        Case c = dlss5(root, "the folder a link");
        const fs::path away = c.top / "away";
        fs::rename(c.places.folder, away);
        put(c.top / "beside.txt");
        if (link_folder(away, c.places.folder)) {
            const RemoveMadeReport r = remove_made(Made::kDlss5, c.places);
            check(r.changed && r.problems.empty() && r.left.empty(), "removed");
            check_clean(c);
            std::error_code ec;
            check(!there(away) || fs::is_empty(away, ec), "its place emptied"); // (Windows: the empty folder may stay)
            check(there(c.top / "beside.txt"), "nothing beside it");
        }
    }
    {
        // (TTT2_DLSS5_DIR may end in a separator.)
        Case c = dlss5(root, "a separator at the end");
        put(c.data / ".dlss5-0a1b2c3d/libttt2_nr.so");
        MadePlaces p = c.places;
        p.folder /= "";
        const RemoveMadeReport r = remove_made(Made::kDlss5, p);
        check(r.changed && r.problems.empty() && r.left.empty(), "removed");
        check_clean(c);
        check(!there(c.data / ".dlss5-0a1b2c3d"), "a half-made one too");
    }
    in_use(root);
    {
        Case c = dlss5(root, "left by killed runs");
        fs::create_directories(c.data / ".dlss5-old-abcd_123");
        fs::copy(c.places.folder, c.data / ".dlss5-old-abcd_123/dlss5", fs::copy_options::recursive);
        put(c.data / ".dlss5-0a1b2c3d/root/dlssnr-amd/shaders/g_b.spv");
        put(c.data / ".dlss5-zzzzzzzz/mine.txt");
        const RemoveMadeReport r = remove_made(Made::kDlss5, c.places);
        check(r.problems.empty() && r.left.empty(), "removed");
        check_clean(c);
        check(!there(c.data / ".dlss5-old-abcd_123") && !there(c.data / ".dlss5-0a1b2c3d"), "half-made ones too");
        check(there(c.data / ".dlss5-zzzzzzzz/mine.txt"), "but nothing of the player's in one");
    }
    {
        g_current = "fsr4";
        const fs::path top = root / "fsr4";
        fs::remove_all(top);
        const MadePlaces p = {top / "data/fsr4", top / "cache/fsr4", {}};
        for (const char* n : {"libffx_vk_linux.so", "bridge.ini", "amd_fidelityfx_loader_vk.dll",
                              "amd_fidelityfx_upscaler_vk.dll", "AMD-FidelityFX-SDK-license.md", "ffx-vk-linux-LICENSE"})
            put(p.folder / n);
        put(p.work / "downloads/0123456789abcdef-amd_fidelityfx_loader_vk.dll");
        put(p.work / "downloads/0123456789abcdef-x.tar.gz.part");
        put(p.work / "build-00000000/old/libffx_vk_linux.so");
        put(p.work / "lock");
        put(top / "data/.fsr4-00000000/bridge.ini");
        put(top / "data/dlss5/dlss5.json");
        check(made_there(Made::kFsr4, p.folder) && !made_there(Made::kDlss5, p.folder), "there");
        check(made_bytes(Made::kFsr4, p) == 11 * 4, "bytes");
        const RemoveMadeReport r = remove_made(Made::kFsr4, p);
        check(r.changed && r.problems.empty() && r.left.empty(), "removed");
        check(!there(p.folder) && !there(p.work) && !there(top / "data/.fsr4-00000000"), "all of it");
        check(there(top / "data/dlss5/dlss5.json"), "Neural Rendering's stay");
        // Damaged: one file of it is enough, and one of the player's stays.
        put(p.folder / "bridge.ini");
        put(p.folder / "mine.dll");
        check(made_there(Made::kFsr4, p.folder), "damaged, but there");
        check(remove_made(Made::kFsr4, p).left == std::vector<std::string>{"mine.dll"} && there(p.folder / "mine.dll"),
              "the player's stays");
        check(!made_there(Made::kFsr4, p.folder), "no longer there");
    }
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 2) return std::fprintf(stderr, "usage: launcher_made_files_test DIR\n"), 2;
    const fs::path root = fs::absolute(utf8_path(argv[1])) / "made-files-test";
    fs::remove_all(root);
    run(root);
    fs::remove_all(root);
    std::printf("made files: %d checks, %d failed\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
