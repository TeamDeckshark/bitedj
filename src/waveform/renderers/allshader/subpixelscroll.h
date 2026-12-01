#pragma once

#include <algorithm>
#include <cmath>

namespace allshader {

/// Bite DJ: sub-pixel scrolling for the signal renderers.
///
/// A signal renderer reduces the visual frames under each pixel to one column
/// (max per band). Which frames a column covers has to stay fixed to the
/// track, or the reduction picks different peaks as the view moves and the
/// waveform's shape shimmers; stock Mixxx gets that by snapping the whole view
/// to whole pixels, which makes the scroll advance in 1px steps.
///
/// Instead, column k always covers the frames centred on k * increment, and
/// the pixel at screen x shows the track at column coordinate firstColumn +
/// fraction + x: between columns k and k + 1, blended by `fraction` (see
/// emitCoverageBlend). At fraction 0 (a paused deck, whose view is still
/// snapped) that is exactly the columns as stock draws them; in between, the
/// waveform is drawn as if shifted by a fraction of a pixel.
struct SubPixelColumns {
    /// Column shown, unblended, at screen x = 0 when `fraction` is 0.
    int firstColumn;
    /// How far the view has moved past `firstColumn`, in [0, 1).
    float fraction;
};

inline SubPixelColumns subPixelColumns(
        double firstVisualFrame, double visualIncrementPerPixel) {
    const double position = firstVisualFrame / visualIncrementPerPixel;
    double column = std::floor(position);
    float fraction = static_cast<float>(position - column);
    // Within float rounding of the next column: treat it as that column, so a
    // snapped view is drawn unblended.
    if (fraction > 0.999f) {
        column += 1.0;
        fraction = 0.f;
    } else if (fraction < 0.001f) {
        fraction = 0.f;
    }
    return {static_cast<int>(column), fraction};
}

/// The visual frame range (as interleaved data indices) that column `column`
/// reduces: the frames within half an increment of its centre, clamped to the
/// data. Empty (start >= stop) for a column entirely outside the track.
inline void subPixelColumnIndexRange(int column,
        double visualIncrementPerPixel,
        int dataSize,
        int* pIndexStart,
        int* pIndexStop) {
    const double centre = column * visualIncrementPerPixel;
    const double halfRange = visualIncrementPerPixel / 2.0;
    const int frameStart = static_cast<int>(std::lround(centre - halfRange));
    const int frameStop = static_cast<int>(std::lround(centre + halfRange));
    *pIndexStart = std::max(frameStart * 2, 0);
    *pIndexStop = std::min(std::max(frameStop, frameStart + 1) * 2, dataSize - 1);
}

inline float lerp(float a, float b, float t) {
    return a + (b - a) * t;
}

/// Draws one pixel that lies `t` of the way from column A to column B, as a
/// box filter would: the pixel is covered (1 - t) by A's bar and t by B's.
///
/// Interpolating the bar *heights* instead (an earlier version) shrinks every
/// spike to roughly half height as it passes between two pixels, so the
/// outline pumps up and down once per pixel of travel: a vertical crawl along
/// the top of the waveform, worst zoomed out where neighbouring columns
/// differ most. Blending coverage never moves the outline. The span both
/// bars cover is solid (colours mixed), and the part only the taller bar
/// covers is drawn translucent with that bar's weight, so an edge fades from
/// one pixel to the next instead of changing height.
///
/// Both bars must contain a common centre line (top <= centre <= bottom), as
/// waveform bars do. `emitSpan(top, bottom, colourMix, alpha)` is called for each
/// non-empty span; colourMix is 0 for A's colour, 1 for B's, t for the mix.
template<typename Emit>
inline void emitCoverageBlend(float topA,
        float bottomA,
        float topB,
        float bottomB,
        float t,
        Emit&& emitSpan) {
    if (t <= 0.f) {
        emitSpan(topA, bottomA, 0.f, 1.f);
        return;
    }
    const float sharedTop = std::max(topA, topB);
    const float sharedBottom = std::min(bottomA, bottomB);
    if (sharedBottom > sharedTop) {
        emitSpan(sharedTop, sharedBottom, t, 1.f);
    }
    if (topA < topB) {
        emitSpan(topA, topB, 0.f, 1.f - t);
    } else if (topB < topA) {
        emitSpan(topB, topA, 1.f, t);
    }
    if (bottomA > bottomB) {
        emitSpan(bottomB, bottomA, 0.f, 1.f - t);
    } else if (bottomB > bottomA) {
        emitSpan(bottomA, bottomB, 1.f, t);
    }
}

} // namespace allshader
