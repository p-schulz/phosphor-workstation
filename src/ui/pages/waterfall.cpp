#include "ui/pages/waterfall.h"

#include <algorithm>
#include <array>
#include <climits>
#include <cmath>
#include <cstdlib>
#include <numbers>
#include <vector>

#include "gfx/palette.h"
#include "ui/layout.h"

namespace phos::ui::wave {

namespace {

// Where point i of row r with value v lands. The floor is a square plate with coordinates
// a (across, the wave) and b (into the depth), both -0.5..0.5 about its centre; the untouched
// oblique view puts a along (width, 0) and b along (dx, -dy) x (rows - 1). Turning rotates (a, b)
// before that projection, then the plate is scaled and moved to stay inside the area.
class Projection {
public:
    Projection(gfx::Rect area, int rows, int points, const WaterfallView& view)
        : rows_(rows), points_(points), amp_(view.amp), dx_(view.dx), dy_(view.dy), ox_(area.x),
          width_(area.w - view.dx * (rows - 1)), base_y_(area.y + area.h - view.amp - 2),
          straight_(view.turn_deg == 0.0) {
        if (straight_) {
            return;
        }
        const double t = view.turn_deg * std::numbers::pi / 180.0;
        const double c = std::cos(t);
        const double s = std::sin(t);
        const double depth_x = view.dx * (rows - 1);
        const double depth_y = view.dy * (rows - 1);
        // a' = a c - b s, b' = a s + b c; x = a' width + b' depth_x, y = -b' depth_y.
        ax_ = width_ * c + depth_x * s;
        bx_ = depth_x * c - width_ * s;
        ay_ = -depth_y * s;
        by_ = -depth_y * c;
        const double half_w = 0.5 * (std::abs(ax_) + std::abs(bx_));
        const double half_h = 0.5 * (std::abs(ay_) + std::abs(by_));
        const double top = area.y + view.amp; // the floor stays in [top, base_y], the waves around it
        double k = 1.0;
        if (half_w > 0.0) {
            k = std::min(k, 0.5 * (area.w - 1) / half_w); // pixel columns area.x .. area.x + w - 1
        }
        if (half_h > 0.0) {
            k = std::min(k, 0.5 * (base_y_ - top) / half_h);
        }
        ax_ *= k;
        bx_ *= k;
        ay_ *= k;
        by_ *= k;
        cx_ = area.x + 0.5 * (area.w - 1);
        // Keep the untouched view's height where it fits, so a small turn does not jump.
        cy_ = std::clamp(base_y_ - 0.5 * depth_y, top + half_h * k, base_y_ - half_h * k);
    }

    gfx::Point at(int r, int i, float v) const {
        if (straight_) { // exactly the plain oblique view
            const double ox = ox_ + dx_ * r;
            const double oy = base_y_ - dy_ * r;
            return gfx::Point{static_cast<int>(ox + width_ * i / (points_ - 1)), static_cast<int>(oy - v * amp_)};
        }
        const double a = static_cast<double>(i) / (points_ - 1) - 0.5;
        const double b = rows_ > 1 ? static_cast<double>(r) / (rows_ - 1) - 0.5 : 0.0;
        return gfx::Point{static_cast<int>(std::lround(cx_ + a * ax_ + b * bx_)),
                          static_cast<int>(std::lround(cy_ + a * ay_ + b * by_ - v * amp_))};
    }

    // Front-to-back order for the floating horizon. At a fixed canvas column, a later row lies
    // deeper exactly when the rows run left to right (dx/da > 0); turned past edge-on they run
    // right to left and the last row is the front one.
    bool back_row_first() const { return !straight_ && ax_ < 0.0; }

private:
    int rows_;
    int points_;
    double amp_;
    double dx_;
    double dy_;
    double ox_;
    double width_;
    double base_y_;
    bool straight_;
    double ax_ = 0.0, bx_ = 0.0, ay_ = 0.0, by_ = 0.0; // canvas px per unit of a and b
    double cx_ = 0.0, cy_ = 0.0;                       // the floor centre
};

} // namespace

void waterfall(gfx::Canvas& c, gfx::Rect area, int rows, int points, const WaterfallView& view,
               const std::function<float(int, int)>& value, const std::function<std::uint8_t(int)>& ink,
               int highlight) {
    if (rows <= 0 || points <= 1) {
        return;
    }
    const Projection proj(area, rows, points, view);
    // horizon[x]: the highest pixel (smallest y) drawn so far in column x; top[x] the current row's.
    std::array<int, kCanvasW> horizon{};
    std::array<int, kCanvasW> top{};
    horizon.fill(INT_MAX);
    std::vector<gfx::Point> line(static_cast<std::size_t>(points));
    auto project = [&](int r) {
        for (int i = 0; i < points; ++i) {
            line[static_cast<std::size_t>(i)] = proj.at(r, i, value(r, i));
        }
    };
    for (int n = 0; n < rows; ++n) { // front to back
        const int r = proj.back_row_first() ? rows - 1 - n : n;
        project(r);
        const std::uint8_t row_ink = ink(r);
        if (!view.hidden) {
            c.polyline(line, row_ink);
            continue;
        }
        top.fill(INT_MAX);
        auto plot = [&](int x, int y) {
            if (x < 0 || x >= kCanvasW) {
                return;
            }
            const auto ix = static_cast<std::size_t>(x);
            if (y < horizon[ix]) {
                c.set(x, y, row_ink);
            }
            top[ix] = std::min(top[ix], y);
        };
        for (std::size_t i = 1; i < line.size(); ++i) { // Bresenham, as Canvas::line
            int x0 = line[i - 1].x;
            int y0 = line[i - 1].y;
            const int x1 = line[i].x;
            const int y1 = line[i].y;
            const int sx = x0 < x1 ? 1 : -1;
            const int sy = y0 < y1 ? 1 : -1;
            const int ddx = std::abs(x1 - x0);
            const int ddy = -std::abs(y1 - y0);
            int err = ddx + ddy;
            while (true) {
                plot(x0, y0);
                if (x0 == x1 && y0 == y1) {
                    break;
                }
                const int e2 = 2 * err;
                if (e2 >= ddy) {
                    err += ddy;
                    x0 += sx;
                }
                if (e2 <= ddx) {
                    err += ddx;
                    y0 += sy;
                }
            }
        }
        for (std::size_t x = 0; x < horizon.size(); ++x) {
            horizon[x] = std::min(horizon[x], top[x]);
        }
    }
    if (highlight >= 0 && highlight < rows) { // the playhead: whole, over the surface
        project(highlight);
        // A dark band cut through the surface either side, then the line 2 px thick: the playhead
        // ink alone is too close to the surface's own (bright green, or magenta in the COLOR ramp).
        auto shifted = [&](int dy) {
            std::vector<gfx::Point> s(line);
            for (gfx::Point& p : s) {
                p.y += dy;
            }
            return s;
        };
        for (const int dy : {-3, -2, 2, 3}) {
            c.polyline(shifted(dy), gfx::kInkBg);
        }
        c.polyline(shifted(-1), gfx::kInkCursor);
        c.polyline(line, gfx::kInkCursor);
    }
}

} // namespace phos::ui::wave
