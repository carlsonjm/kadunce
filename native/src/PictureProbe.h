/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once

#include <core/rendertarget.h>
#include <core/renderviewport.h>
#include <effect/effectwindow.h>
#include <opengl/glframebuffer.h>
#include <opengl/gltexture.h>

#include <QSize>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <functional>
#include <vector>

namespace Kadunce
{
// How much of a window's picture is drawn, read from the window itself: an
// application's first pictures of a new window are empty, whatever it says of
// them. The window is drawn very small and read back row by row.
struct PictureProbe
{
    int rows = 0;
    // Rows with more than one colour in them: an empty picture has none.
    int drawn = 0;

    // `draw` paints the window into the target and viewport given.
    static PictureProbe read(KWin::EffectWindow *window, int across, int downMost,
        const std::function<void(const KWin::RenderTarget &, const KWin::RenderViewport &)> &draw)
    {
        PictureProbe probe;
        if (!window) return probe;
        const KWin::RectF logical = window->frameGeometry();
        if (logical.width() < 1.0 || logical.height() < 1.0 || across < 2) return probe;
        const QSize size(across, std::clamp(int(std::lround(across * logical.height() / logical.width())), 8, downMost));
        auto texture = KWin::GLTexture::allocate(GL_RGBA8, size);
        if (!texture) return probe;
        std::vector<unsigned char> pixels(size_t(size.width()) * size_t(size.height()) * 4, 0);
        {
            KWin::GLFramebuffer framebuffer(texture.get());
            KWin::RenderTarget target(&framebuffer);
            KWin::RenderViewport viewport(logical, double(size.width()) / logical.width(), target, QPoint());
            KWin::GLFramebuffer::pushFramebuffer(&framebuffer);
            glClearColor(0.0, 0.0, 0.0, 0.0);
            glClear(GL_COLOR_BUFFER_BIT);
            draw(target, viewport);
            glPixelStorei(GL_PACK_ALIGNMENT, 4);
            glReadPixels(0, 0, size.width(), size.height(), GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
            KWin::GLFramebuffer::popFramebuffer();
        }
        probe.rows = size.height();
        for (int y = 0; y < size.height(); ++y) {
            const unsigned char *row = pixels.data() + size_t(y) * size_t(size.width()) * 4;
            for (int x = 1; x < size.width(); ++x) {
                const unsigned char *px = row + x * 4;
                if (std::abs(px[0] - row[0]) + std::abs(px[1] - row[1]) + std::abs(px[2] - row[2]) > 24) {
                    ++probe.drawn;
                    break;
                }
            }
        }
        return probe;
    }
};
} // namespace Kadunce
