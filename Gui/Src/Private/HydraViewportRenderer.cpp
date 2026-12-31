// OpenUSD must select the Vulkan platform before Qt includes Vulkan headers.
// On Linux that platform is Xlib, so <X11/Xlib.h> lands in this TU and its
// legacy macros (Status, True, CursorShape, ...) collide with Qt's identifiers.
// Include Xlib first and undef every macro that Qt also uses; the Windows
// platform pulls <windows.h> in the same way and needs the same treatment.
#include <X11/Xlib.h>

#undef Always
#undef Below
#undef Bool
#undef Complex
#undef Convex
#undef CurrentTime
#undef CursorShape
#undef Expose
#undef False
#undef FocusIn
#undef FocusOut
#undef FontChange
#undef GrayScale
#undef KeyPress
#undef KeyRelease
#undef NOMINMAX
#undef None
#undef Status
#undef Success
#undef True
#undef Unsorted

#include "HydraViewportRenderer.h"

#include "../Public/HydraDefaultLight.h"
#include "../Public/HydraViewportItem.h"

#include "pxr/base/gf/matrix4d.h"
#include "pxr/base/gf/vec4f.h"
#include "pxr/base/plug/registry.h"
#include "pxr/base/tf/token.h"
#include "pxr/base/vt/value.h"
#include "pxr/imaging/hd/aov.h"
#include "pxr/imaging/hd/renderBuffer.h"
#include "pxr/imaging/hd/tokens.h"
#include "pxr/imaging/hdx/pickTask.h"
#include "pxr/imaging/hgi/tokens.h"
#include "pxr/usd/usd/prim.h"
#include "pxr/usd/usd/stage.h"
#include "pxr/usdImaging/usdImagingGL/engine.h"
#include "pxr/usdImaging/usdImagingGL/renderParams.h"

#include <QFile>
#include <QMetaObject>
#include <rhi/qrhi.h>
#include <rhi/qshader.h>

#include "pxr/imaging/hgiVulkan/hgi.h"

PXR_NAMESPACE_USING_DIRECTIVE

namespace {
constexpr const char* kVertShader = ":/usdstudio/Shaders/viewport.vert.qsb";
constexpr const char* kFragShader = ":/usdstudio/Shaders/viewport.frag.qsb";
constexpr const char* kStormRendererId = "HdStormRendererPlugin";

QShader loadShader(const char* resource)
{
    QFile file(QString::fromLatin1(resource));
    if (!file.open(QIODevice::ReadOnly)) {
        qWarning("HydraViewer: missing shader resource %s", resource);
        return {};
    }
    QShader shader = QShader::fromSerialized(file.readAll());
    if (!shader.isValid())
        qWarning("HydraViewer: could not deserialize shader %s", resource);
    return shader;
}
} // namespace

HydraViewportRenderer::HydraViewportRenderer(HydraViewportItem* item)
    : _item(item)
{
    static const bool shadersInitialized = [] {
        Q_INIT_RESOURCE(hydra_viewer_shaders);
        return true;
    }();
    (void)shadersInitialized;
}

HydraViewportRenderer::~HydraViewportRenderer() = default;

void HydraViewportRenderer::initialize(QRhiCommandBuffer*)
{
    // Hydra's renderer-plugin registry answers from TfType lookups, and those
    // stay empty until the Plug system has registered every plugInfo.json
    // plugin's derived types. Touch the registry once, here on the render
    // thread, so the first engine construction sees HdStormRendererPlugin
    // instead of "No renderer plugins found!".
    static const bool pluginsRegistered = [] {
        PlugRegistry::GetInstance().GetAllPlugins();
        return true;
    }();
    (void)pluginsRegistered;

    // NOTE: the scene graph calls initialize() on every sync of the item, not
    // just once. Anything created here must be guarded, or the engines (which
    // capture the raw Hgi* at construction) end up rendering against freed
    // memory.
    if (!_hgi) {
        // Hgi is independent of QRhi: the render thread owns it for its whole
        // lifetime; engines keep a raw pointer to it.
        _hgi = std::make_unique<HgiVulkan>();
        if (!_hgi->IsBackendSupported()) {
            qWarning("HydraViewer: HgiVulkan backend not supported, viewport disabled");
            _hgi.reset();
            return;
        }
    }

    QRhi* rhi = this->rhi();
    if (rhi == _rhi)
        return;

    // QRhi (re)created: drop all QRhi-side resources; ensureTexture() rebuilds
    // the texture/SRB/pipeline on the next render.
    _rhi = rhi;
    _vertexData.reset();
    _sampler.reset();
    _srb.reset();
    _pipeline.reset();
    _colorTex.reset();
    _pipelineReady = false;
    _texSize = GfVec2i(0, 0);

    // Dynamic vertex buffer for the fullscreen triangle (pos.xy + uv.xy).
    _vertexData.reset(rhi->newBuffer(QRhiBuffer::Dynamic,
                                     QRhiBuffer::VertexBuffer, 3 * 16));
    _vertexData->create();
    _sampler.reset(rhi->newSampler(QRhiSampler::Linear, QRhiSampler::Linear,
                                   QRhiSampler::None, QRhiSampler::ClampToEdge,
                                   QRhiSampler::ClampToEdge));
    _sampler->create();
}

void HydraViewportRenderer::synchronize(QQuickRhiItem*)
{
    _state = _item->captureSyncState();

    QString rendererId = _item->currentRendererId();
    if (rendererId.isEmpty())
        rendererId = QStringLiteral("HdStormRendererPlugin");
    if (rendererId.toStdString() != _activeRendererId) {
        _activeRendererId = rendererId.toStdString();
        _stateDirty = true;
        // New selection: allow it to be attempted again from scratch.
        _failedRendererId.clear();
    }
}

UsdImagingGLEngine* HydraViewportRenderer::engineFor(const std::string& rendererId)
{
    auto it = _engines.find(rendererId);
    if (it != _engines.end())
        return it->second.get();

    UsdImagingGLEngine::Parameters params;
    // VtValue must hold exactly Hgi*: the engine fetches it with
    // GetWithDefault<Hgi*>, which does not do polymorphic casts.
    params.driver = HdDriver{HgiTokens->renderDriver,
                             VtValue(static_cast<Hgi*>(_hgi.get()))};
    params.rendererPluginId = TfToken(rendererId);

    std::unique_ptr<UsdImagingGLEngine> engine;
    try {
        engine = std::make_unique<UsdImagingGLEngine>(params);
    } catch (const std::exception& e) {
        qWarning("HydraViewer: failed to create renderer '%s': %s",
                 rendererId.c_str(), e.what());
    }

    // A missing plugin DLL or an unsupported plugin does *not* throw: the
    // constructor only logs (Invalid plugin id / No renderer plugins found!)
    // and leaves the engine without a renderer, which renders nothing at all.
    // GetCurrentRendererId() is empty in exactly that case.
    if (!engine || engine->GetCurrentRendererId().IsEmpty()) {
        qWarning("HydraViewer: renderer '%s' is unavailable "
                 "(plugin not loaded or unsupported)",
                 rendererId.c_str());
        return nullptr;
    }

    it = _engines.emplace(rendererId, std::move(engine)).first;
    UsdImagingGLEngine* newEngine = it->second.get();
    newEngine->SetEnablePresentation(false);
    // Storm tints SetSelected prims with this color (the tree view uses the
    // palette highlight; a fixed blue keeps both views readable).
    newEngine->SetSelectionColor(GfVec4f(0.20f, 0.55f, 1.0f, 1.0f));
    // Pin the AOV set explicitly: the task controller only seeds its
    // render-buffer prims lazily and GetRendererAovs() is advisory.
    newEngine->SetRendererAovs({ HdAovTokens->color, HdAovTokens->primId,
                                HdAovTokens->depth });
    // Legacy delegates (hdEmbree) shade with scene lights only when their
    // enableLighting render setting is on; the default is off, which leaves
    // them with the built-in camera light + ambient occlusion. Storm has no
    // such setting, so this is simply stored unused there.
    EnableLightingOnEngine(newEngine);
    _aovSource = MakeCpuAovSource();
    _stateDirty = true;
    return newEngine;
}

bool HydraViewportRenderer::ensureEngine()
{
    _engine = nullptr;

    // Known-bad selection: the plugin is not retried every frame.
    if (_activeRendererId == _failedRendererId) {
        if (std::string(kStormRendererId) == _failedRendererId)
            return false;
        _engine = engineFor(kStormRendererId);
        return _engine != nullptr;
    }

    _engine = engineFor(_activeRendererId);
    if (_engine)
        return true;

    _failedRendererId = _activeRendererId;
    reportRendererFailure();
    if (std::string(kStormRendererId) == _failedRendererId)
        return false;
    _engine = engineFor(kStormRendererId);
    return _engine != nullptr;
}

void HydraViewportRenderer::reportRendererFailure()
{
    if (!_item)
        return;

    const std::string id = _failedRendererId;
    const std::string display =
        UsdImagingGLEngine::GetRendererDisplayName(TfToken(id));
    const QString name = display.empty() ? QString::fromStdString(id)
                                         : QString::fromStdString(display);
    QMetaObject::invokeMethod(_item, "setRendererWarning", Qt::QueuedConnection,
                              Q_ARG(QString,
                                    QStringLiteral("%1 unavailable — showing Storm")
                                        .arg(name)));
}

void HydraViewportRenderer::ensureTexture(const GfVec2i& size,
                                          QRhiRenderPassDescriptor* targetRP)
{
    QRhi* rhi = this->rhi();
    if (_texSize != size || !_colorTex) {
        _texSize = size;
        _colorTex.reset(rhi->newTexture(QRhiTexture::RGBA16F,
                                        QSize(size[0], size[1])));
        _colorTex->create();

        _srb.reset(rhi->newShaderResourceBindings());
        _srb->setBindings({
            QRhiShaderResourceBinding::sampledTexture(
                1, QRhiShaderResourceBinding::FragmentStage, _colorTex.get(),
                _sampler.get()),
        });
        _srb->create();

        // The pipeline references the SRB and render-pass descriptor, so a
        // texture/swapchain change forces a (re)build.
        _pipeline.reset();
    }

    if (!_pipeline) {
        _pipeline.reset(rhi->newGraphicsPipeline());
        _pipeline->setTopology(QRhiGraphicsPipeline::TriangleStrip);
        _pipeline->setShaderStages({
            {QRhiShaderStage::Vertex, loadShader(kVertShader)},
            {QRhiShaderStage::Fragment, loadShader(kFragShader)},
        });
        // Interleaved vertex data: pos.xy at 0, uv.xy at 8 (see render()).
        QRhiVertexInputLayout vin;
        vin.setBindings({
            QRhiVertexInputBinding(16),
        });
        vin.setAttributes({
            QRhiVertexInputAttribute(0, 0, QRhiVertexInputAttribute::Float2, 0),
            QRhiVertexInputAttribute(0, 1, QRhiVertexInputAttribute::Float2, 8),
        });
        _pipeline->setVertexInputLayout(vin);
        _pipeline->setShaderResourceBindings(_srb.get());
        _pipeline->setRenderPassDescriptor(targetRP);
        _pipelineReady = _pipeline->create();
        _usedRP = targetRP;
        if (!_pipelineReady)
            qWarning("HydraViewer: composite pipeline creation failed");
    } else if (_usedRP != targetRP) {
        // Swapchain recreated (e.g. resize): rebuild against the new pass.
        _pipeline->setRenderPassDescriptor(targetRP);
        _pipelineReady = _pipeline->create();
        _usedRP = targetRP;
    }
}

// ---------------------------------------------------------------------------
// Default lighting
// ---------------------------------------------------------------------------
// Hydra shades with whatever lights the scene index exposes, and most authored
// stages carry none - which leaves Storm black and Embree with only its built-in
// ambient occlusion. Rather than authoring light prims into the user's document
// (they would appear in the scene graph and get saved), the viewer injects one
// light through the engine's legacy lighting state: UsdImagingGLEngine::SetLightingState
// copies the GlfSimpleLightVector into the task controller's *retained* scene index
// as light prims under a private path, so they exist for the renderer only.
//
// The two delegates read that single light differently, so it must satisfy both:
//   * Storm (hdSt) shades direct light from GlfSimpleLight::GetPosition() and
//     treats w != 0 as a point light at that position; its direct lighting
//     ignores the light's transform entirely.
//   * hdEmbree ignores the position and builds a distant light aimed along the
//     prim's world transform, sampled about light-space +Z (see
//     hdEmbree/renderer.cpp _EvalDistantLight), where the sampled vector points
//     from the shaded point *toward* the light.
// So the position goes above the camera and the transform aims +Z from the scene
// up to the light.

void HydraViewportRenderer::updateDefaultLight()
{
    if (!_engine)
        return;

    // The rig is derived from the camera, so it is only re-issued when the camera
    // or the active engine changed. Re-issuing dirties the injected light prim,
    // which restarts Embree's progressive render.
    if (_engine == _lightEngine &&
        GfIsClose(_state.view, _lightCamera, 1e-9) &&
        _state.distance == _lightDistance)
        return;

    const HydraDefaultLightRig rig = MakeDefaultLightRig(_state.view, _state.distance);

    // The light itself (position + transform) is handed to the engine through
    // the shared helper, which keeps the GlfSimpleLight defaults that both
    // delegates need: ambient 0.2 as a floor for Storm, no distance falloff and
    // a 180 deg cutoff so the point light behaves like a directional fill.
    SetDefaultLightOnEngine(_engine, rig);

    _lightEngine = _engine;
    _lightCamera = _state.view;
    _lightDistance = _state.distance;
}

// ---------------------------------------------------------------------------
// Selection highlight & picking
// ---------------------------------------------------------------------------
// UsdImagingGLEngine keeps the selected-paths list in its task-controller
// scene index (an override collection Storm tints at render time), so the
// selection only needs pushing when it or the active engine changed.

void HydraViewportRenderer::applySelection()
{
    if (!_engine)
        return;
    if (_engine == _selectionEngine && _appliedSelection == _state.selection)
        return;
    _engine->SetSelected(_state.selection);
    _selectionEngine = _engine;
    _appliedSelection = _state.selection;
}

void HydraViewportRenderer::runPick()
{
    if (!_engine || !_state.stage)
        return;

    // Nearest-to-center resolution inside the narrowed pick frustum; the
    // hit path is the USD (stage) path of the picked prim, usable directly
    // by the scene graph model. Note: PickParams has an empty resolveMode
    // by default and the pick task rejects it, so it must be set explicitly.
    UsdImagingGLEngine::PickParams pickParams;
    pickParams.resolveMode = HdxPickTokens->resolveNearestToCenter;
    UsdImagingGLEngine::IntersectionResultVector hits;
    _engine->TestIntersection(pickParams,
                              _state.pickView, _state.pickProjection,
                              _state.stage->GetPseudoRoot(),
                              UsdImagingGLRenderParams(), &hits);

    QString path;
    for (const auto& hit : hits) {
        if (hit.hitPrimPath.IsEmpty())
            continue;
        // Point-instancers can report scene-level paths the stage does not
        // have; the GUI side can only select real prims, so skip those.
        const UsdPrim prim = _state.stage->GetPrimAtPath(hit.hitPrimPath);
        if (!prim || !prim.IsValid())
            continue;
        path = QString::fromStdString(hit.hitPrimPath.GetAsString());
        break;
    }

    const bool append = _state.pickAppend;
    QMetaObject::invokeMethod(_item, "forwardPrimPicked", Qt::QueuedConnection,
                              Q_ARG(QString, path), Q_ARG(bool, append));
}

void HydraViewportRenderer::render(QRhiCommandBuffer* cb)
{
    QRhi* rhi = this->rhi();
    QRhiRenderTarget* rt = renderTarget();
    const QSize px = rt->pixelSize();
    const int w = px.width();
    const int h = px.height();
    if (w <= 0 || h <= 0)
        return;

    bool drew = false;
    // UsdImagingGLEngine populates its render index once, for the first stage
    // it ever renders; a document swap never re-binds an existing engine.
    // Recreate the engines whenever the document's stage changes.
    if (_state.stage != _boundStage) {
        _engines.clear();
        _engine = nullptr;
        _aovSource.reset();
        _renderBufferSize = GfVec2i(0, 0);
        _stateDirty = true;
        _failedRendererId.clear();
        _aovWarned = false;
        _selectionEngine = nullptr;
        _appliedSelection.clear();
        _boundStage = _state.stage;
    }
    if (_hgi && ensureEngine()) {
        const GfVec2i size{w, h};
        // Keep Storm's render buffer exactly at the swapchain pixel size: the
        // AOV readback in present() requires an exact match (window resizes
        // never touch _stateDirty otherwise).
        if (_stateDirty || size != _renderBufferSize) {
            _engine->SetRenderBufferSize(size);
            _engine->SetRenderViewport(GfVec4d(0, 0, w, h));
            _renderBufferSize = size;
            _stateDirty = false;
        }
        _engine->SetCameraState(_state.view, _state.projection);
        updateDefaultLight();
        applySelection();

        if (_state.stage) {
            UsdImagingGLRenderParams params;
            // The viewer always injects a default light (see updateDefaultLight),
            // so shade with it instead of the unlit fallback.
            params.enableLighting = true;
            // Selection highlighting is opt-in: the engine feeds
            // UsdImagingGLRenderParams::highlight into the task controller's
            // SetEnableSelection each frame, and it defaults to false.
            params.highlight = true;
            params.drawMode = UsdImagingGLDrawMode::DRAW_GEOM_SMOOTH;
            _engine->Render(_state.stage->GetPseudoRoot(), params);
        }

        // Pick request from the GUI thread: run the ray after the frame so
        // the engine's render index is up to date, then marshal the hit back.
        if (_state.hasPick)
            runPick();

        const bool converged = _engine->IsConverged();
        if (converged != _lastConverged) {
            _lastConverged = converged;
            QMetaObject::invokeMethod(_item, "setConverged",
                                      Qt::QueuedConnection,
                                      Q_ARG(bool, converged));
        }

        if (_state.stage) {
            ensureTexture(size, rt->renderPassDescriptor());
            QRhiResourceUpdateBatch* ru = rhi->nextResourceUpdateBatch();
            HdRenderBuffer* aov =
                _engine->GetAovRenderBuffer(HdAovTokens->color);
            // A failed upload leaves the previous frame (or black) on screen with
            // no other trace, so report the reason once per renderer selection.
            if (!_aovSource->present(aov, _colorTex.get(), w, h, ru)
                && !_aovWarned) {
                _aovWarned = true;
                qWarning("HydraViewer: color AOV unusable for renderer '%s' "
                         "(buffer %dx%d vs %dx%d, or null) - viewport stays black",
                         _activeRendererId.c_str(),
                         aov ? int(aov->GetWidth()) : 0,
                         aov ? int(aov->GetHeight()) : 0, w, h);
            }

            if (_pipelineReady) {
                // Fullscreen clip-space triangle with uv, as vertex data
                // (uv v=0 is the texture top).
                static const float kVerts[12] = {
                    -1.0f, -1.0f, 0.0f, 1.0f,
                     3.0f, -1.0f, 2.0f, 1.0f,
                    -1.0f,  3.0f, 0.0f, -1.0f,
                };
                ru->updateDynamicBuffer(_vertexData.get(), 0,
                                        sizeof(kVerts), kVerts);

                cb->beginPass(rt, QColor::fromRgbF(0.12, 0.12, 0.14, 1.0),
                              {1.0f, 0}, ru);
                cb->setGraphicsPipeline(_pipeline.get());
                cb->setShaderResources(_srb.get());
                const QRhiCommandBuffer::VertexInput vb{ _vertexData.get(), 0 };
                cb->setVertexInput(0, 1, &vb);
                cb->setViewport(QRhiViewport(0, 0, w, h));
                cb->draw(3);
                cb->endPass();
                drew = true;
            }
        }
    }

    if (!drew) {
        QRhiResourceUpdateBatch* ru = rhi->nextResourceUpdateBatch();
        cb->beginPass(rt, QColor::fromRgbF(0.12, 0.12, 0.14, 1.0), {1.0f, 0},
                      ru);
        cb->endPass();
    }

    // Continuous redraw: Storm streams samples over frames (convergence), and
    // QQuickRhiItem update() requests from input handlers were not reliably
    // scheduling a frame, so keep the loop running. update() must run on the
    // GUI thread (we are in the render thread here).
    // TODO(M2): switch to damage-based repaint with the ObjectsChanged hook.
    QMetaObject::invokeMethod(_item, [_item = _item] { _item->update(); },
                              Qt::QueuedConnection);
}
