// QObject first: Qt defines `emit` as an empty macro, which silently turned
// a callback named `emit` in this header into a no-op in the app.
#include <QObject>

#include "waveform/renderers/allshader/subpixelscroll.h"

#include <gtest/gtest.h>

#include <vector>

namespace {

using allshader::emitCoverageBlend;
using allshader::lerp;
using allshader::subPixelColumnIndexRange;
using allshader::subPixelColumns;

// What a signal renderer puts on screen for one row of pixels: column values
// on the track-fixed grid, blended by the sub-pixel fraction. `columnValue`
// stands in for the per-column reduction of the waveform data.
template<typename F>
std::vector<float> renderRow(double firstVisualFrame, double increment, int length, F columnValue) {
    const auto grid = subPixelColumns(firstVisualFrame, increment);
    std::vector<float> pixels(length);
    for (int x = 0; x < length; ++x) {
        pixels[x] = lerp(columnValue(grid.firstColumn + x),
                columnValue(grid.firstColumn + x + 1),
                grid.fraction);
    }
    return pixels;
}

// A spike: one tall column on a flat floor.
float spike(int column) {
    return column == 100 ? 1.f : 0.f;
}

double centroid(const std::vector<float>& pixels) {
    double sum = 0.0;
    double weighted = 0.0;
    for (size_t x = 0; x < pixels.size(); ++x) {
        sum += pixels[x];
        weighted += pixels[x] * static_cast<double>(x);
    }
    return weighted / sum;
}

TEST(SubPixelScrollTest, WholePixelPositionDrawsColumnsUnblended) {
    // A snapped view (a paused deck) must look exactly as before: no blending.
    for (const double increment : {0.5, 1.0, 3.0, 7.3}) {
        const auto grid = subPixelColumns(42 * increment, increment);
        EXPECT_EQ(42, grid.firstColumn) << increment;
        EXPECT_FLOAT_EQ(0.f, grid.fraction) << increment;
    }
}

TEST(SubPixelScrollTest, NegativePositionsFloorTowardsTheStart) {
    // Before the start of the track (the lead-in) the grid must keep moving
    // in the same direction rather than mirror around 0.
    const auto grid = subPixelColumns(-2.25, 1.0);
    EXPECT_EQ(-3, grid.firstColumn);
    EXPECT_FLOAT_EQ(0.75f, grid.fraction);
}

TEST(SubPixelScrollTest, ASpikeGlidesInsteadOfJumpingAPixel) {
    // Zoomed out: 6 visual frames per pixel. Scroll the view over two pixels
    // in tenths of a pixel; the spike's on-screen position has to follow the
    // view linearly, a tenth of a pixel per step, not stay put and then jump.
    const double increment = 6.0;
    const int length = 200;
    const double start = 50.0 * increment;
    const double first = centroid(renderRow(start, increment, length, spike));
    for (int step = 1; step <= 20; ++step) {
        const double moved = step / 10.0;
        const double c = centroid(renderRow(start + moved * increment, increment, length, spike));
        EXPECT_NEAR(first - moved, c, 1e-4) << "step " << step;
    }
}

TEST(SubPixelScrollTest, ColumnsTileTheDataWithoutGapsOrOverlap) {
    // Each column reduces a fixed slice of the track; consecutive slices must
    // meet exactly, or a peak could be counted twice or dropped as the view
    // moves (the shimmer the fixed grid exists to prevent).
    const int dataSize = 2 * 100000;
    for (const double increment : {1.0, 2.5, 6.0, 13.7}) {
        int prevStop = -1;
        for (int column = 10; column < 2000; ++column) {
            int start;
            int stop;
            subPixelColumnIndexRange(column, increment, dataSize, &start, &stop);
            EXPECT_LT(start, stop);
            if (prevStop >= 0) {
                EXPECT_EQ(prevStop, start) << "increment " << increment << " column " << column;
            }
            prevStop = stop;
        }
    }
}

TEST(SubPixelScrollTest, ColumnsOutsideTheTrackAreEmpty) {
    int start;
    int stop;
    subPixelColumnIndexRange(-10, 4.0, 1000, &start, &stop);
    EXPECT_GE(start, stop);
}

struct Span {
    float top;
    float bottom;
    float colourMix;
    float alpha;
};

std::vector<Span> blend(float topA, float bottomA, float topB, float bottomB, float t) {
    std::vector<Span> spans;
    emitCoverageBlend(topA, bottomA, topB, bottomB, t, [&](float top, float bottom, float mix, float alpha) {
        spans.push_back({top, bottom, mix, alpha});
    });
    return spans;
}

TEST(SubPixelScrollTest, ASpikeKeepsItsFullHeightBetweenPixels) {
    // A tall bar (A, -40..+40 around 0) next to a short one (B, -5..+5). The
    // pixel between them must reach the tall bar's full extent at every
    // fraction, only fading, never shrinking: shrinking is the vertical crawl.
    for (const float t : {0.1f, 0.25f, 0.5f, 0.75f, 0.9f}) {
        const auto spans = blend(-40.f, 40.f, -5.f, 5.f, t);
        float top = 0.f;
        float bottom = 0.f;
        for (const auto& span : spans) {
            top = std::min(top, span.top);
            bottom = std::max(bottom, span.bottom);
        }
        EXPECT_FLOAT_EQ(-40.f, top) << t;
        EXPECT_FLOAT_EQ(40.f, bottom) << t;
    }
}

TEST(SubPixelScrollTest, CoverageAddsUpToEachBarsWeight) {
    // Box filter: every height covered by A counts (1 - t), by B t, so the
    // ink in a pixel is exactly the weighted sum of the two bars.
    const float t = 0.3f;
    const auto spans = blend(-40.f, 12.f, -5.f, 30.f, t);
    float ink = 0.f;
    for (const auto& span : spans) {
        EXPECT_LT(span.top, span.bottom);
        ink += (span.bottom - span.top) * span.alpha;
    }
    // Shared -5..12 is solid; A's extra -40..-5 at 0.7; B's extra 12..30 at 0.3.
    EXPECT_FLOAT_EQ(17.f + 35.f * 0.7f + 18.f * 0.3f, ink);
}

TEST(SubPixelScrollTest, WholePixelBlendIsTheColumnItself) {
    const auto spans = blend(-40.f, 40.f, -5.f, 5.f, 0.f);
    ASSERT_EQ(1u, spans.size());
    EXPECT_FLOAT_EQ(-40.f, spans[0].top);
    EXPECT_FLOAT_EQ(40.f, spans[0].bottom);
    EXPECT_FLOAT_EQ(1.f, spans[0].alpha);
    EXPECT_FLOAT_EQ(0.f, spans[0].colourMix);
}

} // namespace
