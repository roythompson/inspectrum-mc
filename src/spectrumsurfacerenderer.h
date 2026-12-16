/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

#pragma once

#include <array>
#include <memory>
#include <vector>

#include <QColor>
#include <QMatrix4x4>
#include <rhi/qrhi.h>

// Draws a rows x columns grid of dB values as a surface: height and colour both
// follow the spectrogram's Power min/max normalisation, done in the shaders.
class SpectrumSurfaceRenderer
{
public:
    void setGrid(int rows, int columns, const std::vector<float> &dB);
    void setPowerRange(int powerMin, int powerMax);
    void setColormap(const std::array<QRgb, 256> &colormap);
    void setHeightScale(float heightScale);
    void setLighting(bool lighting);

    // Call again whenever the QRhi or render target changes.
    void initialize(QRhi *rhi, QRhiRenderPassDescriptor *renderPass, int sampleCount);
    void render(QRhiCommandBuffer *commandBuffer, QRhiRenderTarget *renderTarget,
                const QMatrix4x4 &viewProjection, const QColor &clearColor);
    // For several surfaces in one pass: queue each one's uploads, begin the pass with those
    // updates, then draw each inside it.
    void prepare(QRhiResourceUpdateBatch *updates, const QMatrix4x4 &modelViewProjection);
    void draw(QRhiCommandBuffer *commandBuffer, QSize pixelSize);
    void releaseResources();

private:
    void createMesh(QRhiResourceUpdateBatch *updates);
    void createHeightTexture(QRhiResourceUpdateBatch *updates);

    QRhi *rhi = nullptr;
    QRhiTexture::Format heightFormat = QRhiTexture::R32F;
    std::unique_ptr<QRhiBuffer> vertexBuffer;
    std::unique_ptr<QRhiBuffer> indexBuffer;
    std::unique_ptr<QRhiBuffer> uniformBuffer;
    std::unique_ptr<QRhiTexture> heightTexture;
    std::unique_ptr<QRhiTexture> colormapTexture;
    std::unique_ptr<QRhiSampler> sampler;
    std::unique_ptr<QRhiShaderResourceBindings> bindings;
    std::unique_ptr<QRhiGraphicsPipeline> pipeline;
    QRhiRenderPassDescriptor *pipelineRenderPass = nullptr;

    int rows = 0;
    int columns = 0;
    std::vector<float> heights;
    quint32 indexCount = 0;
    int meshRows = 0;
    int meshColumns = 0;
    bool heightsDirty = false;
    std::array<QRgb, 256> colormap{};
    bool colormapDirty = true;
    int powerMin = -100;
    int powerMax = 0;
    float heightScale = 0.3f;
    bool lighting = true;
};
