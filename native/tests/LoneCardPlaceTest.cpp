/* SPDX-License-Identifier: GPL-2.0-or-later */
// A card standing alone on Connected has a place of its own, width and height
// (CARD-LIFECYCLE.md §11). Each case is a gesture from INPUT.md and the place
// the card should stand in afterwards.
#include "LoneCardPlace.h"

#include <cstdlib>
#include <iostream>

using namespace Kadunce;

namespace {
void require(bool value, const char *message)
{
    if (!value) { std::cerr << message << '\n'; std::exit(1); }
}

bool is(const BentoRect &a, double x, double y, double width, double height)
{
    return loneRectSame(a, {x, y, width, height});
}
} // namespace

int main()
{
    const BentoRect rightHalf{0.5, 0.0, 0.5, 1.0};

    // A bottom edge or a corner drag gives the card a height of its own,
    // kept on the display and never under the window's minimum.
    require(is(loneRectClamped({0.5, 0.0, 0.5, 0.6}, 0.2, 0.2), 0.5, 0.0, 0.5, 0.6),
        "A shorter lone card did not keep its height");
    require(is(loneRectClamped({0.3, 0.0, 0.4, 0.1}, 0.2, 0.3), 0.3, 0.0, 0.4, 0.3),
        "A lone card went under its minimum height");
    require(is(loneRectClamped({0.8, 0.7, 0.5, 0.5}, 0.0, 0.0), 0.5, 0.5, 0.5, 0.5),
        "A lone card was placed off the display");
    require(is(loneRectClamped({0.002, 0.001, 0.5, 0.997}, 0.0, 0.0), 0.0, 0.0, 0.5, 1.0),
        "A lone card a hair from the edges did not meet them");

    // Meta+Shift+Down walks top corner, half, bottom corner; Up walks back,
    // and past the top corner the caller makes the card whole.
    const auto bottom = loneRectStepped(rightHalf, true);
    require(bottom && is(*bottom, 0.5, 0.5, 0.5, 0.5), "Down from the half did not reach the bottom corner");
    require(!loneRectStepped(*bottom, true), "Down went past the bottom corner");
    const auto half = loneRectStepped(*bottom, false);
    require(half && is(*half, 0.5, 0.0, 0.5, 1.0), "Up from the bottom corner did not reach the half");
    const auto top = loneRectStepped(rightHalf, false);
    require(top && is(*top, 0.5, 0.0, 0.5, 0.5), "Up from the half did not reach the top corner");
    require(!loneRectStepped(*top, false), "Up went past the top corner instead of leaving it whole");
    const auto down = loneRectStepped(*top, true);
    require(down && is(*down, 0.5, 0.0, 0.5, 1.0), "Down from the top corner did not reach the half");
    // A card the person gave a height of its own counts as a corner.
    require(loneRowOf({0.0, 0.0, 0.4, 0.7}) == LoneRow::Top && loneRowOf({0.0, 0.4, 0.4, 0.6}) == LoneRow::Bottom,
        "A shortened lone card was not read as standing at its corner");

    // Left and Right: the same place on the other side.
    require(is(loneRectMirrored({0.5, 0.5, 0.5, 0.5}), 0.0, 0.5, 0.5, 0.5),
        "The bottom corner did not cross to the other side");

    // The wheel keeps a side, or the middle between them.
    require(is(loneRectWidened(rightHalf, 0.4), 0.6, 0.0, 0.4, 1.0), "The wheel moved the card off its right side");
    require(is(loneRectWidened({0.0, 0.0, 0.5, 1.0}, 0.4), 0.0, 0.0, 0.4, 1.0), "The wheel moved the card off its left side");
    require(is(loneRectWidened({0.2, 0.0, 0.6, 1.0}, 0.4), 0.3, 0.0, 0.4, 1.0), "The wheel did not keep the middle");

    // Its divider moves one edge; the other stays.
    require(is(loneRectFromEdge(rightHalf, 0.6, true), 0.4, 0.0, 0.6, 1.0), "The divider moved the far edge");
    require(is(loneRectFromEdge({0.0, 0.0, 0.5, 1.0}, 0.6, false), 0.0, 0.0, 0.6, 1.0), "The divider moved the near edge");

    std::cout << "Lone card place checks passed\n";
    return 0;
}
