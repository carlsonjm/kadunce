/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once

#include <core/rendertarget.h>
#include <core/renderviewport.h>
#include <effect/effectwindow.h>
#include <opengl/glframebuffer.h>
#include <opengl/gltexture.h>

#include <QRectF>
#include <QSize>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <functional>
#include <vector>

namespace Kadunce
{
// Whether an application has drawn into part of its window, read from the
// window's own picture there. Asked for a larger size, an application's first
// pictures can hold its old contents in a corner and nothing but one flat
// colour in the room it was given; until that room shows more than one
// colour, the picture it had is the better one to show.
struct RegionProbe
{
    // Rows and columns of the reading with more than one colour in them.
    int rows = 0, variedRows = 0, columns = 0, variedColumns = 0;

    [[nodiscard]] bool drawn() const
    {
        const auto enough = [](int varied, int of) { return of > 0 && varied >= std::max(1, int(std::ceil(of * 0.15))); };
        return enough(variedRows, rows) || enough(variedColumns, columns);
    }

    // `area` is in the display's logical coordinates; `draw` paints the
    // window into the target and viewport given.
    static RegionProbe read(const QRectF &area,
        const std::function<void(const KWin::RenderTarget &, const KWin::RenderViewport &)> &draw)
    {
        RegionProbe probe;
        if (area.width() < 1.0 || area.height() < 1.0) return probe;
        // Small, in the shape of the area: a few dozen samples along each side.
        constexpr int Most = 96, Least = 4;
        const double ratio = area.width() / area.height();
        const QSize size = ratio >= 1.0
            ? QSize(Most, std::clamp(int(std::lround(Most / ratio)), Least, Most))
            : QSize(std::clamp(int(std::lround(Most * ratio)), Least, Most), Most);
        auto texture = KWin::GLTexture::allocate(GL_RGBA8, size);
        if (!texture) return probe;
        std::vector<unsigned char> pixels(size_t(size.width()) * size_t(size.height()) * 4, 0);
        {
            KWin::GLFramebuffer framebuffer(texture.get());
            KWin::RenderTarget target(&framebuffer);
            KWin::RenderViewport viewport(KWin::RectF(area), double(size.width()) / area.width(), target, QPoint());
            KWin::GLFramebuffer::pushFramebuffer(&framebuffer);
            glClearColor(0.0, 0.0, 0.0, 0.0);
            glClear(GL_COLOR_BUFFER_BIT);
            draw(target, viewport);
            glPixelStorei(GL_PACK_ALIGNMENT, 4);
            glReadPixels(0, 0, size.width(), size.height(), GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
            KWin::GLFramebuffer::popFramebuffer();
        }
        const auto at = [&](int x, int y) { return pixels.data() + (size_t(y) * size_t(size.width()) + size_t(x)) * 4; };
        const auto differ = [](const unsigned char *a, const unsigned char *b) {
            return std::abs(a[0] - b[0]) + std::abs(a[1] - b[1]) + std::abs(a[2] - b[2]) + std::abs(a[3] - b[3]) > 24;
        };
        probe.rows = size.height();
        probe.columns = size.width();
        for (int y = 0; y < size.height(); ++y)
            for (int x = 1; x < size.width(); ++x)
                if (differ(at(x, y), at(0, y))) { ++probe.variedRows; break; }
        for (int x = 0; x < size.width(); ++x)
            for (int y = 1; y < size.height(); ++y)
                if (differ(at(x, y), at(x, 0))) { ++probe.variedColumns; break; }
        return probe;
    }
};
} // namespace Kadunce
