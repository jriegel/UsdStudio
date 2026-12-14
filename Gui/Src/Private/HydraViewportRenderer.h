#pragma once
// The render-thread half of HydraViewportItem: owns the HgiVulkan instance, the
// UsdImagingGL engines (one per renderer plugin) and the QRhi composite pass.
// Hgi (and the engines built on it) are created and destroyed on the render
// thread - Hgi has strict thread affinity. Qt's QRhi owns its own Vulkan
// device; the AOV hand-off goes through HydraAovSource (CPU upload in phase A,
// zero-copy external-memory interop in phase B).

#include "HydraAovSource.h"
#include "../Public/HydraViewportItem.h"

#include "pxr/base/gf/matrix4d.h"
#include "pxr/base/gf/vec2i.h"
#include "pxr/base/gf/vec4i.h"
#include "pxr/pxr.h"

#include <QtQuick/qquickrhiitem.h>

#include <map>
#include <memory>
#include <string>

PXR_NAMESPACE_OPEN_SCOPE
class HgiVulkan;
class HdRenderBuffer;
class UsdImagingGLEngine;
PXR_NAMESPACE_CLOSE_SCOPE

class QRhi;
class QRhiGraphicsPipeline;
class QRhiShaderResourceBindings;
class QRhiTexture;
class QRhiSampler;
class QRhiBuffer;
class QRhiResourceUpdateBatch;
class QRhiRenderPassDescriptor;

class HydraViewportRenderer final : public QQuickRhiItemRenderer
{
public:
    explicit HydraViewportRenderer(HydraViewportItem* item);
    ~HydraViewportRenderer() override;

    // Qt 6.8.2 QQuickRhiItemRenderer API (cb/item still passed in).
    void initialize(QRhiCommandBuffer* cb) override;
    void synchronize(QQuickRhiItem* item) override;
    void render(QRhiCommandBuffer* cb) override;

private:
    bool ensureEngine();
    // Returns the cached/created engine for one plugin id, or nullptr when the
    // plugin could not be loaded or does not support the current Hgi.
    UsdImagingGLEngine* engineFor(const std::string& rendererId);
    // Pushes a one-line explanation of a failed renderer selection to the
    // GUI thread (HydraViewportItem::setRendererWarning).
    void reportRendererFailure();
    void ensureTexture(const GfVec2i& size, QRhiRenderPassDescriptor* targetRP);
    // Injects the viewer's default light into the active engine (see the
    // definition in the .cpp). The light lives in the engine's application
    // state, never in the document.
    void updateDefaultLight();
    // Pushes the current selection to the active engine for highlight
    // (SetSelected), only when it differs from what that engine last got.
    void applySelection();
    // Runs one TestIntersection pick with the request captured from the GUI
    // thread and forwards the hit back via HydraViewportItem::primPicked.
    void runPick();

    HydraViewportItem* _item;

    // GUI-thread snapshot (synchronize) consumed on the render thread.
    HydraViewportItem::SyncState _state;
    std::string _activeRendererId;
    // Plugin id whose engine could not be created (plugin DLL or one of its
    // dependencies missing, or the plugin rejecting the current Hgi). While
    // this selection stays active, render() draws with Storm instead of a
    // blank viewport and the item shows a warning. Cleared whenever the
    // selection or the bound stage changes, so a retry is possible.
    std::string _failedRendererId;
    bool _stateDirty = true;
    GfVec2i _renderBufferSize{0, 0};   // Storm buffer size last requested

    std::unique_ptr<HgiVulkan> _hgi;
    // QRhi the current blit resources were created against. initialize() is
    // called on *every* sync (not just once), so all one-time setup must be
    // guarded on this changing.
    QRhi* _rhi = nullptr;
    std::map<std::string, std::unique_ptr<UsdImagingGLEngine>> _engines;
    UsdImagingGLEngine* _engine = nullptr;
    // Stage the cached engines were populated with. UsdImagingGLEngine binds
    // to the first stage it renders (its internal _isPopulated gate) and never
    // repopulates on a stage swap, so the engines are recreated whenever the
    // document's stage changes.
    UsdStagePtr _boundStage;
    std::unique_ptr<HydraAovSource> _aovSource;
    // One-shot warning flag for a color AOV that present() refuses to upload
    // (null buffer or size mismatch). Reset whenever the renderer selection or
    // bound stage changes, so each attempt can warn once.
    bool _aovWarned = false;

    // Default-light bookkeeping. The light is derived from the camera, so it
    // only needs re-issuing when the camera actually changed. The framing
    // distance is not recoverable from the view matrix, so it is tracked
    // alongside it (the rig scales with it). Engines are cached per renderer
    // plugin, so the last engine the rig was pushed to is tracked too: a cached
    // engine that has not seen the current camera still needs it.
    UsdImagingGLEngine* _lightEngine = nullptr;
    GfMatrix4d _lightCamera;
    double _lightDistance = 0.0;

    // Selection highlight bookkeeping: the last engine the selection was
    // pushed to and the paths it holds (SetSelected is a retained engine
    // state, so a cached engine needs re-applying after an engine swap).
    UsdImagingGLEngine* _selectionEngine = nullptr;
    SdfPathVector _appliedSelection;

    // QRhi composite pass.
    std::unique_ptr<QRhiGraphicsPipeline> _pipeline;
    std::unique_ptr<QRhiShaderResourceBindings> _srb;
    std::unique_ptr<QRhiBuffer> _vertexData; // fullscreen-triangle verts
    std::unique_ptr<QRhiTexture> _colorTex;
    std::unique_ptr<QRhiSampler> _sampler;
    GfVec2i _texSize{0, 0};
    QRhiRenderPassDescriptor* _usedRP = nullptr;
    bool _pipelineReady = false;
    bool _lastConverged = false;
};
