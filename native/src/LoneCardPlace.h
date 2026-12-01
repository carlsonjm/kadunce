/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once

#include "BentoLayout.h"

#include <algorithm>
#include <cmath>
#include <optional>

namespace Kadunce
{
// CARD-LIFECYCLE.md §11, Connected: a card standing alone has a place of its
// own, width and height, as a window does. Every way of sizing or moving it
// (an edge or corner, its divider, the wheel, the keys) asks for a rectangle
// here, in fractions of the display's work area, and the stage applies the
// answer as it stands. Nothing here reads columns: open room is whatever the
// card leaves.

// `wanted` kept on the display and at least the window's minimum, in
// fractions of the work area. A place within a hair of an edge meets it.
[[nodiscard]] inline BentoRect loneRectClamped(BentoRect wanted, double leastWidth, double leastHeight)
{
    constexpr double Hair = 0.004;
    const auto fit = [](double size, double least) {
        return std::clamp(std::max(size, std::min(least, 1.0)), 0.0, 1.0);
    };
    wanted.width = fit(wanted.width, leastWidth);
    wanted.height = fit(wanted.height, leastHeight);
    if (1.0 - wanted.width < Hair) wanted.width = 1.0;
    if (1.0 - wanted.height < Hair) wanted.height = 1.0;
    wanted.x = std::clamp(wanted.x, 0.0, 1.0 - wanted.width);
    wanted.y = std::clamp(wanted.y, 0.0, 1.0 - wanted.height);
    if (wanted.x < Hair) wanted.x = 0.0;
    if (wanted.y < Hair) wanted.y = 0.0;
    if (1.0 - wanted.width - wanted.x < Hair) wanted.x = 1.0 - wanted.width;
    if (1.0 - wanted.height - wanted.y < Hair) wanted.y = 1.0 - wanted.height;
    return wanted;
}

[[nodiscard]] inline bool loneRectSame(const BentoRect &a, const BentoRect &b)
{
    constexpr double Same = 1e-4;
    return std::abs(a.x - b.x) < Same && std::abs(a.y - b.y) < Same
        && std::abs(a.width - b.width) < Same && std::abs(a.height - b.height) < Same;
}

// Where the card stands in the column of places the keys walk: its top
// corner, its half (the whole height) or its bottom corner.
enum class LoneRow { Top, Half, Bottom };

[[nodiscard]] inline LoneRow loneRowOf(const BentoRect &place)
{
    if (place.height > 0.75) return LoneRow::Half;
    return place.y + place.height / 2.0 < 0.5 ? LoneRow::Top : LoneRow::Bottom;
}

// Meta+Shift+Up and Down on a card standing alone walk top corner, half,
// bottom corner at its own width and side. Nothing past the bottom corner;
// past the top corner the card stands whole, which the caller does.
[[nodiscard]] inline std::optional<BentoRect> loneRectStepped(BentoRect place, bool down)
{
    const LoneRow row = loneRowOf(place);
    if (down) {
        if (row == LoneRow::Bottom) return std::nullopt;
        if (row == LoneRow::Top) { place.y = 0.0; place.height = 1.0; return place; }
        place.y = 0.5; place.height = 0.5;
        return place;
    }
    if (row == LoneRow::Top) return std::nullopt;
    if (row == LoneRow::Bottom) { place.y = 0.0; place.height = 1.0; return place; }
    place.y = 0.0; place.height = 0.5;
    return place;
}

// Meta+Shift+Left and Right: the same place on the other side.
[[nodiscard]] inline BentoRect loneRectMirrored(BentoRect place)
{
    place.x = 1.0 - place.x - place.width;
    return place;
}

// A new width, from the wheel: a card at a side keeps that side, and one
// standing between the sides keeps its middle.
[[nodiscard]] inline BentoRect loneRectWidened(BentoRect place, double width)
{
    constexpr double Hair = 0.004;
    const bool left = place.x < Hair;
    const bool right = place.x + place.width > 1.0 - Hair;
    if (left && !right) { place.width = width; return place; }
    if (right && !left) { place.x = place.x + place.width - width; place.width = width; return place; }
    place.x += (place.width - width) / 2.0;
    place.width = width;
    return place;
}

// A new width from a divider at one of its edges: the other edge stays.
[[nodiscard]] inline BentoRect loneRectFromEdge(BentoRect place, double width, bool dividerOnLeft)
{
    if (dividerOnLeft) place.x = place.x + place.width - width;
    place.width = width;
    return place;
}
} // namespace Kadunce
