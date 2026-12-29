#pragma once

#include "WalkCamera.h"

#include "engine/TonnetzPreview.h"

#include "core/gfx/Canvas.h"

// Draws the Walk View: the Tonnetz grid with the current chord, the Trail, and an arrow from
// the current note to each Next Note.
class TonnetzPainter {
public:
    // Draws the view into the panel at (x, y), w by h pixels, moving the camera as the walk asks.
    // The grid lines may run past the panel's edges: the caller clears around it before drawing
    // anything beside it. caption, if any, goes in the panel's bottom-left corner.
    static void drawWalk(Canvas &canvas, int x, int y, int w, int h, const TonnetzPreview::Result &view,
        WalkCamera &camera, const char *caption = nullptr);
};
