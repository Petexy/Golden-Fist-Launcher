// The coats, jackets and skirts of added fighters, moved by the port (coat.h:
// why, and how).
//
// A fighter's spring file (.mop: the bones that swing, in chains, and what
// they touch) is taken in by sub_046AF344 (r3 the holder, r4 the file). The
// importer writes a block after the title's own data, which the title never
// looks for: the title's numbers for the chains stay in front of it, and a
// game that does not know the block swings them.
//
// Every 60th of a second sub_03905360 (r3 a fighter's springs: +228 how many
// links, +232 the links, 608 bytes each, +248 how high the floor lies: no
// link's end goes below it) moves the links one after another.
// A link: +112 its length (mm), +468 the body part it belongs to, +476 its
// bone's number (OPT) and, in the top byte, the slot of the worn piece it came
// with (0: the body's own), +488 its bone's record in the part's skeleton, +496
// the matrix of the bone it hangs from, +592 whether it swings (0: left as it
// is). A skeleton's records lie one after another, 144 bytes each: +64 the
// bone's place in the world (its axes X, Y, Z and its position, a row of four
// floats each), +128 the skeleton, +132 the bone's index (upper half). So
// before the title's step the chains of a coat are placed here and left out of
// the step; what hangs on them (a buckle, a badge) then follows them there.
//
// A coat is known by its links' numbers and lengths. A piece that has only
// some of its chains has the coat of those. Where a worn piece brings a chain
// the body has too, the piece's is the one that is drawn (its bones come after
// the body's), and the body's is left to the title.
//
// TTT2_TRACE_COAT=1 logs the coats read and found; TTT2_TEST_COAT=0 leaves
// them to the title.

#include "title/coat.h"

#include "cafe/ppc_ops.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <vector>

namespace {
using namespace cafe;
namespace coat = cafe::title::coat;

constexpr uint32_t kFileLinks = 0x20, kFileFirst = 48, kFileLink = 0x60, kFilePairs = 0x34, kFileTies = 0x38, kFileCapsule = 0x50, kFilePair = 16,
                   kFileTie = 52;
constexpr uint32_t kLinks = 228, kLinkList = 232, kFloor = 248, kLinkSize = 608;
constexpr uint32_t kLength = 112, kPart = 468, kNumber = 476, kRecord = 488, kParent = 496, kSwings = 592; // (a link's)

constexpr uint32_t kRecordSize = 144, kWorld = 64, kSkeleton = 128, kIndex = 132;
constexpr uint32_t kMostLinks = 1000, kMostBones = 1000;
constexpr size_t kMostCoats = 64, kMostFighters = 32;
constexpr float kSame = 0.5f; // mm: a link's length as the file has it and between its joints

bool on() {
    static const bool v = [] { const char* e = std::getenv("TTT2_TEST_COAT"); return e == nullptr || std::strcmp(e, "0") != 0; }();
    return v;
}
bool trace() {
    static const bool v = [] { const char* e = std::getenv("TTT2_TRACE_COAT"); return e != nullptr && std::strcmp(e, "0") != 0; }();
    return v;
}

float ldf(const uint8_t* base, uint32_t at) { return std::bit_cast<float>(ppc::ld32(base, at)); }
void stf(uint8_t* base, uint32_t at, float v) { ppc::st32(base, at, std::bit_cast<uint32_t>(v)); }

struct Known {
    std::vector<uint8_t> block;
    coat::Coat coat;
};
// A coat on a fighter: whose links are its chains', and where the bones are it needs.
struct Worn {
    std::unique_ptr<coat::Sheet> sheet;
    std::vector<uint32_t> links;           // the chains' (their addresses), one chain after another
    std::vector<uint32_t> parents, pieces; // the matrices of the bones the chains hang from, and of the body's pieces (two each)
};
struct Fighter {
    uint64_t print = 0; // of its links
    uint64_t used = 0;
    std::vector<Worn> worn;
};

std::mutex g_lock; // the coats known, the fighters
std::deque<std::shared_ptr<const Known>> g_known;
std::map<uint32_t, std::shared_ptr<Fighter>> g_fighters; // by their springs' address
uint64_t g_calls = 0;

void take_in(const uint8_t* base, uint32_t file) {
    const uint32_t links = ppc::ld32(base, file + kFileLinks);
    if (links == 0 || links > kMostLinks) return;
    uint32_t pairs = 0, ties = 0;
    for (uint32_t i = 0; i < links; ++i) {
        const uint32_t at = file + kFileFirst + kFileLink * i;
        pairs += ppc::ld32(base, at + kFilePairs), ties += ppc::ld32(base, at + kFileTies);
    }
    uint32_t at = file + kFileFirst + kFileLink * links;
    const uint32_t capsules = ppc::ld32(base, at);
    if (capsules > kMostLinks || pairs > 1u << 16 || ties > 1u << 16) return;
    at += 16 + kFileCapsule * capsules + kFilePair * pairs + kFileTie * ties;
    const uint32_t size = coat::block_size({base + at, 12});
    if (size == 0) return;
    std::vector<uint8_t> block(base + at, base + at + size);
    const std::lock_guard lock(g_lock);
    for (auto k = g_known.begin(); k != g_known.end(); ++k)
        if ((*k)->block == block) { // (the newest first)
            std::rotate(g_known.begin(), k, k + 1);
            return;
        }
    auto c = coat::read(block);
    if (trace()) std::fprintf(stderr, "[coat] a coat of %zu chains, %u bytes%s\n", c ? c->chains.size() : 0, size, c ? "" : ": not read");
    if (!c) return;
    g_known.push_front(std::make_shared<const Known>(Known{std::move(block), std::move(*c)}));
    if (g_known.size() > kMostCoats) g_known.pop_back();
}

// The matrix of a skeleton's bone, from one of its bones' records; 0 when it has none of that index.
uint32_t matrix_of(const uint8_t* base, uint32_t record, uint32_t bone) {
    const uint32_t index = ppc::ld32(base, record + kIndex) >> 16;
    if (index > kMostBones || bone > kMostBones) return 0;
    const uint32_t at = record + (bone - index) * kRecordSize;
    return ppc::ld32(base, at + kSkeleton) == ppc::ld32(base, record + kSkeleton) && ppc::ld32(base, at + kIndex) >> 16 == bone ? at + kWorld : 0;
}

// The chains of `known` among a piece's links.
std::unique_ptr<Worn> wear(const uint8_t* base, const Known& known, const coat::Links& links) {
    auto w = std::make_unique<Worn>();
    std::vector<bool> kept;
    size_t chains = 0;
    for (const coat::Chain& c : known.coat.chains) {
        std::vector<uint32_t> own;
        for (size_t j = 0; j < c.links.size(); ++j) {
            const auto l = links.find(c.links[j].number);
            if (l == links.end()) break;
            if (j + 1 < c.links.size() && std::fabs(ldf(base, l->second + kLength) - coat::length(c.links[j + 1].bind.at - c.links[j].bind.at)) > kSame) break;
            own.push_back(l->second);
        }
        kept.push_back(own.size() == c.links.size());
        if (!kept.back()) continue;
        ++chains;
        w->links.insert(w->links.end(), own.begin(), own.end());
        w->parents.push_back(ppc::ld32(base, own[0] + kParent));
    }
    if (chains == 0) return nullptr;
    coat::Coat c = coat::with_chains(known.coat, kept);
    std::vector<coat::Piece> pieces;
    for (const coat::Piece& p : c.pieces)
        if (const uint32_t record = ppc::ld32(base, w->links[0] + kRecord), a = matrix_of(base, record, p.bones[0]), b = matrix_of(base, record, p.bones[1]);
            a != 0 && b != 0)
            w->pieces.insert(w->pieces.end(), {a, b}), pieces.push_back(p);
    c.pieces = std::move(pieces);
    w->sheet = std::make_unique<coat::Sheet>(std::move(c));
    return w;
}

std::shared_ptr<Fighter> fighter_of(const uint8_t* base, uint32_t springs, uint32_t count, uint32_t list) {
    uint64_t print = 14695981039346656037u;
    const auto add = [&](uint32_t v) { print = (print ^ v) * 1099511628211u; };
    add(list);
    for (uint32_t i = 0; i < count; ++i)
        for (const uint32_t o : {kPart, kNumber, kLength, kRecord}) add(ppc::ld32(base, list + kLinkSize * i + o));
    const std::lock_guard lock(g_lock);
    if (g_known.empty()) return nullptr;
    auto& f = g_fighters[springs];
    ++g_calls;
    if (f == nullptr || f->print != print) {
        f = std::make_shared<Fighter>();
        f->print = print;
        std::vector<coat::Held> held;
        for (uint32_t i = 0; i < count; ++i) {
            const uint32_t at = list + kLinkSize * i;
            held.push_back({ppc::ld32(base, at + kPart), ppc::ld32(base, at + kNumber), at});
        }
        for (const auto& [where, links] : coat::by_piece(held))
            for (const auto& k : g_known)
                if (auto w = wear(base, *k, links)) {
                    if (trace())
                        std::fprintf(stderr, "[coat] springs %08X part %08X slot %u: %zu of %zu chains, %zu links, %zu pieces of the body\n", springs, where[0],
                                     where[1], w->parents.size(), k->coat.chains.size(), w->links.size(), w->pieces.size() / 2);
                    f->worn.push_back(std::move(*w));
                    break;
                }
        while (g_fighters.size() > kMostFighters) { // (long gone ones)
            auto oldest = g_fighters.end();
            for (auto i = g_fighters.begin(); i != g_fighters.end(); ++i)
                if (i->second != f && (oldest == g_fighters.end() || i->second->used < oldest->second->used)) oldest = i;
            g_fighters.erase(oldest);
        }
    }
    f->used = g_calls;
    return f;
}

coat::Frame frame_at(const uint8_t* base, uint32_t at) {
    const auto row = [&](uint32_t r) { return coat::Vec{ldf(base, at + 16 * r), ldf(base, at + 16 * r + 4), ldf(base, at + 16 * r + 8)}; };
    return {row(0), row(1), row(2), row(3)};
}

bool move(uint8_t* base, Worn& w, float floor) {
    // (a fighter drawn at another size: the cloth moves at its own, and is as much bigger or smaller)
    const float size = coat::length(frame_at(base, w.parents[0]).x), back = size > 1e-3f ? 1 / size : 1.0f;
    const auto bone = [&](uint32_t at) {
        coat::Frame f = frame_at(base, at);
        return coat::Frame{coat::unit(f.x), coat::unit(f.y), coat::unit(f.z), f.at * back};
    };
    static thread_local std::vector<coat::Frame> parents, pieces, out;
    parents.clear(), pieces.clear();
    for (const uint32_t at : w.parents) parents.push_back(bone(at));
    for (const uint32_t at : w.pieces) pieces.push_back(bone(at));
    w.sheet->step(parents, pieces, out, std::fabs(floor) < 1e6f ? floor * back : coat::Sheet::kNoFloor);
    for (size_t i = 0; i < out.size(); ++i) {
        const uint32_t at = ppc::ld32(base, w.links[i] + kRecord) + kWorld;
        const coat::Vec rows[4] = {out[i].x * size, out[i].y * size, out[i].z * size, out[i].at * size};
        for (uint32_t r = 0; r < 4; ++r) stf(base, at + 16 * r, rows[r].x), stf(base, at + 16 * r + 4, rows[r].y), stf(base, at + 16 * r + 8, rows[r].z);
    }
    return !out.empty();
}
} // namespace

PPC_FUNC(sub_046AF344_orig);
PPC_FUNC(sub_046AF344) {
    if (on()) take_in(base, ctx.r[4]);
    sub_046AF344_orig(ctx, base);
}

PPC_FUNC(sub_03905360_orig);
PPC_FUNC(sub_03905360) {
    const uint32_t springs = ctx.r[3], count = ppc::ld32(base, springs + kLinks), list = ppc::ld32(base, springs + kLinkList);
    std::shared_ptr<Fighter> f;
    if (on() && ppc::ld32(base, springs + 288) >> 31 == 0 && count > 0 && count <= kMostLinks && list != 0) f = fighter_of(base, springs, count, list);
    if (f == nullptr || f->worn.empty()) {
        sub_03905360_orig(ctx, base);
        return;
    }
    std::vector<std::pair<uint32_t, uint32_t>> still;
    for (Worn& w : f->worn) {
        if (!move(base, w, ldf(base, springs + kFloor))) continue; // (as the title has it then)
        for (const uint32_t at : w.links) still.emplace_back(at + kSwings, ppc::ld32(base, at + kSwings)), ppc::st32(base, at + kSwings, 0);
    }
    sub_03905360_orig(ctx, base);
    for (const auto& [at, was] : still) ppc::st32(base, at, was);
}
