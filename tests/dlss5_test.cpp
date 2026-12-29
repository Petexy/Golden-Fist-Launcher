// DLSS 5's folder, card and marker file (gpu/dlss5.h): which cards and
// drivers will do and the reason the launcher is told, what of a manifest is
// refused, and that the marker file comes and goes. Files go to a scratch folder.

#include "gpu/dlss5.h"
#include "host/digest.h"

#include <cstdio>
#include <fstream>
#include <span>
#include <string>

namespace {

namespace fs = std::filesystem;
namespace dlss5 = cafe::gpu::dlss5;
using dlss5::Card;
using State = dlss5::Folder::State;

int g_failures = 0;
void check(bool ok, const std::string& what) {
    if (ok) return;
    std::printf("FAIL %s\n", what.c_str());
    ++g_failures;
}

void test_cards() {
    const auto reason = [](uint32_t vendor, uint32_t device, const char* name, Card::Driver kind, const char* driver,
                           const char* missing = "") {
        return std::string(dlss5::judge({vendor, device, name, kind, driver, missing}).reason);
    };
    using D = Card::Driver;
    check(reason(0x1002, 0x7590, "AMD Radeon RX 9060 XT (RADV GFX1200)", D::kMesa, "Mesa 26.3.1-arch1.1") == "ok", "RX 9060 XT, Mesa");
    check(reason(0x1002, 0x7550, "AMD Radeon RX 9070 XT", D::kAmd, "26.12.1 (LLPC)") == "ok", "RX 9070 XT, Windows");
    check(reason(0x1002, 0x7550, "AMD Radeon RX 9070 XT", D::kAmd, "25.10.2 (LLPC)") == "ok", "the first driver that will do");
    check(reason(0x1002, 0x7550, "AMD Radeon RX 9070 XT", D::kAmd, "25.9.1 (LLPC)") == "driver", "25.9.1 is before 25.10.2");
    check(reason(0x1002, 0x7551, "AMD Radeon AI PRO R9700", D::kAmd, "25.Q4 (LLPC)") == "ok", "a PRO driver goes by what it has");
    check(dlss5::judge({0x1002, 0x7550, "", D::kAmd, "25.10.1", "x"}).need == "25.10.2", "the driver needed, Windows");
    check(dlss5::judge({0x1002, 0x7550, "", D::kMesa, "Mesa 25.3.0", "x"}).need == "26.2", "the driver needed, Mesa");
    check(reason(0x1002, 0x7550, "", D::kMesa, "Mesa 26.2.0-rc1") == "ok", "Mesa 26.2");
    check(reason(0x1002, 0x7599, "AMD Radeon RX 9050", D::kAmd, "27.1.1") == "ok", "a later RX 90, by its name");
    check(reason(0x1002, 0x7550, "", D::kMesa, "Mesa 26.3.0", "VK_EXT_shader_float8") == "feature", "an extension missing");
    check(reason(0x1002, 0x7550, "", D::kOther, "", "VK_EXT_shader_float8") == "feature", "an unknown driver without it");
    check(reason(0x1002, 0x7480, "AMD Radeon RX 7600", D::kAmd, "26.12.1") == "architecture", "RDNA 3");
    check(reason(0x1002, 0x4e44, "ATI Radeon 9700", D::kOther, "") == "architecture", "another 9700");
#ifdef _WIN32
    check(reason(0x10de, 0x2882, "NVIDIA GeForce RTX 4060", D::kNvidia, "620.85.02") == "vendor", "NVIDIA on Windows");
#else
    check(reason(0x10de, 0x2882, "NVIDIA GeForce RTX 4060", D::kNvidia, "620.85.02") == "ok", "RTX 4060");
    check(reason(0x10de, 0x2c05, "NVIDIA GeForce RTX 5070 Ti", D::kNvidia, "620.85.02") == "ok", "RTX 5070 Ti");
    check(reason(0x10de, 0x26b1, "NVIDIA RTX 6000 Ada Generation", D::kNvidia, "620.85.02") == "ok", "Ada workstation");
    check(reason(0x10de, 0x2484, "NVIDIA GeForce RTX 3070", D::kNvidia, "620.85.02") == "architecture", "Ampere");
    check(reason(0x10de, 0x1eb1, "Quadro RTX 4000", D::kNvidia, "620.85.02") == "architecture", "Turing");
    check(reason(0x10de, 0x2882, "NVIDIA GeForce RTX 4060", D::kMesa, "Mesa 26.3.0") == "feature", "NVK");
    check(reason(0x10de, 0x2882, "NVIDIA GeForce RTX 4060", D::kNvidia, "1", "VK_NV_cooperative_matrix2") == "feature",
          "an NVIDIA extension missing");
#endif
    check(reason(0x8086, 0xe20b, "Intel Arc B580", D::kMesa, "Mesa 26.3.0") == "vendor", "Intel");
    int v[3];
    check(dlss5::version_of("Mesa 26.3.1-arch1.1", v) && v[0] == 26 && v[1] == 3 && v[2] == 1, "a version in Mesa's text");
    check(dlss5::version_of("25.10", v) && v[1] == 10 && v[2] == 0, "a version of two parts");
    check(!dlss5::version_of("(LLPC)", v), "no version");
    const Card card{0x1002, 0x7480, "A \"7600\"", D::kAmd, "26.12.1", ""};
    const std::string line = dlss5::check_line(card, dlss5::judge(card), "missing", "no\nline", "a \"b\"");
    check(line == "{\"dlss5\": 1, \"ok\": false, \"reason\": \"architecture\", \"gpu\": \"A \\\"7600\\\"\", \"driver\": \"26.12.1\", "
                  "\"need\": \"\", \"folder\": \"missing\", \"text\": \"no line\", \"rays\": 0, \"rays_lack\": \"a \\\"b\\\"\"}", "the probe's line: " + line);
}

fs::path g_folder;

void write(const fs::path& file, const std::string& text) {
    fs::create_directories(file.parent_path());
    std::ofstream(file, std::ios::binary) << text;
}

std::string entry(const std::string& name, const std::string& text) {
    std::string hex;
    for (const uint8_t b : cafe::host::digest<32>(std::span(reinterpret_cast<const uint8_t*>(text.data()), text.size()))) {
        char two[3];
        std::snprintf(two, sizeof two, "%02x", b);
        hex += two;
    }
    return "{\"path\": \"" + name + "\", \"size\": " + std::to_string(text.size()) + ", \"sha256\": \"" + hex + "\"}";
}

void test_folder() {
    const std::string constants = "root/dlssnr-amd/shaders/shader-constants.txt", model = dlss5::kLargeModel;
    const auto manifest = [&](const std::string& files, const std::string& head = "") {
        write(g_folder / dlss5::kManifest,
              "\xEF\xBB\xBF{\"built\": [true, -1.5, null], " +
                  (head.empty() ? "\"format\": 1, \"interface\": 5, \"system\": \"" + std::string(dlss5::kSystem) + "\"" : head) +
                  ", \"engine\": \"abc\", \"plugin\": \"plug.so\", \"files\": [" + files + "]}\n");
        return dlss5::check(g_folder, 5, true);
    };
    fs::remove_all(g_folder);
    check(dlss5::check(g_folder, 5, true).state == State::kMissing, "no folder");
    write(g_folder / "plug.so", "plugin");
    write(g_folder / constants, "constants");
    write(g_folder / model, "model");
    const std::string all = entry("plug.so", "plugin") + "," + entry(constants, "constants") + ", " + entry(model, "model");
    const dlss5::Folder good = manifest(all);
    check(good.state == State::kReady && good.engine == "abc" && good.plugin == g_folder / "plug.so" && good.small_model.empty(),
          "a good folder: " + good.why);
    write(g_folder / dlss5::kSmallModel, "small");
    check(!manifest(all + "," + entry(dlss5::kSmallModel, "small")).small_model.empty(), "with the small model");
    check(manifest(all + "," + entry("root/none", "x")).state == State::kBroken, "a file missing");
    check(manifest(entry("plug.so", "plugin") + "," + entry(constants, "constants")).state == State::kBroken, "the model not listed");
    check(manifest(all + "," + entry("../plug.so", "plugin")).state == State::kBroken, "a path that leaves the folder");
    check(manifest(all + "," + entry("C:/plug.so", "plugin")).state == State::kBroken, "a path with a drive");
    check(manifest(all, "\"format\": 1, \"interface\": 4, \"system\": \"" + std::string(dlss5::kSystem) + "\"").state == State::kInterface,
          "another interface");
    check(manifest(all, "\"format\": 2, \"interface\": 5, \"system\": \"" + std::string(dlss5::kSystem) + "\"").state == State::kBroken,
          "another format");
    check(manifest(all, "\"format\": 1, \"interface\": 5, \"system\": \"beos\"").state == State::kBroken, "another system");
    write(g_folder / "root/shaders/fused_block32.spv", "spv");
    write(g_folder / dlss5::kNvidiaModel, "{}");
    write(g_folder / dlss5::kNvidiaWeights, "weights");
    const std::string nvidia = entry("plug.so", "plugin") + "," + entry("root/shaders/fused_block32.spv", "spv") + "," +
                               entry(dlss5::kNvidiaModel, "{}") + "," + entry(dlss5::kNvidiaWeights, "weights");
    check(manifest(nvidia).state == State::kBroken, "NVIDIA's files are not AMD's");
    const dlss5::Folder green = dlss5::check(g_folder, 5, true, dlss5::Backend::kNvidia);
    check(green.state == State::kReady && green.large_model == g_folder / dlss5::kNvidiaModel && green.small_model.empty(),
          "an NVIDIA folder: " + green.why);
    manifest(all);
    check(dlss5::check(g_folder, 5, true, dlss5::Backend::kNvidia).state == State::kBroken, "AMD's files are not NVIDIA's");
    write(g_folder / model, "Model");
    check(dlss5::check(g_folder, 5, true).state == State::kBroken, "a file changed, its size the same");
    write(g_folder / model, "models");
    check(dlss5::check(g_folder, 5, false).state == State::kBroken, "a file of another size");
    write(g_folder / dlss5::kManifest, "{\"format\": 1, ");
    check(dlss5::check(g_folder, 5, true).state == State::kBroken, "a manifest cut short");
}

void test_marker() {
    check(!dlss5::stopped(g_folder), "no marker file yet");
    dlss5::started(); // (nothing of this run's: nothing happens)
    check(dlss5::starting(g_folder, "text") && dlss5::stopped(g_folder), "written");
    dlss5::started();
    check(!dlss5::stopped(g_folder), "gone again");
    write(g_folder / dlss5::kMarker, "an earlier run's");
    dlss5::started();
    check(dlss5::stopped(g_folder), "an earlier run's stays");
    check(!dlss5::starting(g_folder / "none", "text"), "a folder that is not there");
}

} // namespace

int main() {
    g_folder = fs::current_path() / dlss5::from_utf8("dlss5_test.d/\xC5\xBC\xC3\xB3\xC5\x82w"); // (letters beyond ASCII)
    test_cards();
    test_folder();
    test_marker();
    fs::remove_all(g_folder.parent_path());
    if (g_failures == 0) std::printf("dlss5_test: all passed\n");
    return g_failures != 0;
}
