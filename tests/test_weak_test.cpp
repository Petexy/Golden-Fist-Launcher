#include "title/test_weak.h"

#include <cstdio>
#include <cstdlib>
#include <initializer_list>

namespace weak = cafe::title::test_weak;

void check(bool ok, const char* message) {
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", message);
        std::exit(1);
    }
}

constexpr uint32_t kFight = 4, kPractice = 21; // (states of a match)

int main() {
    check(weak::parse(nullptr).side == -1, "unset: off");
    check(weak::parse("").side == -1 && weak::parse("2").side == -1 && weak::parse("x").side == -1, "no side: off");
    check(!weak::applies(weak::parse(""), kFight, 7, 170), "off: nobody is weakened");

    const weak::Spec right = weak::parse("1");
    check(right.side == 1 && !right.only_against, "a side");
    check(weak::applies(right, kFight, 7, 170), "in the fight: weakened");
    check(!weak::applies(right, kFight, 7, 1), "at one point already: left alone");
    check(!weak::applies(right, kFight, 7, 0), "knocked out: left alone (not brought back)");
    check(weak::applies(right, kPractice, 7, 170), "in Practice: weakened");
    // The K.O. (5), its replay (6) and what follows, and the next round's start (3): the title sets the next round
    // up in them, with full health and no effects.
    for (uint32_t state : {3u, 5u, 6u, 7u, 8u, 14u})
        check(!weak::applies(right, state, 7, 170), "between rounds: left alone");

    const weak::Spec left = weak::parse("0:42");
    check(left.side == 0 && left.only_against && left.against == 42, "a side and an id");
    check(weak::applies(left, kFight, 42, 200), "against that fighter: weakened");
    check(!weak::applies(left, kFight, 41, 200), "against another: left alone");
    std::puts("test_weak_test: ok");
}
