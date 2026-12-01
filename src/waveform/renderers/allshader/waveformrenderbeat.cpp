#include "waveform/renderers/allshader/waveformrenderbeat.h"

#include <QDomNode>
#include <algorithm>

#include "skin/legacy/skincontext.h"
#include "track/beats.h"
#include "track/track.h"
#include "waveform/renderers/allshader/matrixforwidgetgeometry.h"
#include "waveform/renderers/waveformwidgetrenderer.h"
#include "widget/wskincolor.h"

namespace {
constexpr int kBeatsPerBar = 4;

// Beat lines span this fraction of the waveform's breadth, centred on it.
constexpr float kBeatLineLength = 0.8f;

// Downbeat lines are this many pixels wide (beat lines are 1) and carry a
// small arrow at each end pointing inward, so they read as bar marks.
constexpr float kDownbeatLineWidth = 2.f;
constexpr float kDownbeatArrowHalfWidth = 3.f;
constexpr float kDownbeatArrowLength = 4.f;

// Minimum distance in pixels between two drawn beat lines. When zooming out,
// the grid is decimated by powers of two to keep at least this much space
// between lines, so the lines never outnumber the waveform they annotate.
constexpr double kMinBeatLineSpacingPx = 12.0;

// Safety net against degenerate (near zero) beat spacings.
constexpr int kMaxBeatLineStride = 1024;

int positiveModulo(int value, int modulus) {
    return ((value % modulus) + modulus) % modulus;
}

/// Number of beats between two drawn beat lines for the given on-screen beat
/// spacing. Always a power of two, so that the lines surviving the decimation
/// are the bar (and multi-bar) lines.
int beatLineStride(double pixelsPerBeat) {
    int stride = 1;
    while (stride < kMaxBeatLineStride &&
            pixelsPerBeat * stride < kMinBeatLineSpacingPx) {
        stride *= 2;
    }
    return stride;
}

/// Opacity of the lines halfway between the ones the current stride keeps,
/// i.e. the lines the next decimation step is about to drop. They fade out as
/// the spacing shrinks towards the decimation threshold, so that zooming thins
/// the grid gradually instead of making every other line pop away.
float droppedBeatLineOpacity(double pixelsPerBeat, int stride) {
    return static_cast<float>(std::clamp(
            pixelsPerBeat * stride / kMinBeatLineSpacingPx - 1.0, 0.0, 1.0));
}
} // namespace

namespace allshader {

WaveformRenderBeat::WaveformRenderBeat(WaveformWidgetRenderer* waveformWidget,
        ::WaveformRendererAbstract::PositionSource type)
        : WaveformRenderer(waveformWidget),
          m_devicePixelRatio(1.f),
          m_isSlipRenderer(type == ::WaveformRendererAbstract::Slip) {
}

void WaveformRenderBeat::addVerticalBar(
        float x1, float y1, float x2, float y2, const QColor& color, float opacity) {
    const float r = color.redF();
    const float g = color.greenF();
    const float b = color.blueF();
    const float a = color.alphaF() * opacity;
    // Coverage is per device pixel.
    const float dpr = m_devicePixelRatio;
    const float d1 = x1 * dpr;
    const float d2 = x2 * dpr;
    for (float p = std::floor(d1); p < d2; p += 1.f) {
        const float coverage = std::min(d2, p + 1.f) - std::max(d1, p);
        if (coverage < 0.004f) {
            continue;
        }
        m_vertices.addRectangle(p / dpr, y1, (p + 1.f) / dpr, y2);
        m_colors.addForRectangle(r, g, b, a * std::min(coverage, 1.f));
    }
}

void WaveformRenderBeat::initializeGL() {
    WaveformRenderer::initializeGL();
    m_shader.init();
}

void WaveformRenderBeat::setup(const QDomNode& node, const SkinContext& context) {
    m_color = QColor(context.selectString(node, "BeatColor"));
    m_color = WSkinColor::getCorrectColor(m_color).toRgb();
    QColor downbeatColor(context.selectString(node, "BeatDownbeatColor"));
    if (downbeatColor.isValid()) {
        m_downbeatColor = WSkinColor::getCorrectColor(downbeatColor).toRgb();
    } else {
        m_downbeatColor = QColor();
    }
}

void WaveformRenderBeat::paintGL() {
    TrackPointer trackInfo = m_waveformRenderer->getTrackInfo();

    if (!trackInfo || (m_isSlipRenderer && !m_waveformRenderer->isSlipActive())) {
        return;
    }

    auto positionType = m_isSlipRenderer ? ::WaveformRendererAbstract::Slip
                                         : ::WaveformRendererAbstract::Play;

    mixxx::BeatsPointer trackBeats = trackInfo->getBeats();
    if (!trackBeats) {
        return;
    }

    int alpha = m_waveformRenderer->getBeatGridAlpha();
    if (alpha == 0) {
        return;
    }

    const bool paintDownbeats = m_downbeatColor.isValid();

    const float devicePixelRatio = m_waveformRenderer->getDevicePixelRatio();
    m_devicePixelRatio = devicePixelRatio;
    // Bite DJ: while the deck scrolls, beats sit at their exact fractional
    // positions (antialiased, see addVerticalBar); at rest they are snapped to
    // the pixel grid so the grid stays crisp.
    const bool snapToPixels = !m_waveformRenderer->isScrolling(positionType);

    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    m_color.setAlphaF(alpha / 100.0f);
    if (paintDownbeats) {
        m_downbeatColor.setAlphaF(alpha / 100.0f);
    }

    const double trackSamples = m_waveformRenderer->getTrackSamples();
    if (trackSamples <= 0) {
        return;
    }

    const double firstDisplayedPosition =
            m_waveformRenderer->getFirstDisplayedPosition(positionType);
    const double lastDisplayedPosition =
            m_waveformRenderer->getLastDisplayedPosition(positionType);

    const auto startPosition = mixxx::audio::FramePos::fromEngineSamplePos(
            firstDisplayedPosition * trackSamples);
    const auto endPosition = mixxx::audio::FramePos::fromEngineSamplePos(
            lastDisplayedPosition * trackSamples);

    if (!startPosition.isValid() || !endPosition.isValid()) {
        return;
    }

    const float rendererBreadth = m_waveformRenderer->getBreadth();

    const int numVerticesPerLine = 6; // 2 triangles

    // Count the number of beats in the range to reserve space in the m_vertices vector.
    // Note that we could also use
    //   int numBearsInRange = trackBeats->numBeatsInRange(startPosition, endPosition);
    // for this, but there have been reports of that method failing with a DEBUG_ASSERT.
    // The positions of the outermost visible beats are kept as well, to derive
    // the on-screen beat spacing the decimation below is based on.
    int numBeatsInRange = 0;
    double firstBeatPosition = 0.0;
    double lastBeatPosition = 0.0;
    for (auto it = trackBeats->iteratorFrom(startPosition);
            it != trackBeats->cend() && *it <= endPosition;
            ++it) {
        if (numBeatsInRange == 0) {
            firstBeatPosition = it->toEngineSamplePos();
        }
        lastBeatPosition = it->toEngineSamplePos();
        numBeatsInRange++;
    }

    // Only draw every `stride`th beat line, so that zooming out does not turn
    // the beat grid into a solid wall of lines covering the waveform.
    int stride = 1;
    float droppedOpacity = 0.f;
    if (numBeatsInRange > 1) {
        const double pixelsPerBeat =
                (m_waveformRenderer->transformSamplePositionInRendererWorld(
                         lastBeatPosition, positionType) -
                        m_waveformRenderer->transformSamplePositionInRendererWorld(
                                firstBeatPosition, positionType)) /
                (numBeatsInRange - 1);
        stride = beatLineStride(pixelsPerBeat);
        droppedOpacity = droppedBeatLineOpacity(pixelsPerBeat, stride);
    }
    // The lines halfway between the kept ones, drawn while fading out.
    const int fadingOffset = stride / 2;

    // A line covers at most 3 pixels when antialiased (a downbeat at a
    // fractional position) plus a downbeat's two arrow triangles.
    const int reserved = numBeatsInRange * numVerticesPerLine * 5;
    m_vertices.clear();
    m_vertices.reserve(reserved);
    m_colors.clear();
    m_colors.reserve(reserved);

    auto it = trackBeats->iteratorFrom(startPosition);

    // Anchor the bar count on the Beats object's downbeat reference for the
    // visible range. `downbeatAnchorAt` returns the most-recent detected drop
    // anchor at-or-before `startPosition`, so as the user scrubs past each
    // drop the bar count re-anchors. With no anchors, falls back to
    // `lastMarkerPosition` (the analyzer's natural beat-1). Iterator
    // subtraction keeps the count consistent across tempo markers.
    // The bar count is also what the decimation phase is keyed on, so that the
    // lines that survive zooming out stay put instead of shifting while
    // scrolling.
    const auto anchor = trackBeats->iteratorFrom(
            trackBeats->downbeatAnchorAt(startPosition));
    int beatIndex = it - anchor;
    // A later anchor inside the view (a bar rekordbox restarts mid-track)
    // restarts the count on the beat it marks.
    const auto& anchors = trackBeats->getDownbeatAnchors();
    auto nextAnchor = std::upper_bound(anchors.cbegin(), anchors.cend(), startPosition);

    for (; it != trackBeats->cend() && *it <= endPosition; ++it, ++beatIndex) {
        for (; nextAnchor != anchors.cend() && *it >= *nextAnchor; ++nextAnchor) {
            beatIndex = it - trackBeats->iteratorFrom(*nextAnchor);
        }
        const int strideOffset = positiveModulo(beatIndex, stride);
        if (strideOffset != 0 && strideOffset != fadingOffset) {
            // Decimated away at this zoom level.
            continue;
        }
        const bool isFading = strideOffset != 0;
        if (isFading && droppedOpacity <= 0.f) {
            continue;
        }

        double beatPosition = it->toEngineSamplePos();
        double xBeatPoint =
                m_waveformRenderer->transformSamplePositionInRendererWorld(
                        beatPosition, positionType);

        if (snapToPixels) {
            xBeatPoint = qRound(xBeatPoint * devicePixelRatio) / devicePixelRatio;
        }

        const float x1 = static_cast<float>(xBeatPoint);
        const float x2 = x1 + 1.f;
        const float y2 = m_isSlipRenderer ? rendererBreadth / 2 : rendererBreadth;

        const bool isDownbeat = paintDownbeats &&
                positiveModulo(beatIndex, kBeatsPerBar) == 0;
        const float opacity = isFading ? droppedOpacity : 1.f;

        if (isDownbeat) {
            // Widen the line evenly on both sides of the beat.
            const float grow = (kDownbeatLineWidth - (x2 - x1)) / 2;
            addVerticalBar(x1 - grow, 0.f, x2 + grow, y2, m_downbeatColor, opacity);
            const float xMid = (x1 + x2) / 2;
            const float r = m_downbeatColor.redF();
            const float g = m_downbeatColor.greenF();
            const float b = m_downbeatColor.blueF();
            const float a = m_downbeatColor.alphaF() * opacity;
            m_vertices.addTriangle({xMid - kDownbeatArrowHalfWidth, 0.f},
                    {xMid + kDownbeatArrowHalfWidth, 0.f},
                    {xMid, kDownbeatArrowLength});
            m_colors.addForTriangle(r, g, b, a);
            m_vertices.addTriangle({xMid - kDownbeatArrowHalfWidth, y2},
                    {xMid + kDownbeatArrowHalfWidth, y2},
                    {xMid, y2 - kDownbeatArrowLength});
            m_colors.addForTriangle(r, g, b, a);
        } else {
            const float inset = y2 * (1.f - kBeatLineLength) / 2;
            addVerticalBar(x1, inset, x2, y2 - inset, m_color, opacity);
        }
    }

    DEBUG_ASSERT(reserved >= m_vertices.size());
    DEBUG_ASSERT(m_vertices.size() == m_colors.size());

    if (m_vertices.size() == 0) {
        return;
    }

    const int positionLocation = m_shader.positionLocation();
    const int matrixLocation = m_shader.matrixLocation();
    const int colorLocation = m_shader.colorLocation();

    m_shader.bind();
    m_shader.enableAttributeArray(positionLocation);
    m_shader.enableAttributeArray(colorLocation);

    const QMatrix4x4 matrix = matrixForWidgetGeometry(m_waveformRenderer, false);
    m_shader.setUniformValue(matrixLocation, matrix);

    m_shader.setAttributeArray(
            positionLocation, GL_FLOAT, m_vertices.constData(), 2);
    m_shader.setAttributeArray(
            colorLocation, GL_FLOAT, m_colors.constData(), 4);
    glDrawArrays(GL_TRIANGLES, 0, m_vertices.size());

    m_shader.disableAttributeArray(positionLocation);
    m_shader.disableAttributeArray(colorLocation);
    m_shader.release();
}

} // namespace allshader
