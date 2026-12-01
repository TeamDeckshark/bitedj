#pragma once

#include <QColor>

#include "shaders/rgbashader.h"
#include "util/class.h"
#include "waveform/renderers/allshader/rgbadata.h"
#include "waveform/renderers/allshader/vertexdata.h"
#include "waveform/renderers/allshader/waveformrenderer.h"

class QDomNode;
class SkinContext;

namespace allshader {
class WaveformRenderBeat;
}

class allshader::WaveformRenderBeat final : public allshader::WaveformRenderer {
  public:
    explicit WaveformRenderBeat(WaveformWidgetRenderer* waveformWidget,
            ::WaveformRendererAbstract::PositionSource type =
                    ::WaveformRendererAbstract::Play);

    void setup(const QDomNode& node, const SkinContext& context) override;
    void paintGL() override;
    void initializeGL() override;

  private:
    /// A vertical bar from x1 to x2, antialiased horizontally: a pixel the
    /// bar only partly covers is drawn with that fraction of the alpha, so a
    /// line at a fractional position slides smoothly instead of jumping a
    /// whole pixel (Bite DJ sub-pixel scrolling).
    void addVerticalBar(float x1, float y1, float x2, float y2, const QColor& color, float opacity);

    mixxx::RGBAShader m_shader;
    QColor m_color;
    QColor m_downbeatColor;
    VertexData m_vertices;
    RGBAData m_colors;
    float m_devicePixelRatio;

    bool m_isSlipRenderer;

    DISALLOW_COPY_AND_ASSIGN(WaveformRenderBeat);
};
