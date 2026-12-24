/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

#include "spectrumsurfacerenderer.h"

#include <QFile>
#include <QImage>
#include <QtGlobal>
#include <cmath>
#include <cstring>

namespace {

// std140: mat4, vec2, then four floats.
constexpr quint32 uniformSize = 96;

// Silent bins are minus infinity; a finite floor keeps the shaders' neighbour
// differences finite while still clamping to Power min.
constexpr float silentDb = -1000.0f;

QShader loadShader(const QString &name)
{
    QFile file(name);
    if (!file.open(QIODevice::ReadOnly))
        qFatal("Missing shader %s", qPrintable(name));
    return QShader::fromSerialized(file.readAll());
}

}

void SpectrumSurfaceRenderer::setGrid(int newRows, int newColumns, const std::vector<float> &dB)
{
    rows = newRows;
    columns = newColumns;
    heights.resize(dB.size());
    for (size_t index = 0; index < dB.size(); ++index)
        heights[index] = std::isfinite(dB[index]) ? dB[index] : silentDb;
    heightsDirty = true;
}

void SpectrumSurfaceRenderer::setPowerRange(int newMin, int newMax)
{
    powerMin = newMin;
    powerMax = newMax;
}

void SpectrumSurfaceRenderer::setColormap(const std::array<QRgb, 256> &newColormap)
{
    colormap = newColormap;
    colormapDirty = true;
}

void SpectrumSurfaceRenderer::setHeightScale(float newHeightScale)
{
    heightScale = newHeightScale;
}

void SpectrumSurfaceRenderer::setLighting(bool newLighting)
{
    lighting = newLighting;
}

void SpectrumSurfaceRenderer::initialize(QRhi *newRhi, QRhiRenderPassDescriptor *renderPass,
                                         int sampleCount)
{
    if (rhi != newRhi) {
        releaseResources();
        rhi = newRhi;
    }
    if (!rhi)
        return;

    if (!uniformBuffer) {
        heightFormat = rhi->isTextureFormatSupported(QRhiTexture::R32F)
            ? QRhiTexture::R32F : QRhiTexture::R16F;
        uniformBuffer.reset(rhi->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer,
                                           uniformSize));
        uniformBuffer->create();
        colormapTexture.reset(rhi->newTexture(QRhiTexture::RGBA8, QSize(256, 1)));
        colormapTexture->create();
        // Nearest filtering: float textures need not be filterable, and every
        // fetch is at a texel centre anyway.
        sampler.reset(rhi->newSampler(QRhiSampler::Nearest, QRhiSampler::Nearest,
                                      QRhiSampler::None, QRhiSampler::ClampToEdge,
                                      QRhiSampler::ClampToEdge));
        sampler->create();
        heightTexture.reset(rhi->newTexture(heightFormat, QSize(1, 1)));
        heightTexture->create();
        bindings.reset(rhi->newShaderResourceBindings());
        bindings->setBindings({
            QRhiShaderResourceBinding::uniformBuffer(
                0, QRhiShaderResourceBinding::VertexStage
                       | QRhiShaderResourceBinding::FragmentStage,
                uniformBuffer.get()),
            QRhiShaderResourceBinding::sampledTexture(
                1, QRhiShaderResourceBinding::VertexStage, heightTexture.get(), sampler.get()),
            QRhiShaderResourceBinding::sampledTexture(
                2, QRhiShaderResourceBinding::FragmentStage, colormapTexture.get(),
                sampler.get()),
        });
        bindings->create();
        colormapDirty = true;
        heightsDirty = true;
        meshRows = meshColumns = 0;
    }

    if (!pipeline || pipelineRenderPass != renderPass) {
        pipeline.reset(rhi->newGraphicsPipeline());
        pipeline->setShaderStages({
            {QRhiShaderStage::Vertex, loadShader(QStringLiteral(":/shaders/surface.vert.qsb"))},
            {QRhiShaderStage::Fragment, loadShader(QStringLiteral(":/shaders/surface.frag.qsb"))},
        });
        QRhiVertexInputLayout layout;
        layout.setBindings({{2 * sizeof(float)}});
        layout.setAttributes({{0, 0, QRhiVertexInputAttribute::Float2, 0}});
        pipeline->setVertexInputLayout(layout);
        pipeline->setShaderResourceBindings(bindings.get());
        pipeline->setRenderPassDescriptor(renderPass);
        pipeline->setSampleCount(sampleCount);
        pipeline->setDepthTest(true);
        pipeline->setDepthWrite(true);
        pipeline->create();
        pipelineRenderPass = renderPass;
    }
}

void SpectrumSurfaceRenderer::createMesh(QRhiResourceUpdateBatch *updates)
{
    // One vertex per cell at its texel centre; two triangles per square of four cells.
    std::vector<float> vertices;
    vertices.reserve(static_cast<size_t>(rows) * columns * 2);
    for (int row = 0; row < rows; ++row) {
        for (int column = 0; column < columns; ++column) {
            vertices.push_back((column + 0.5f) / columns);
            vertices.push_back((row + 0.5f) / rows);
        }
    }
    std::vector<quint32> indices;
    indices.reserve(static_cast<size_t>(std::max(rows - 1, 0)) * std::max(columns - 1, 0) * 6);
    for (int row = 0; row + 1 < rows; ++row) {
        for (int column = 0; column + 1 < columns; ++column) {
            const quint32 topLeft = row * columns + column;
            const quint32 bottomLeft = topLeft + columns;
            indices.insert(indices.end(), {topLeft, bottomLeft, topLeft + 1,
                                           topLeft + 1, bottomLeft, bottomLeft + 1});
        }
    }
    indexCount = static_cast<quint32>(indices.size());

    vertexBuffer.reset(rhi->newBuffer(QRhiBuffer::Immutable, QRhiBuffer::VertexBuffer,
                                      static_cast<quint32>(vertices.size() * sizeof(float))));
    vertexBuffer->create();
    updates->uploadStaticBuffer(vertexBuffer.get(), vertices.data());
    indexBuffer.reset(rhi->newBuffer(QRhiBuffer::Immutable, QRhiBuffer::IndexBuffer,
                                     std::max<quint32>(4, indexCount * sizeof(quint32))));
    indexBuffer->create();
    if (indexCount)
        updates->uploadStaticBuffer(indexBuffer.get(), indices.data());
    meshRows = rows;
    meshColumns = columns;
}

void SpectrumSurfaceRenderer::createHeightTexture(QRhiResourceUpdateBatch *updates)
{
    if (heightTexture->pixelSize() != QSize(columns, rows)) {
        heightTexture->setPixelSize(QSize(columns, rows));
        heightTexture->create();
        bindings->create();
    }
    QByteArray bytes;
    if (heightFormat == QRhiTexture::R32F) {
        bytes = QByteArray(reinterpret_cast<const char *>(heights.data()),
                           static_cast<int>(heights.size() * sizeof(float)));
    } else {
        bytes.resize(static_cast<int>(heights.size() * sizeof(qfloat16)));
        qFloatToFloat16(reinterpret_cast<qfloat16 *>(bytes.data()), heights.data(),
                        static_cast<qsizetype>(heights.size()));
    }
    updates->uploadTexture(heightTexture.get(),
                           QRhiTextureUploadDescription(QRhiTextureUploadEntry(
                               0, 0, QRhiTextureSubresourceUploadDescription(bytes))));
}

void SpectrumSurfaceRenderer::render(QRhiCommandBuffer *commandBuffer,
                                     QRhiRenderTarget *renderTarget,
                                     const QMatrix4x4 &viewProjection, const QColor &clearColor)
{
    QRhiResourceUpdateBatch *updates = rhi->nextResourceUpdateBatch();
    prepare(updates, viewProjection);
    commandBuffer->beginPass(renderTarget, clearColor, {1.0f, 0}, updates);
    draw(commandBuffer, renderTarget->pixelSize());
    commandBuffer->endPass();
}

void SpectrumSurfaceRenderer::prepare(QRhiResourceUpdateBatch *updates,
                                      const QMatrix4x4 &modelViewProjection)
{
    const bool hasSurface = rows >= 2 && columns >= 2;
    if (hasSurface && heightsDirty) {
        if (rows != meshRows || columns != meshColumns)
            createMesh(updates);
        createHeightTexture(updates);
        heightsDirty = false;
    }
    if (colormapDirty) {
        QImage image(256, 1, QImage::Format_RGBA8888);
        for (int index = 0; index < 256; ++index)
            image.setPixelColor(index, 0, QColor::fromRgb(colormap[index]));
        updates->uploadTexture(colormapTexture.get(), image);
        colormapDirty = false;
    }

    struct {
        float mvp[16];
        float texelSize[2];
        float powerMax;
        float powerRange;
        float heightScale;
        float lighting;
        float padding[2];
    } uniforms;
    static_assert(sizeof(uniforms) == uniformSize, "uniform block layout");
    std::memcpy(uniforms.mvp, modelViewProjection.constData(), sizeof(uniforms.mvp));
    uniforms.texelSize[0] = columns > 0 ? 1.0f / columns : 0.0f;
    uniforms.texelSize[1] = rows > 0 ? 1.0f / rows : 0.0f;
    uniforms.powerMax = static_cast<float>(powerMax);
    uniforms.powerRange = static_cast<float>(std::max(1, std::abs(powerMax - powerMin)));
    uniforms.heightScale = heightScale;
    uniforms.lighting = lighting ? 1.0f : 0.0f;
    updates->updateDynamicBuffer(uniformBuffer.get(), 0, uniformSize, &uniforms);
}

void SpectrumSurfaceRenderer::draw(QRhiCommandBuffer *commandBuffer, QSize pixelSize)
{
    const bool hasSurface = rows >= 2 && columns >= 2;
    if (!hasSurface || meshRows != rows || meshColumns != columns || !indexCount)
        return;
    commandBuffer->setGraphicsPipeline(pipeline.get());
    commandBuffer->setViewport({0, 0, float(pixelSize.width()), float(pixelSize.height())});
    commandBuffer->setShaderResources();
    const QRhiCommandBuffer::VertexInput vertexInput(vertexBuffer.get(), 0);
    commandBuffer->setVertexInput(0, 1, &vertexInput, indexBuffer.get(), 0,
                                  QRhiCommandBuffer::IndexUInt32);
    commandBuffer->drawIndexed(indexCount);
}

void SpectrumSurfaceRenderer::releaseResources()
{
    pipeline.reset();
    bindings.reset();
    sampler.reset();
    colormapTexture.reset();
    heightTexture.reset();
    uniformBuffer.reset();
    indexBuffer.reset();
    vertexBuffer.reset();
    pipelineRenderPass = nullptr;
    meshRows = meshColumns = 0;
    indexCount = 0;
    rhi = nullptr;
}
