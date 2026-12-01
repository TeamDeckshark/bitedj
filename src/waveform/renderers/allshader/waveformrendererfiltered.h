#pragma once

#include <vector>

#include "shaders/unicolorshader.h"
#include "util/class.h"
#include "waveform/renderers/allshader/vertexdata.h"
#include "waveform/renderers/allshader/waveformrenderersignalbase.h"

namespace allshader {
class WaveformRendererFiltered;
}

class allshader::WaveformRendererFiltered final : public allshader::WaveformRendererSignalBase {
  public:
    explicit WaveformRendererFiltered(WaveformWidgetRenderer* waveformWidget, bool rgbStacked);

    // override ::WaveformRendererSignalBase
    void onSetup(const QDomNode& node) override;

    void initializeGL() override;
    void paintGL() override;

  private:
    const bool m_bRgbStacked;
    mixxx::UnicolorShader m_shader;
    // Per band: solid spans, then the spans drawn at alpha (1 - t) and t
    // (see emitCoverageBlend). Index 3 is the horizontal axis line.
    VertexData m_vertices[4];
    VertexData m_fadeAVertices[3];
    VertexData m_fadeBVertices[3];

    struct Column {
        float top[3];
        float bottom[3];
    };
    std::vector<Column> m_columns;

    DISALLOW_COPY_AND_ASSIGN(WaveformRendererFiltered);
};
