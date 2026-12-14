#ifndef USDSTUDIO_HYDRAVIEWPORTITEM_H
#define USDSTUDIO_HYDRAVIEWPORTITEM_H

#include <QQuickRhiItem>

#include "pxr/pxr.h"
#include "pxr/base/gf/matrix4d.h"
#include "pxr/usd/sdf/path.h"
#include "pxr/usd/usd/stage.h"

#include "HydraCameraController.h"

class Document;

// QQuickRhiItem that renders a UsdStudio Document through Hydra
// (UsdImagingGLEngine over HgiVulkan) and composites the color AOV with QRhi.
// All Hydra/Hgi work lives on the render thread in HydraViewportRenderer;
// this class owns the GUI-thread-side state (camera, renderer selection).
class HydraViewportItem : public QQuickRhiItem
{
    Q_OBJECT
    Q_PROPERTY(QStringList rendererIds READ rendererIds CONSTANT)
    Q_PROPERTY(QStringList rendererNames READ rendererNames CONSTANT)
    Q_PROPERTY(QString rendererName READ rendererName NOTIFY rendererChanged)
    Q_PROPERTY(QString rendererWarning READ rendererWarning NOTIFY rendererWarningChanged)
    Q_PROPERTY(bool converged READ converged NOTIFY convergedChanged)

public:
    struct SyncState
    {
        pxr::UsdStageRefPtr stage;
        pxr::GfMatrix4d view;
        pxr::GfMatrix4d projection;
        // Framing distance (eye to look-at point). The render thread only ever
        // sees the two matrices, which do not encode it; the default light rig
        // needs it to scale with the scene.
        double distance = 0.0;
        // Prims highlighted with the selection color (Storm selection pass).
        pxr::SdfPathVector selection;
        // One-shot pick request: when set, the render thread runs
        // TestIntersection with the narrowed pick matrices after the frame.
        bool hasPick = false;
        pxr::GfMatrix4d pickView;
        pxr::GfMatrix4d pickProjection;
        bool pickAppend = false;
    };

    explicit HydraViewportItem(QQuickItem* parent = nullptr);

    // Renderer plugin ids/names from the Hydra plugin registry (GUI thread).
    QStringList rendererIds() const;
    QStringList rendererNames() const;
    QString rendererName() const { return _rendererName; }
    // Non-empty when the selected renderer could not be created and the
    // viewport is drawing with a fallback instead.
    QString rendererWarning() const { return _rendererWarning; }
    Q_INVOKABLE QString currentRendererId() const { return _rendererId; }
    bool converged() const { return _converged; }

    Q_INVOKABLE void setRendererId(const QString& rendererId);
    // Camera navigation (see HydraCameraController for the Unreal-style
    // mouse model); deltas in device pixels, speed from the wheel.
    Q_INVOKABLE void frameView();
    Q_INVOKABLE void rotateAndDolly(double dx, double dy, double speed);
    Q_INVOKABLE void pan(double dx, double dy);
    Q_INVOKABLE void dolly(double factor);
    Q_INVOKABLE void fly(double dx, double dy, double speed);
    // WASD/QE flight while RMB is held (fwd/strafe/up in [-1,1] steps).
    Q_INVOKABLE void flyMove(double fwd, double strafe, double up, double speed);

    // Wired from C++ (HydraViewerWindow) after QML instantiation.
    void setDocument(Document* document) { _document = document; update(); }
    Document* document() const { return _document; }

    // ---- selection ----
    // Highlight these prims on the next frame (selection-manager mirror).
    void setSelectedPaths(const pxr::SdfPathVector& paths);

    // Start a pick at viewport coordinates (the same device-independent
    // space as QML mouse events); `append` marks a Ctrl/Shift pick. The
    // ray runs on the render thread; the hit arrives via primPicked()
    // (empty path = nothing hit).
    Q_INVOKABLE void pickAt(qreal x, qreal y, bool append);

    // Camera stage hand-over for the renderer, called on the GUI thread
    // during the window's sync phase.
    SyncState captureSyncState();

    static void registerQmlType();

Q_SIGNALS:
    void rendererChanged();
    void rendererWarningChanged();
    void convergedChanged();
    void primPicked(const QString& path, bool append);

protected:
    QQuickRhiItemRenderer* createRenderer() override;

private:
    // Invoked (queued) from the render thread.
    Q_INVOKABLE void setConverged(bool converged);
    Q_INVOKABLE void setRendererWarning(const QString& text);
    Q_INVOKABLE void forwardPrimPicked(const QString& path, bool append);

    Document* _document = nullptr;
    HydraCameraController _camera;
    pxr::UsdStageRefPtr _lastStage;   // for auto-framing when the stage changes
    QString _rendererId;      // empty = registry default (Storm)
    QString _rendererName;
    QString _rendererWarning;
    bool _converged = false;
    pxr::SdfPathVector _selection;
    // Pick request queued by pickAt(), consumed by captureSyncState().
    bool _pickPending = false;
    qreal _pickX = 0.0;
    qreal _pickY = 0.0;
    bool _pickAppend = false;
};

#endif // USDSTUDIO_HYDRAVIEWPORTITEM_H
