#include "../Public/HydraViewportItem.h"

#include "HydraViewportRenderer.h"
#include "Document.h"

#include "pxr/base/tf/token.h"
#include "pxr/usdImaging/usdImagingGL/engine.h"

#include <QQmlEngine>
#include <QQuickWindow>

#include <mutex>

PXR_NAMESPACE_USING_DIRECTIVE

HydraViewportItem::HydraViewportItem(QQuickItem* parent)
    : QQuickRhiItem(parent)
{
}

QStringList HydraViewportItem::rendererIds() const
{
    QStringList ids;
    for (const TfToken& id : UsdImagingGLEngine::GetRendererPlugins())
        ids << QString::fromStdString(id.GetString());
    return ids;
}

QStringList HydraViewportItem::rendererNames() const
{
    QStringList names;
    for (const TfToken& id : UsdImagingGLEngine::GetRendererPlugins())
        names << QString::fromStdString(UsdImagingGLEngine::GetRendererDisplayName(id));
    return names;
}

void HydraViewportItem::setRendererId(const QString& rendererId)
{
    if (rendererId == _rendererId)
        return;
    _rendererId = rendererId;
    _rendererName = QString::fromStdString(
        UsdImagingGLEngine::GetRendererDisplayName(TfToken(rendererId.toStdString())));
    // A new selection invalidates any failure reported for the previous one.
    if (!_rendererWarning.isEmpty()) {
        _rendererWarning.clear();
        Q_EMIT rendererWarningChanged();
    }
    Q_EMIT rendererChanged();
    update();
}

void HydraViewportItem::frameView()
{
    _camera.fitToStage(_document ? _document->getStage() : UsdStageRefPtr());
    update();
}

void HydraViewportItem::rotateAndDolly(double dx, double dy, double speed)
{
    _camera.rotateAndDolly(dx, dy, speed);
    update();
}

void HydraViewportItem::pan(double dx, double dy)
{
    _camera.pan(dx, dy);
    update();
}

void HydraViewportItem::dolly(double factor)
{
    _camera.dolly(factor);
    update();
}

void HydraViewportItem::fly(double dx, double dy, double speed)
{
    _camera.fly(dx, dy, speed);
    update();
}

void HydraViewportItem::flyMove(double fwd, double strafe, double up, double speed)
{
    _camera.flyMove(fwd, strafe, up, speed);
    update();
}

void HydraViewportItem::setSelectedPaths(const pxr::SdfPathVector& paths)
{
    if (_selection == paths)
        return;
    _selection = paths;
    update();
}

void HydraViewportItem::pickAt(qreal x, qreal y, bool append)
{
    _pickPending = true;
    _pickX = x;
    _pickY = y;
    _pickAppend = append;
    update();
}

void HydraViewportItem::forwardPrimPicked(const QString& path, bool append)
{
    Q_EMIT primPicked(path, append);
}

HydraViewportItem::SyncState HydraViewportItem::captureSyncState()
{
    SyncState state;
    if (_document)
        state.stage = _document->getStage();
    const qreal dpr = window() ? window()->devicePixelRatio() : 1.0;
    _camera.setViewportSize(std::max<qreal>(1.0, width() * dpr),
                            std::max<qreal>(1.0, height() * dpr));
    // Frame the stage whenever a new document/stage shows up (open, close).
    if (state.stage != _lastStage) {
        _lastStage = state.stage;
        _camera.fitToStage(state.stage);
    }
    state.view = _camera.viewMatrix();
    state.projection = _camera.projectionMatrix();
    state.distance = _camera.distance();
    state.selection = _selection;

    if (_pickPending) {
        _pickPending = false;
        // Mouse coordinates are device-independent; the camera works in
        // device pixels, so scale before narrowing the pick window.
        if (_camera.pickMatrices(_pickX * dpr, _pickY * dpr, 3.0 * dpr,
                                 &state.pickView, &state.pickProjection)) {
            state.hasPick = true;
            state.pickAppend = _pickAppend;
        }
    }
    return state;
}

void HydraViewportItem::setConverged(bool converged)
{
    if (_converged == converged)
        return;
    _converged = converged;
    Q_EMIT convergedChanged();
}

void HydraViewportItem::setRendererWarning(const QString& text)
{
    if (_rendererWarning == text)
        return;
    _rendererWarning = text;
    Q_EMIT rendererWarningChanged();
}

QQuickRhiItemRenderer* HydraViewportItem::createRenderer()
{
    return new HydraViewportRenderer(this);
}

void HydraViewportItem::registerQmlType()
{
    static std::once_flag once;
    std::call_once(once, [] {
        qmlRegisterType<HydraViewportItem>("UsdStudio", 1, 0, "HydraViewportItem");
    });
}
