#pragma once

// The lines the builder (ttt2-build) and the importer (import_character.py
// --progress) print about their progress, and the progress bar they make.
// A line starting with '@' and a known word is the protocol; anything else
// is log text for the user. And the game's last lines, when it stops with
// an error.

#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace launcher {

struct Line {
    enum class Kind { kText, kStep, kProgress, kFolder, kError, kDone, kOk, kAdded, kRemoved, kSkipped, kStandIn };
    Kind kind = Kind::kText;
    std::string word; // kStep: the step's id; kAdded, kRemoved, kSkipped, kStandIn: the fighter; kProgress: the part of
                      // the step it is in, when said ("@progress 412 1203 voice": a fighter's step's), else ""
    std::string text; // kStep, kSkipped, kStandIn: the rest; kFolder: the path; kError: the reason; kText: the line;
                      // kProgress: after the part, how far that part is ("3 8": its third of eight), else ""
    uint64_t done = 0, total = 0;
};

Line parse_line(std::string_view line);

// A task's progress as one bar: where it is, how far (0..1, or below 0 while
// that is unknown), and a detail ("412 of 1,203 files"). A download's steps
// are its text, and its progress in bytes ("1.2 of 2.6 MB"). An import's
// steps are its fighters' (an equal share each), then what the packs share
// ("shared", the rest of the bar, its @progress lines moving through it); a
// remove makes what the packs left share first (most of its bar), then the
// packs go. A fighter's own step says its parts as it goes ("@progress 412
// 1203 voice"): the bar moves through that fighter's share, never back.
class Progress {
public:
    // (kCount: a step's text and "412 of 1,203"; kRemove: an import's lines, of a remove)
    enum class Kind { kBuild, kImport, kDownload, kCount, kRemove };
    explicit Progress(Kind kind) : kind_(kind) {}

    // Fighters' names as the user sees them ("kazumi" -> "Kazumi Mishima").
    void set_names(std::map<std::string, std::string> names) { names_ = std::move(names); }
    // The fighters of an import that are added already: their step says "Updating Kazumi Mishima".
    void set_updating(std::vector<std::string> names) { updating_ = std::move(names); }

    // Whether the line changed what the bar shows.
    bool feed(const Line& line);

    const std::string& step() const { return step_; }
    const std::string& detail() const { return detail_; }
    double fraction() const { return fraction_; }
    // The step's id ("shared", "fighter", "compile"; empty before the first).
    const std::string& step_id() const { return step_id_; }
    // How far the step itself is (0..1, from its @progress lines), below 0 while unknown.
    double step_fraction() const { return step_part_; }
    // A fighter's step: the part it is in, in the launcher's language ("Voice", "Outfits · 3 of 8"), else "".
    const std::string& phase() const { return phase_; }

private:
    void build_step(const Line& line);
    void import_step(const Line& line);
    std::string name(const std::string& fighter) const;

    Kind kind_;
    std::map<std::string, std::string> names_;
    std::vector<std::string> updating_;
    std::string step_id_, step_, detail_, phase_;
    std::string fighters_of_; // (a fighter's step of several: "2 of 3")
    double fraction_ = -1, step_start_ = 0, step_weight_ = 0, step_part_ = -1;
    bool fighters_ = false, removed_ = false; // (an import's fighter steps seen; a remove's packs gone)
    double fighters_share_ = 1;               // (an import's: the fighters' share of the bar)
};

// What the game said last in its output (the end of its log is enough), to
// show why it stopped: up to `count` lines in their order, without blank
// lines, the indented ones (registers and return addresses after a crash's
// reason, an X error's details) and its reports of frame rates and
// presentation every 10 s.
std::vector<std::string> last_words(std::string_view output, size_t count);

// A fraction (0..1) as the whole percent every place shows it (the task strip, its panel, the quit question): rounded
// down, so 100 only once it is done.
int percent(double fraction);

// "1,203" and "4.2 GB".
std::string thousands(uint64_t n);
std::string gigabytes(uint64_t bytes);

} // namespace launcher
