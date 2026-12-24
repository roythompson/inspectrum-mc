/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

#include "spectrogramcolormap.h"
#include "spectrumcamera.h"
#include "spectrumsurfacerenderer.h"
#include "spectrumlayout.h"

#include <QGuiApplication>
#include <QImage>
#include <QOffscreenSurface>
#include <rhi/qrhi_platform.h>
#include <cstdlib>
#include <iostream>
#include <stdexcept>

namespace {

constexpr int skipped = 77;
constexpr int imageSize = 256;
const QColor background(40, 60, 90);

void require(bool condition, const char *message)
{
    if (!condition)
        throw std::runtime_error(message);
}

bool near(QColor actual, QRgb expected)
{
    const QColor wanted(expected);
    return std::abs(actual.red() - wanted.red()) <= 3
        && std::abs(actual.green() - wanted.green()) <= 3
        && std::abs(actual.blue() - wanted.blue()) <= 3;
}

class OffscreenTarget
{
public:
    std::unique_ptr<QOffscreenSurface> fallbackSurface;
    std::unique_ptr<QRhi> rhi;
    std::unique_ptr<QRhiTexture> colour;
    std::unique_ptr<QRhiRenderBuffer> depth;
    std::unique_ptr<QRhiTextureRenderTarget> target;
    std::unique_ptr<QRhiRenderPassDescriptor> renderPass;

    bool create()
    {
#if defined(Q_OS_MACOS)
        QRhiMetalInitParams metal;
        rhi.reset(QRhi::create(QRhi::Metal, &metal));
#endif
#if QT_CONFIG(opengl)
        if (!rhi) {
            fallbackSurface.reset(QRhiGles2InitParams::newFallbackSurface());
            QRhiGles2InitParams gl;
            gl.fallbackSurface = fallbackSurface.get();
            rhi.reset(QRhi::create(QRhi::OpenGLES2, &gl));
        }
#endif
        if (!rhi)
            return false;
        colour.reset(rhi->newTexture(QRhiTexture::RGBA8, QSize(imageSize, imageSize), 1,
                                     QRhiTexture::RenderTarget
                                         | QRhiTexture::UsedAsTransferSource));
        colour->create();
        depth.reset(rhi->newRenderBuffer(QRhiRenderBuffer::DepthStencil,
                                         QSize(imageSize, imageSize)));
        depth->create();
        QRhiTextureRenderTargetDescription description{QRhiColorAttachment(colour.get())};
        description.setDepthStencilBuffer(depth.get());
        target.reset(rhi->newTextureRenderTarget(description));
        renderPass.reset(target->newCompatibleRenderPassDescriptor());
        target->setRenderPassDescriptor(renderPass.get());
        return target->create();
    }

    QImage draw(SpectrumSurfaceRenderer &renderer, const QMatrix4x4 &viewProjection)
    {
        renderer.initialize(rhi.get(), renderPass.get(), 1);
        QRhiCommandBuffer *commandBuffer = nullptr;
        rhi->beginOffscreenFrame(&commandBuffer);
        renderer.render(commandBuffer, target.get(), rhi->clipSpaceCorrMatrix() * viewProjection,
                        background);
        QRhiReadbackResult readback;
        QRhiResourceUpdateBatch *updates = rhi->nextResourceUpdateBatch();
        updates->readBackTexture({colour.get()}, &readback);
        commandBuffer->resourceUpdate(updates);
        rhi->endOffscreenFrame();
        QImage image(reinterpret_cast<const uchar *>(readback.data.constData()), imageSize,
                     imageSize, QImage::Format_RGBA8888);
        return image.copy();
    }

    // Several surfaces in one pass, each through its own model matrix.
    QImage drawTogether(std::vector<SpectrumSurfaceRenderer *> renderers,
                        const std::vector<QMatrix4x4> &models, const QMatrix4x4 &viewProjection)
    {
        for (SpectrumSurfaceRenderer *renderer : renderers)
            renderer->initialize(rhi.get(), renderPass.get(), 1);
        QRhiCommandBuffer *commandBuffer = nullptr;
        rhi->beginOffscreenFrame(&commandBuffer);
        QRhiResourceUpdateBatch *updates = rhi->nextResourceUpdateBatch();
        for (size_t index = 0; index < renderers.size(); ++index)
            renderers[index]->prepare(updates, rhi->clipSpaceCorrMatrix() * viewProjection * models[index]);
        commandBuffer->beginPass(target.get(), background, {1.0f, 0}, updates);
        for (SpectrumSurfaceRenderer *renderer : renderers)
            renderer->draw(commandBuffer, target->pixelSize());
        commandBuffer->endPass();
        QRhiReadbackResult readback;
        QRhiResourceUpdateBatch *readbacks = rhi->nextResourceUpdateBatch();
        readbacks->readBackTexture({colour.get()}, &readback);
        commandBuffer->resourceUpdate(readbacks);
        rhi->endOffscreenFrame();
        QImage image(reinterpret_cast<const uchar *>(readback.data.constData()), imageSize,
                     imageSize, QImage::Format_RGBA8888);
        return image.copy();
    }

    // Pixel of a surface point, top row first whatever the backend's convention.
    QColor pixelAt(const QImage &image, const QMatrix4x4 &viewProjection, QVector3D point) const
    {
        const QVector4D clip = viewProjection * QVector4D(point, 1.0f);
        const float x = (clip.x() / clip.w() + 1.0f) / 2.0f * imageSize;
        const float yFromTop = (1.0f - clip.y() / clip.w()) / 2.0f * imageSize;
        const int row = rhi->isYUpInFramebuffer() ? imageSize - 1 - int(yFromTop) : int(yFromTop);
        return image.pixelColor(qBound(0, int(x), imageSize - 1), qBound(0, row, imageSize - 1));
    }
};

// A 16 x 16 grid at Power min with a 4 x 4 block at Power max centred on (0.5, 0.5).
std::vector<float> blockGrid()
{
    std::vector<float> dB(16 * 16, -100.0f);
    for (int row = 6; row < 10; ++row)
        for (int column = 6; column < 10; ++column)
            dB[row * 16 + column] = -20.0f;
    return dB;
}

SpectrumSurfaceRenderer blockRenderer(float heightScale)
{
    SpectrumSurfaceRenderer renderer;
    renderer.setGrid(16, 16, blockGrid());
    renderer.setPowerRange(-100, -20);
    renderer.setColormap(spectrogramColormap(QColor()));
    renderer.setHeightScale(heightScale);
    renderer.setLighting(false);
    return renderer;
}

SpectrumCamera topDownCamera()
{
    SpectrumCamera camera;
    camera.yawDegrees = 0.0f;
    camera.pitchDegrees = 89.0f;
    camera.target = QVector3D(0.5f, 0.0f, 0.5f);
    return camera;
}

void test_power_max_is_painted_the_strongest_colour(OffscreenTarget &target)
{
    SpectrumSurfaceRenderer renderer = blockRenderer(0.0f);
    const QMatrix4x4 viewProjection = topDownCamera().viewProjection(1.0f);

    const QImage image = target.draw(renderer, viewProjection);

    require(near(target.pixelAt(image, viewProjection, {0.5f, 0.0f, 0.5f}),
                 spectrogramColormap(QColor())[0]),
            "a cell at Power max was not the colormap's strongest colour");
    renderer.releaseResources();
}

void test_power_min_is_painted_the_weakest_colour(OffscreenTarget &target)
{
    SpectrumSurfaceRenderer renderer = blockRenderer(0.0f);
    const QMatrix4x4 viewProjection = topDownCamera().viewProjection(1.0f);

    const QImage image = target.draw(renderer, viewProjection);

    require(near(target.pixelAt(image, viewProjection, {2.5f / 16, 0.0f, 2.5f / 16}),
                 spectrogramColormap(QColor())[255]),
            "a cell at Power min was not the colormap's weakest colour");
    renderer.releaseResources();
}

void test_power_raises_the_surface(OffscreenTarget &target)
{
    const SpectrumCamera camera;
    const QMatrix4x4 viewProjection = camera.viewProjection(1.0f);
    const QVector3D blockTop(0.5f, 0.3f, 0.5f);
    SpectrumSurfaceRenderer raised = blockRenderer(0.3f);
    SpectrumSurfaceRenderer flat = blockRenderer(0.0f);

    const QImage raisedImage = target.draw(raised, viewProjection);
    raised.releaseResources();
    const QImage flatImage = target.draw(flat, viewProjection);
    flat.releaseResources();

    const QRgb strongest = spectrogramColormap(QColor())[0];
    require(near(target.pixelAt(raisedImage, viewProjection, blockTop), strongest),
            "the raised block's top was not where its height puts it");
    require(!near(target.pixelAt(flatImage, viewProjection, blockTop), strongest),
            "a flat surface showed the block where only its height could put it");
}


void test_two_surfaces_share_one_pass_side_by_side(OffscreenTarget &target)
{
    SpectrumSurfaceRenderer left = blockRenderer(0.0f);
    SpectrumSurfaceRenderer right = blockRenderer(0.0f);
    const auto placements = surfacePlacements(SpectrumLayout::SideBySide, 2, 0.0f);
    const QMatrix4x4 viewProjection = topDownCamera().viewProjection(1.0f);

    const QImage image = target.drawTogether({&left, &right}, {placements[0].model, placements[1].model},
                                             viewProjection);
    left.releaseResources();
    right.releaseResources();

    const QRgb strongest = spectrogramColormap(QColor())[0];
    require(near(target.pixelAt(image, viewProjection, placements[0].model.map(QVector3D(0.5f, 0, 0.5f))), strongest),
            "the left surface's block was missing: the second draw cleared the first");
    require(near(target.pixelAt(image, viewProjection, placements[1].model.map(QVector3D(0.5f, 0, 0.5f))), strongest),
            "the right surface's block was missing");
    require(near(target.pixelAt(image, viewProjection, QVector3D(0.5f, 0, 0.5f)), background.rgb()),
            "the gap between the surfaces was not empty");
}

}

int main(int argc, char **argv)
{
    QGuiApplication application(argc, argv);
    OffscreenTarget target;
    if (!target.create()) {
        std::cout << "No GPU backend available; skipping." << std::endl;
        return skipped;
    }
    std::cout << "Rendering with " << target.rhi->backendName() << std::endl;
    try {
        test_power_max_is_painted_the_strongest_colour(target);
        test_power_min_is_painted_the_weakest_colour(target);
        test_power_raises_the_surface(target);
        test_two_surfaces_share_one_pass_side_by_side(target);
    } catch (const std::exception &error) {
        std::cerr << error.what() << std::endl;
        return 1;
    }
    return 0;
}
