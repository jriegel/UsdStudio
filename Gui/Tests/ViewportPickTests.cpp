// (c)2024 Juergen Riegel, mail@juergen-riegel.net
//
// Runtime proof that the viewport's click-to-select pipeline actually works:
// a quad stage is framed with HydraCameraController (fitToStage), rendered
// through the real UsdImagingGLEngine over HgiVulkan exactly like
// HydraViewportRenderer does, and then picked with the very same
// pickMatrices()+TestIntersection() sequence the renderer's runPick() uses.
// The selection highlight is checked by comparing the color AOV with and
// without SetSelected applied.
//
// Needs a Vulkan device and the Hydra plugin tree next to the executable, so
// it is skipped (exit 0) when either is missing.

#include <HydraCameraController.h>

#include "pxr/base/gf/matrix4d.h"
#include "pxr/base/gf/vec2i.h"
#include "pxr/base/gf/vec3f.h"
#include "pxr/base/tf/token.h"
#include "pxr/base/vt/array.h"
#include "pxr/base/vt/value.h"
#include "pxr/imaging/hd/aov.h"
#include "pxr/imaging/hd/renderBuffer.h"
#include "pxr/imaging/hd/types.h"
#include "pxr/imaging/hdx/pickTask.h"
#include "pxr/imaging/hgi/hgi.h"
#include "pxr/imaging/hgi/tokens.h"
#include "pxr/imaging/hgiVulkan/hgi.h"
#include "pxr/usd/sdf/path.h"
#include "pxr/usd/usd/stage.h"
#include "pxr/usd/usdGeom/mesh.h"
#include "pxr/usdImaging/usdImagingGL/engine.h"
#include "pxr/usdImaging/usdImagingGL/renderParams.h"

#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <memory>
#include <string>
#include <string_view>
#include <thread>

PXR_NAMESPACE_USING_DIRECTIVE

namespace
{

int failures = 0;

void check(bool condition, std::string_view what)
{
    std::cout << (condition ? "PASS  " : "FAIL  ") << what << std::endl;
    if (!condition)
        ++failures;
}

constexpr int kW = 800;
constexpr int kH = 600;

// A 1x1 quad centred on the origin, facing +Z; the default Z-up camera looks
// down -Z at it, framed by fitToStage with margin, so the screen corners miss
// it.
UsdStageRefPtr makeTestStage()
{
    UsdStageRefPtr stage = UsdStage::CreateInMemory();
    UsdGeomMesh mesh(stage->DefinePrim(SdfPath("/TestQuad"), TfToken("Mesh")));
    mesh.CreatePointsAttr(VtValue(VtVec3fArray{
        GfVec3f(-0.5f, -0.5f, 0.0f),
        GfVec3f( 0.5f, -0.5f, 0.0f),
        GfVec3f( 0.5f,  0.5f, 0.0f),
        GfVec3f(-0.5f,  0.5f, 0.0f),
    }));
    mesh.CreateFaceVertexCountsAttr(VtValue(VtIntArray{4}));
    mesh.CreateFaceVertexIndicesAttr(VtValue(VtIntArray{0, 1, 2, 3}));
    return stage;
}

// Mean RGB of the color AOV (alpha excluded, Float16/Float32 handled), or
// -1 when the buffer is unavailable.
double meanColor(UsdImagingGLEngine* engine, int w, int h)
{
    HdRenderBuffer* rb = engine->GetAovRenderBuffer(HdAovTokens->color);
    if (!rb || int(rb->GetWidth()) != w || int(rb->GetHeight()) != h)
        return -1.0;
    rb->Resolve();
    const void* base = rb->Map();
    if (!base)
        return -1.0;

    const HdFormat format = rb->GetFormat();
    const size_t channels = HdGetComponentCount(format);
    const size_t elemSize = channels ? HdDataSizeOfFormat(format) / channels : 0;
    const bool isHalf = elemSize == 2;
    const bool isFloat = elemSize == 4;
    if (!channels || !(isHalf || isFloat))
    {
        rb->Unmap();
        return -1.0;
    }

    double sum = 0.0;
    const auto* p = static_cast<const char*>(base);
    const size_t pixelSize = channels * elemSize;
    const size_t rgb = channels > 3 ? 3 : channels;
    for (int i = 0; i < w * h; ++i, p += pixelSize)
    {
        for (size_t c = 0; c < rgb; ++c)
        {
            float v = 0.0f;
            if (isHalf)
            {
                GfHalf hv;
                std::memcpy(&hv, p + c * 2, 2);
                v = float(hv);
            }
            else
            {
                std::memcpy(&v, p + c * 4, 4);
            }
            sum += v;
        }
    }
    rb->Unmap();
    return sum / (double(w) * h * double(rgb));
}

} // namespace

int main()
{
    HgiVulkan hgi;
    if (!hgi.IsBackendSupported())
    {
        std::cout << "SKIP  HgiVulkan backend not supported" << std::endl;
        return 0;
    }

    UsdImagingGLEngine::Parameters params;
    params.driver = HdDriver{HgiTokens->renderDriver,
                             VtValue(static_cast<Hgi*>(&hgi))};
    params.rendererPluginId = TfToken("HdStormRendererPlugin");

    std::unique_ptr<UsdImagingGLEngine> engine;
    try {
        engine = std::make_unique<UsdImagingGLEngine>(params);
    } catch (const std::exception& e) {
        std::cout << "SKIP  could not create Storm engine: " << e.what()
                  << std::endl;
        return 0;
    }
    if (!engine || engine->GetCurrentRendererId().IsEmpty())
    {
        std::cout << "SKIP  hdStorm plugin not found next to the test"
                  << std::endl;
        return 0;
    }

    const UsdStageRefPtr stage = makeTestStage();

    // Same framing math the viewport uses for a new stage.
    HydraCameraController camera;
    camera.setViewportSize(kW, kH);
    camera.fitToStage(stage);
    const GfMatrix4d view = camera.viewMatrix();
    const GfMatrix4d proj = camera.projectionMatrix();

    // Offscreen: no presentation window (the app uses the native-window path),
    // and the same AOV set the viewport requests.
    engine->SetEnablePresentation(false);
    engine->SetRendererAovs({ HdAovTokens->color, HdAovTokens->primId,
                              HdAovTokens->depth });
    engine->SetRenderBufferSize(GfVec2i(kW, kH));
    engine->SetRenderViewport(GfVec4d(0, 0, kW, kH));
    engine->SetCameraState(view, proj);

    UsdImagingGLRenderParams renderParams;
    // Unlit flat shading keeps the baseline deterministic; what matters here
    // is geometry coverage and the selection overlay.
    renderParams.enableLighting = false;
    // The viewport renderer sets this too (engine.cpp feeds it into
    // SetEnableSelection every frame; the default is false).
    renderParams.highlight = true;

    // Storm syncs asynchronously; pump until converged like the viewer's
    // continuous redraw does.
    bool converged = false;
    for (int i = 0; i < 120 && !converged; ++i)
    {
        engine->Render(stage->GetPseudoRoot(), renderParams);
        converged = engine->IsConverged();
        std::this_thread::sleep_for(std::chrono::milliseconds(15));
    }
    check(converged, "storm converged on the test stage");

    const double unlitMean = meanColor(engine.get(), kW, kH);
    std::cout << "note  unlit mean color = " << unlitMean << std::endl;
    check(unlitMean > 0.0, "stage renders (color AOV non-black)");

    // ---- picking (exactly the runPick() sequence) -------------------------
    GfMatrix4d pickView, pickProj;
    check(camera.pickMatrices(kW * 0.5, kH * 0.5, 3.0, &pickView, &pickProj),
          "pickMatrices computes a pick frustum at the screen center");

    UsdImagingGLEngine::PickParams pickParams;
    pickParams.resolveMode = HdxPickTokens->resolveNearestToCenter;
    UsdImagingGLEngine::IntersectionResultVector hits;
    const bool any = engine->TestIntersection(
        pickParams, pickView, pickProj, stage->GetPseudoRoot(),
        UsdImagingGLRenderParams(), &hits);

    SdfPath hitPath;
    for (const auto& hit : hits)
    {
        if (hit.hitPrimPath.IsEmpty())
            continue;
        const UsdPrim prim = stage->GetPrimAtPath(hit.hitPrimPath);
        if (!prim || !prim.IsValid())
            continue;
        hitPath = hit.hitPrimPath;
        break;
    }
    check(any && hitPath == SdfPath("/TestQuad"),
          "center pick hits /TestQuad with a stage-valid path");

    // Click well outside the framed quad (top-right corner) -> miss.
    UsdImagingGLEngine::IntersectionResultVector missHits;
    const bool miss = camera.pickMatrices(kW - 2.0, 2.0, 3.0, &pickView, &pickProj)
        && engine->TestIntersection(pickParams, pickView, pickProj,
                                    stage->GetPseudoRoot(),
                                    UsdImagingGLRenderParams(), &missHits);
    bool missValid = false;
    for (const auto& hit : missHits)
    {
        if (!hit.hitPrimPath.IsEmpty() && stage->GetPrimAtPath(hit.hitPrimPath))
            missValid = true;
    }
    check(!miss || !missValid, "corner pick misses the quad");

    // ---- selection highlight ----------------------------------------------
    // Push the selection like applySelection() does and re-render: if the
    // task controller's selection colorization is live, the color AOV changes.
    engine->SetSelectionColor(GfVec4f(0.20f, 0.55f, 1.0f, 1.0f));
    engine->SetSelected(SdfPathVector{SdfPath("/TestQuad")});
    for (int i = 0; i < 12; ++i)
    {
        engine->Render(stage->GetPseudoRoot(), renderParams);
        std::this_thread::sleep_for(std::chrono::milliseconds(15));
    }
    const double selectedMean = meanColor(engine.get(), kW, kH);
    std::cout << "note  selected mean color = " << selectedMean << std::endl;
    check(selectedMean >= 0.0 && std::abs(selectedMean - unlitMean) > 1e-3,
          "SetSelected changes the rendered image (selection highlight live)");

    std::cout << (failures ? "FAILURES: " : "ALL PASSED")
              << (failures ? std::to_string(failures) : "") << std::endl;
    return failures ? 1 : 0;
}
