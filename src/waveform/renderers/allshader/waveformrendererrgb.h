#pragma once

#include "shaders/rgbashader.h"
#include <vector>

#include "util/class.h"
#include "waveform/renderers/allshader/rgbadata.h"
#include "waveform/renderers/allshader/vertexdata.h"
#include "waveform/renderers/allshader/waveformrenderersignalbase.h"

namespace allshader {
class WaveformRendererRGB;
}

class allshader::WaveformRendererRGB final : public allshader::WaveformRendererSignalBase {
  public:
    explicit WaveformRendererRGB(WaveformWidgetRenderer* waveformWidget,
            ::WaveformRendererAbstract::PositionSource type =
                    ::WaveformRendererAbstract::Play);

    // override ::WaveformRendererSignalBase
    void onSetup(const QDomNode& node) override;

    void initializeGL() override;
    void paintGL() override;

  private:
    mixxx::RGBAShader m_shader;
    VertexData m_vertices;
    RGBAData m_colors;

    struct Column {
        float top;
        float bottom;
        float red;
        float green;
        float blue;
    };
    std::vector<Column> m_columns;

    bool m_isSlipRenderer;

    DISALLOW_COPY_AND_ASSIGN(WaveformRendererRGB);
};
