#include "UnitTest.h"

#include "apps/sequencer/ui/painters/WalkCamera.h"

#include <vector>

typedef WalkCamera::Spot Spot;

static const int Width = 126;   // the STEPS page panel
static const int Height = 44;

static bool insideMargins(const WalkCamera &camera, Spot spot) {
    int x = camera.x(spot.i, spot.k);
    int y = camera.y(spot.k);
    return x >= WalkCamera::MarginX && x <= Width - 1 - WalkCamera::MarginX &&
           y >= WalkCamera::MarginY && y <= Height - 1 - WalkCamera::MarginY;
}

static bool onPanel(const WalkCamera &camera, Spot spot) {
    int x = camera.x(spot.i, spot.k);
    int y = camera.y(spot.k);
    return x >= 0 && x < Width && y >= 0 && y < Height;
}

static void follow(WalkCamera &camera, Spot current, std::vector<Spot> next, std::vector<Spot> trail) {
    camera.follow(Width, Height, current, next.data(), int(next.size()), trail.data(), int(trail.size()));
}

UNIT_TEST("WalkCamera") {

    CASE("the first frame centres the Trail, the current note and the Next Note") {
        WalkCamera camera;
        std::vector<Spot> trail = { { -1, 0 }, { -1, 1 }, { -2, 1 } };
        follow(camera, { 0, 0 }, { { 1, 0 } }, trail);
        // spots run from x = -2 * 26 + 13 = -39 to 26, and y from -11 to 0, in grid pixels
        int left = camera.x(-2, 1), right = camera.x(1, 0);
        int top = camera.y(1), bottom = camera.y(0);
        expectTrue(left + right >= Width - 2 && left + right <= Width, "not centred across");
        expectTrue(top + bottom >= Height - 2 && top + bottom <= Height, "not centred up and down");
    }

    CASE("the grid holds still while the walk stays inside the margins") {
        WalkCamera camera;
        follow(camera, { 0, 0 }, { { 0, 1 } }, {});
        int x0 = camera.x(0, 0), y0 = camera.y(0);
        follow(camera, { 0, 1 }, { { 1, 0 } }, { { 0, 0 } });
        follow(camera, { 1, 0 }, { { 0, 1 } }, { { 0, 1 }, { 0, 0 } });
        expectEqual(camera.x(0, 0), x0, "the grid moved across");
        expectEqual(camera.y(0), y0, "the grid moved up or down");
    }

    CASE("it jumps when the current note crosses a margin, and frames everything that fits") {
        WalkCamera camera;
        follow(camera, { 0, 0 }, {}, {});
        int x0 = camera.x(0, 0);
        // walk right until the current note is past the right margin
        std::vector<Spot> trail;
        Spot current = { 0, 0 };
        for (int step = 0; step < 4; ++step) {
            trail.insert(trail.begin(), current);
            if (trail.size() > 6) {
                trail.pop_back();
            }
            current.i += 1;
            follow(camera, current, {}, trail);
            expectTrue(insideMargins(camera, current), "the current note is past a margin");
        }
        expectTrue(camera.x(0, 0) != x0, "the grid never jumped");
        for (auto spot : trail) {
            expectTrue(onPanel(camera, spot), "a Trail note is off the panel");
        }
    }

    CASE("it jumps when a Next Note crosses a margin, a later ratchet hit included") {
        WalkCamera camera;
        follow(camera, { 0, 0 }, {}, {});
        int x0 = camera.x(0, 0);
        int y0 = camera.y(0);
        // the first hit goes up a row, still inside; the second, a row further up, is past the top margin
        follow(camera, { 0, 0 }, { { 0, 1 }, { 0, 2 } }, {});
        expectTrue(camera.x(0, 0) != x0 || camera.y(0) != y0, "the grid did not jump");
        expectTrue(insideMargins(camera, { 0, 2 }), "the second hit is past a margin");
        expectTrue(insideMargins(camera, { 0, 0 }), "the current note is past a margin");
    }

    CASE("when everything doesn't fit, the current and Next Notes do, and the oldest Trail notes run off") {
        WalkCamera camera;
        std::vector<Spot> trail = { { -1, 0 }, { -2, 0 }, { -3, 0 }, { -4, 0 }, { -5, 0 }, { -6, 0 } };
        follow(camera, { 0, 0 }, { { 1, 0 } }, trail);
        expectTrue(insideMargins(camera, { 0, 0 }), "the current note is past a margin");
        expectTrue(insideMargins(camera, { 1, 0 }), "the Next Note is past a margin");
        expectFalse(onPanel(camera, { -6, 0 }), "the oldest Trail note should run off");
    }

    CASE("reset frames afresh") {
        WalkCamera camera;
        follow(camera, { 0, 0 }, { { 1, 0 } }, {});
        follow(camera, { 1, 0 }, { { 1, 1 } }, { { 0, 0 } });
        int x0 = camera.x(0, 0);
        camera.reset();
        follow(camera, { 1, 0 }, { { 1, 1 } }, { { 0, 0 } });
        expectTrue(camera.x(0, 0) != x0, "reset did not frame afresh");
    }

}
