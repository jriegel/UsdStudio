// (c)2024 Juergen Riegel, mail@juergen-riegel.net
//
// Runtime proof that the viewer's injected default light actually reaches both
// shipped renderers. The rig itself is pure math (see CameraNavigationTests);
// this test drives the real UsdImagingGLEngine over HgiVulkan, exactly like
// HydraViewportRenderer does, and reads back the color AOV: an unlit stage
// renders black, a lit one does not.
//
// Needs a Vulkan device and the Hydra plugin tree next to the executable, so
// it is skipped (exit 0) when either is missing.

#include <HydraCameraController.h>
#include <HydraDefaultLight.h>

// The Qt-free CPU conversion the viewport uses to upload the color AOV.
#include "../Src/Private/HydraAovSource.h"

#include "pxr/base/arch/systemInfo.h"
#include "pxr/base/gf/frustum.h"
#include "pxr/base/gf/half.h"
#include "pxr/base/gf/matrix4d.h"
#include "pxr/base/gf/rect2i.h"
#include "pxr/base/gf/vec2i.h"
#include "pxr/base/gf/vec3d.h"
#include "pxr/base/gf/vec3f.h"
#include "pxr/base/tf/token.h"
#include "pxr/base/vt/array.h"
#include "pxr/base/vt/value.h"
#include "pxr/imaging/hd/aov.h"
#include "pxr/imaging/hd/renderBuffer.h"
#include "pxr/imaging/hd/types.h"
#include "pxr/imaging/hgi/hgi.h"
#include "pxr/imaging/hgi/tokens.h"
#include "pxr/imaging/hgiVulkan/hgi.h"
#include "pxr/usd/sdf/path.h"
#include "pxr/usd/usd/stage.h"
#include "pxr/usd/usdGeom/mesh.h"
#include "pxr/usdImaging/usdImagingGL/engine.h"
#include "pxr/usdImaging/usdImagingGL/renderParams.h"

#include <cmath>
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <thread>
#include <utility>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <limits>
#include <string_view>
#include <vector>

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

constexpr int kW = 64;
constexpr int kH = 64;

// A quad centred on the origin, facing +Z (the default camera looks down -Z
// at it). No normals or display colors are authored: hdEmbree falls back to the
// flat face normal and a white material when lighting is on, and Storm derives
// its own normals, so the bare geometry is enough to prove the light lands.
UsdStageRefPtr makeLitTestStage()
{
    UsdStageRefPtr stage = UsdStage::CreateInMemory();
    UsdGeomMesh mesh(stage->DefinePrim(SdfPath("/LitQuad"), TfToken("Mesh")));
    mesh.CreatePointsAttr(VtValue(VtVec3fArray{
        GfVec3f(-1.0f, -1.0f, 0.0f),
        GfVec3f( 1.0f, -1.0f, 0.0f),
        GfVec3f( 1.0f,  1.0f, 0.0f),
        GfVec3f(-1.0f,  1.0f, 0.0f),
    }));
    mesh.CreateFaceVertexCountsAttr(VtValue(VtIntArray{4}));
    mesh.CreateFaceVertexIndicesAttr(VtValue(VtIntArray{0, 1, 2, 3}));
    return stage;
}

struct ImageStats
{
    double mean = -1.0;   // mean of the RGB components (alpha excluded)
    double max = 0.0;     // brightest single component
    int    lit = -1;      // pixels with any RGB component above 1/255
    int    pixels = 0;
};

// Reads the color AOV the way the display path does, in whatever component type
// the renderer chose (hdStorm uses Float16, hdEmbree Float32). Alpha must be
// excluded: both delegates write a Vec4 color AOV with alpha = 1, so averaging
// every component reports ~0.25 for a pitch-black frame.
ImageStats imageStats(UsdImagingGLEngine* engine, int width, int height,
                      bool resolveFirst)
{
    ImageStats stats;
    HdRenderBuffer* rb = engine->GetAovRenderBuffer(HdAovTokens->color);
    if (!rb || int(rb->GetWidth()) != width || int(rb->GetHeight()) != height)
        return stats;

    if (resolveFirst)
        rb->Resolve();
    const void* base = rb->Map();
    if (!base)
        return stats;

    const HdFormat format = rb->GetFormat();
    const size_t channels = HdGetComponentCount(format);
    const size_t elemSize = channels ? HdDataSizeOfFormat(format) / channels : 0;
    const bool isHalf = elemSize == 2;
    const bool isFloat = elemSize == 4;
    const bool isByte = elemSize == 1;
    if (!channels || !(isHalf || isFloat || isByte))
    {
        rb->Unmap();
        return stats;
    }

    double sum = 0.0;
    double peak = 0.0;
    int lit = 0;
    const auto* row = static_cast<const char*>(base);
    const size_t pixelSize = channels * elemSize;
    const size_t rgb = channels > 3 ? 3 : channels;
    for (int y = 0; y < height; ++y)
    {
        const char* p = row + size_t(y) * width * pixelSize;
        for (int x = 0; x < width; ++x, p += pixelSize)
        {
            bool any = false;
            for (size_t c = 0; c < rgb; ++c)
            {
                float v = 0.0f;
                if (isHalf)
                {
                    GfHalf hv;
                    std::memcpy(&hv, p + c * 2, 2);
                    v = float(hv);
                }
                else if (isFloat)
                {
                    std::memcpy(&v, p + c * 4, 4);
                }
                else
                {
                    v = float(reinterpret_cast<const uint8_t*>(p)[c]) / 255.0f;
                }
                sum += v;
                if (v > peak)
                    peak = double(v);
                if (v > 1.0 / 255.0)
                    any = true;
            }
            if (any)
                ++lit;
        }
    }
    rb->Unmap();
    stats.mean = sum / (double(width) * height * double(rgb));
    stats.max = peak;
    stats.lit = lit;
    stats.pixels = width * height;
    return stats;
}

// Renders the stage with the same engine/setting/camera sequence the viewport
// uses, and reports the color AOV both as the delegate left it (which is what a
// display path that forgets to resolve would upload) and after Resolve().
std::pair<ImageStats, ImageStats> renderLuminance(Hgi* hgi,
                                                  const UsdStageRefPtr& stage,
                                                  const std::string& rendererId)
{
    UsdImagingGLEngine::Parameters params;
    // VtValue must hold exactly Hgi*: the engine fetches it with
    // GetWithDefault<Hgi*>, which does not do polymorphic casts.
    params.driver = HdDriver{HgiTokens->renderDriver,
                             VtValue(static_cast<Hgi*>(hgi))};
    params.rendererPluginId = TfToken(rendererId);

    std::unique_ptr<UsdImagingGLEngine> engine;
    try {
        engine = std::make_unique<UsdImagingGLEngine>(params);
    } catch (const std::exception& e) {
        std::cout << "note  could not create renderer '" << rendererId
                  << "': " << e.what() << std::endl;
        return {};
    }

    // A missing plugin does not throw; the engine is simply left without one.
    if (!engine || engine->GetCurrentRendererId().IsEmpty())
    {
        std::cout << "note  renderer '" << rendererId
                  << "' is unavailable in this build" << std::endl;
        return {};
    }

    engine->SetEnablePresentation(false);
    engine->SetRendererAovs({ HdAovTokens->color });
    EnableLightingOnEngine(engine.get());
    engine->SetRenderBufferSize(GfVec2i(kW, kH));
    engine->SetRenderViewport(GfVec4d(0, 0, kW, kH));

    // The default camera pose: eye on +Z looking down -Z at the origin.
    GfMatrix4d view(1.0);
    view.SetTranslate(GfVec3d(0.0, 0.0, -5.0));
    engine->SetCameraState(view, GfFrustum().ComputeProjectionMatrix());
    SetDefaultLightOnEngine(engine.get(), MakeDefaultLightRig(view, 5.0));

    UsdImagingGLRenderParams renderParams;
    renderParams.enableLighting = true;
    renderParams.drawMode = UsdImagingGLDrawMode::DRAW_GEOM_SMOOTH;

    // hdEmbree renders progressively (samplesToConvergence = 100), so a single
    // pass may still be black. Refine until the color AOV reports convergence.
    for (int pass = 0; pass < 8; ++pass)
    {
        engine->Render(stage->GetPseudoRoot(), renderParams);
        if (engine->IsConverged())
            break;
    }

    const ImageStats raw = imageStats(engine.get(), kW, kH, false);
    const ImageStats resolved = imageStats(engine.get(), kW, kH, true);
    return {raw, resolved};
}

// Drives the engine the way the viewport does over a run of frames: the app's
// own camera (HydraCameraController framed on the stage), the same AOVs,
// the same per-frame SetCameraState + default-light hand-off + single Render,
// and the same readback. Reports the mean luminance the display would upload
// for each frame, so a pipeline that only paints black is visible as a flat
// zero trajectory.
//
// The knobs let the probe change one thing at a time against the reference read
// in renderLuminance(), which is lit: the AOV set, whether the viewport's
// camera is used, and whether the default light is re-sent every frame (the
// app gates that on the camera actually having moved).
struct FrameProbe
{
    std::string label;
    std::vector<TfToken> aovs;
    bool useAppCamera = true;
    bool resendLightEveryFrame = true;
    bool waitConverged = false;
    bool describe = false;
    // Which read the trajectory reports: the raw buffer (what a display that
    // forgets to call Resolve() would upload) or the resolved one.
    bool resolveBeforeRead = false;
    // How many extra Render() calls the convergence wait may issue, and how
    // long it sleeps between them. hdEmbree traces on its own render thread:
    // Render() only *starts* it, so a probe that reads immediately after
    // Render() returns is racing that thread. Polling with a delay separates
    // "the render thread was cancelled" from "the render thread is slow".
    int maxPasses = 8;
    int pollMs = 0;
    // Run the viewport's own AOV->texture conversion over the last frame.
    bool checkUpload = false;
};

// Defined below; the probe dumps the AOV buffers it read back.
void describeAovs(const std::string& label, UsdImagingGLEngine* engine,
                  const TfTokenVector& aovs);
void describeIdValues(const std::string& label, UsdImagingGLEngine* engine,
                      const TfTokenVector& aovs);
// Also defined below: runs the viewport's AovFillRgba16F over the color AOV.
void checkAovSourceUpload(UsdImagingGLEngine* engine, int width, int height,
                          const std::string& label);

std::vector<ImageStats> appFramesLuminance(Hgi* hgi, const UsdStageRefPtr& stage,
                                           const std::string& rendererId,
                                           int width, int height, int frames,
                                           const FrameProbe& probe)
{
    UsdImagingGLEngine::Parameters params;
    params.driver = HdDriver{HgiTokens->renderDriver,
                             VtValue(static_cast<Hgi*>(hgi))};
    params.rendererPluginId = TfToken(rendererId);

    std::unique_ptr<UsdImagingGLEngine> engine;
    try {
        engine = std::make_unique<UsdImagingGLEngine>(params);
    } catch (const std::exception& e) {
        std::cout << "note  could not create renderer '" << rendererId
                  << "': " << e.what() << std::endl;
        return {};
    }
    if (!engine || engine->GetCurrentRendererId().IsEmpty())
        return {};

    engine->SetEnablePresentation(false);
    engine->SetRendererAovs(probe.aovs);
    EnableLightingOnEngine(engine.get());
    engine->SetRenderBufferSize(GfVec2i(width, height));
    engine->SetRenderViewport(GfVec4d(0, 0, width, height));

    // The viewport's camera: fitToStage puts the look-at point at the stage
    // centre at a distance that frames the world bound. The reference pose is
    // eye on +Z looking at the origin, which is what renderLuminance uses.
    HydraCameraController camera;
    camera.setViewportSize(width, height);
    camera.fitToStage(stage);

    GfMatrix4d refView(1.0);
    refView.SetTranslate(GfVec3d(0.0, 0.0, -5.0));
    GfFrustum refFrustum;

    UsdImagingGLRenderParams renderParams;
    renderParams.enableLighting = true;
    renderParams.drawMode = UsdImagingGLDrawMode::DRAW_GEOM_SMOOTH;

    std::vector<ImageStats> trajectory;
    for (int frame = 0; frame < frames; ++frame)
    {
        const GfMatrix4d view = probe.useAppCamera ? camera.viewMatrix()
                                                  : refView;
        const GfMatrix4d proj = probe.useAppCamera
                                    ? camera.projectionMatrix()
                                    : refFrustum.ComputeProjectionMatrix();
        const double distance =
            probe.useAppCamera ? camera.distance() : 5.0;

        engine->SetCameraState(view, proj);
        if (frame == 0 || probe.resendLightEveryFrame)
        {
            SetDefaultLightOnEngine(engine.get(),
                                    MakeDefaultLightRig(view, distance));
        }
        engine->Render(stage->GetPseudoRoot(), renderParams);
        if (probe.waitConverged)
        {
            // hdEmbree only *starts* its render thread from Render(); the
            // tracing happens on that thread. Re-calling Render() does nothing
            // when nothing is dirty (HdEmbreeRenderPass::_Execute skips
            // StartRender when the scene, settings, camera, window and bindings
            // are all unchanged), so the loop must actually wait for the thread
            // to finish rather than just spin.
            for (int pass = 0; pass < probe.maxPasses
                                 && !engine->IsConverged(); ++pass)
            {
                if (probe.pollMs > 0)
                    std::this_thread::sleep_for(
                        std::chrono::milliseconds(probe.pollMs));
                engine->Render(stage->GetPseudoRoot(), renderParams);
            }
        }
        // Snapshot the raw buffer before anything resolves it: Resolve() writes
        // into the mapped buffer, so resolving first would hide the difference
        // between the two reads.
        const bool wantRaw = !probe.resolveBeforeRead;
        ImageStats raw;
        if (wantRaw)
            raw = imageStats(engine.get(), width, height,
                              /*resolveFirst=*/false);
        if (probe.describe)
        {
            describeAovs(probe.label, engine.get(), probe.aovs);
            describeIdValues(probe.label, engine.get(), probe.aovs);
            const ImageStats resolved =
                imageStats(engine.get(), width, height, /*resolveFirst=*/true);
            std::cout << "note  " << probe.label
                      << " resolvedColor mean=" << resolved.mean
                      << " lit=" << resolved.lit << "/" << resolved.pixels
                      << std::endl;
            if (wantRaw)
            {
                // Resolve() has now dirtied the buffer, so the snapshot taken
                // above is the only clean raw reading for this frame.
                trajectory.push_back(raw);
            }
            else
            {
                trajectory.push_back(resolved);
            }
        }
        else
        {
            trajectory.push_back(wantRaw ? raw
                : imageStats(engine.get(), width, height,
                              /*resolveFirst=*/true));
        }
    }
    if (probe.checkUpload)
        checkAovSourceUpload(engine.get(), width, height, probe.label);
    return trajectory;
}

// One-line summary of a single frame read.
void reportImage(const std::string& label, const ImageStats& s)
{
    std::cout << "note  " << label << " mean=" << s.mean
              << " max=" << s.max << " lit=" << s.lit << "/" << s.pixels
              << std::endl;
}

// What the engine actually handed back for each AOV the viewport asks for:
// hdEmbree refuses to render at all when a binding is unusable, and it says so
// only through the buffer it leaves behind, so the buffer state is the evidence.
void describeAovs(const std::string& label, UsdImagingGLEngine* engine,
                  const TfTokenVector& aovs)
{
    std::cout << "note  " << label << " converged="
              << (engine->IsConverged() ? "yes" : "no");
    for (const TfToken& aov : aovs)
    {
        HdRenderBuffer* rb = engine->GetAovRenderBuffer(aov);
        if (!rb)
        {
            std::cout << " " << aov.GetText() << "=<null>";
            continue;
        }
        std::cout << " " << aov.GetText() << "["
                  << rb->GetWidth() << "x" << rb->GetHeight()
                  << " " << TfEnum::GetName(rb->GetFormat())
                  << " ms=" << (rb->IsMultiSampled() ? "y" : "n")
                  << " conv=" << (rb->IsConverged() ? "y" : "n") << "]";
    }
    std::cout << std::endl;
}

// Did hdEmbree trace any rays at all? The id AOVs are written only when a ray
// hit something, so a buffer that still holds its clear value everywhere means
// the render thread never ran (or was cancelled before the first tile), while
// real ids with a black color AOV localise the fault to the color write path.
void describeIdValues(const std::string& label, UsdImagingGLEngine* engine,
                      const TfTokenVector& aovs)
{
    for (const TfToken& aov : aovs)
    {
        if (aov == HdAovTokens->color)
            continue;
        HdRenderBuffer* rb = engine->GetAovRenderBuffer(aov);
        if (!rb || rb->GetWidth() <= 0 || rb->GetHeight() <= 0)
            continue;

        const bool isInt = rb->GetFormat() == HdFormatInt32;
        const bool isFloat = rb->GetFormat() == HdFormatFloat32;
        if (!isInt && !isFloat)
            continue;

        void* mapped = rb->Map();
        const int* ints = isInt
            ? static_cast<const int*>(mapped) : nullptr;
        const float* floats = isFloat
            ? static_cast<const float*>(mapped) : nullptr;

        // primId clears to -1 and depth clears to 1.0, so anything else is a
        // hit.
        int nonClear = 0;
        int distinct = 0;
        float minDepth = std::numeric_limits<float>::max();
        float maxDepth = std::numeric_limits<float>::lowest();
        int firstNonClear = -1;
        const int n = rb->GetWidth() * rb->GetHeight();
        for (int i = 0; i < n; ++i)
        {
            if (isInt)
            {
                if (ints[i] != -1)
                {
                    if (!nonClear)
                        firstNonClear = ints[i];
                    ++nonClear;
                }
            }
            else
            {
                if (floats[i] != 1.0f)
                {
                    if (!nonClear)
                        firstNonClear = static_cast<int>(floats[i] * 1000.0f);
                    ++nonClear;
                }
                minDepth = std::min(minDepth, floats[i]);
                maxDepth = std::max(maxDepth, floats[i]);
            }
        }
        if (isInt)
        {
            std::vector<int> seen(ints, ints + n);
            std::sort(seen.begin(), seen.end());
            seen.erase(std::unique(seen.begin(), seen.end()), seen.end());
            distinct = static_cast<int>(seen.size());
        }
        rb->Unmap();

        std::cout << "note  " << label << " " << aov.GetText()
                  << " nonClear=" << nonClear << "/" << n;
        if (isInt)
            std::cout << " distinct=" << distinct
                      << " first=" << firstNonClear;
        else
            std::cout << " depthRange=[" << minDepth << "," << maxDepth << "]";
        std::cout << std::endl;
    }
}

// The viewport does not read floats, it uploads a half-float RGBA16F texture
// through the Qt-free CPU conversion in HydraAovSource. Drive that exact code
// over the Kitchen color AOV so the assertion is on the bytes the app ships to
// the GPU rather than on a reimplementation of the same loop.
void checkAovSourceUpload(UsdImagingGLEngine* engine, int width, int height,
                          const std::string& label)
{
    HdRenderBuffer* rb = engine->GetAovRenderBuffer(HdAovTokens->color);
    if (!rb || int(rb->GetWidth()) != width || int(rb->GetHeight()) != height)
    {
        check(false, label + " - the color AOV is not readable");
        return;
    }

    std::vector<uint16_t> rgba;
    if (!AovFillRgba16F(rb, width, height, rgba))
    {
        check(false, label + " - AovFillRgba16F refused the buffer");
        return;
    }
    if (rgba.size() != size_t(width) * height * 4)
    {
        check(false, label + " - AovFillRgba16F wrote the wrong texel count");
        return;
    }

    double sum = 0.0;
    int lit = 0;
    for (size_t i = 0; i < rgba.size(); i += 4)
    {
        bool any = false;
        for (int c = 0; c < 3; ++c)
        {
            GfHalf hv;
            std::memcpy(&hv, &rgba[i + c], sizeof(hv));
            const float v = float(hv);
            sum += v;
            if (v > 1.0f / 255.0f)
                any = true;
        }
        if (any)
            ++lit;
    }

    std::cout << "note  " << label << " uploaded texture mean="
              << (sum / (double(width) * height * 3.0))
              << " lit=" << lit << "/" << (width * height) << std::endl;
    check(lit > 0, label + " - the viewport's AOV upload carries a lit image");
}

// One-line summary of a frame trajectory: what the display would have uploaded
// on the first and last frames. A pipeline that only paints black shows up as
// lit=0 with mean=0.
void reportTrajectory(const std::string& label,
                      const std::vector<ImageStats>& t)
{
    if (t.empty())
    {
        std::cout << "note  " << label << " <no data>" << std::endl;
        return;
    }
    const auto& first = t.front();
    const auto& last = t.back();
    std::cout << "note  " << label << " frames=" << t.size()
              << " first[mean=" << first.mean << " max=" << first.max
              << " lit=" << first.lit << "/" << first.pixels << "]"
              << " last[mean=" << last.mean << " max=" << last.max
              << " lit=" << last.lit << "/" << last.pixels << "]"
              << std::endl;
}

} // namespace

int main()
{
    // Plug resolves its search paths relative to the directory of usd_plug.dll
    // (next to this executable): first "<exeDir>/usd", then
    // "<exeDir>/../plugin/usd", which is where the app's POST_BUILD step deploys
    // the renderer plugins. Skip (exit 0) when that tree was never deployed.
    const std::filesystem::path exeDir =
        std::filesystem::path(ArchGetExecutablePath()).parent_path();
    const bool havePlugins =
        std::filesystem::exists(exeDir / "usd") ||
        std::filesystem::exists(exeDir / ".." / "plugin" / "usd");
    if (!havePlugins)
    {
        std::cout << "SKIP  no Hydra plugin tree next to the test executable"
                  << std::endl;
        return 0;
    }

    HgiVulkan hgi;
    if (!hgi.IsBackendSupported())
    {
        std::cout << "SKIP  HgiVulkan backend not supported" << std::endl;
        return 0;
    }

    const UsdStageRefPtr stage = makeLitTestStage();

    // The viewport's AOV set vs. the minimal one, reused by the bisect below.
    const std::vector<TfToken> colorOnly{ HdAovTokens->color };
    const std::vector<TfToken> appAovs{ HdAovTokens->color, HdAovTokens->primId,
                                        HdAovTokens->depth };

    // Storm: the reference renderer, always available. Its Resolve() is a no-op,
    // so the raw and resolved reads must match.
    const auto [stormRaw, storm] =
        renderLuminance(&hgi, stage, "HdStormRendererPlugin");
    reportImage("HdStormRendererPlugin raw", stormRaw);
    reportImage("HdStormRendererPlugin resolved", storm);
    check(storm.mean >= 0.0, "Storm renders the stage (test harness works)");
    check(storm.lit > 0, "Storm shades the stage with the default light");
    check(stormRaw.lit > 0, "Storm's AOV reads back lit without Resolve()");

    // Embree: the renderer the default light was added for.
    const auto [embreeRaw, embree] =
        renderLuminance(&hgi, stage, "HdEmbreeRendererPlugin");
    if (embree.mean >= 0.0)
    {
        reportImage("HdEmbreeRendererPlugin raw", embreeRaw);
        reportImage("HdEmbreeRendererPlugin resolved", embree);
        check(embree.lit > 0, "hdEmbree shades the stage with the default light");
        // Both delegates land near the same exposure for the same rig, which
        // is the point of carrying both a position and a transform.
        check(embree.mean < storm.mean * 4.0 && embree.mean * 4.0 > storm.mean,
              "hdEmbree and Storm agree on the default light's exposure");
        // hdEmbree's color AOV is multi-sampled: Write() accumulates into a
        // separate sample buffer and Map() hands back the resolved buffer, which
        // only holds the image after Resolve() has folded the samples in. So the
        // raw read is not a contract - report it, but assert on the resolved one
        // (which is what the display path uploads).
        reportImage("HdEmbreeRendererPlugin raw (informational)", embreeRaw);

    // Bisect the difference between the lit reference read above and the black
    // frame the app produces: change one thing at a time.
    const std::vector<TfToken> colorAndDepth{ HdAovTokens->color,
                                             HdAovTokens->depth };
    const std::vector<TfToken> colorAndPrimId{ HdAovTokens->color,
                                               HdAovTokens->primId };

    auto run = [&](const std::string& label, const FrameProbe& probe)
    {
        reportTrajectory(label,
                        appFramesLuminance(&hgi, stage,
                                           "HdEmbreeRendererPlugin", kW, kH,
                                           2, probe));
    };

    auto bisect = [&](const std::vector<TfToken>& aovs, bool appCamera,
                      bool waitConverged, bool resendLight,
                      const std::string& label)
    {
        FrameProbe p;
        p.label = label;
        p.aovs = aovs;
        p.useAppCamera = appCamera;
        p.waitConverged = waitConverged;
        p.resendLightEveryFrame = resendLight;
        p.describe = true;
        run(label, p);
    };

    bisect(colorOnly, false, true, true,
           "embree color-only + ref camera + converged");
    bisect(appAovs, false, true, true,
           "embree app AOVs + ref camera + converged");
    bisect(colorOnly, true, true, true,
           "embree color-only + app camera + converged");
    bisect(appAovs, true, true, true,
           "embree app AOVs + app camera + converged");
    bisect(colorAndDepth, true, true, true,
           "embree color+depth + app camera + converged");
    bisect(colorAndPrimId, true, true, true,
           "embree color+primId + app camera + converged");
    bisect(appAovs, true, false, true,
           "embree app AOVs + app camera + single pass");
    bisect(appAovs, true, true, false,
           "embree app AOVs + app camera + light sent once");
    }
    else
    {
        std::cout << "note  hdEmbree not installed; its checks were skipped"
                  << std::endl;
    }

    // The scene the user reported black: the Kitchen set, driven exactly like
    // the viewport does. Storm is the reference (it shows a picture), so the
    // comparison says whether the app pipeline or hdEmbree is at fault.
    const std::string kitchen =
        std::string(DATA_DIR) + "/Kitchen_set/Kitchen_set.usd";
    if (UsdStageRefPtr kitchenStage = UsdStage::Open(kitchen))
    {
        FrameProbe kitchenProbe;
        kitchenProbe.aovs = appAovs;
        kitchenProbe.useAppCamera = true;
        kitchenProbe.waitConverged = true;
        kitchenProbe.describe = true;
        kitchenProbe.checkUpload = true;   // also covers the Float16 AOV branch
        kitchenProbe.label = "kitchen";

        const auto kitchenStorm =
            appFramesLuminance(&hgi, kitchenStage, "HdStormRendererPlugin",
                               128, 96, 3, kitchenProbe);
        reportTrajectory("kitchen HdStormRendererPlugin", kitchenStorm);
        check(!kitchenStorm.empty() && kitchenStorm.back().lit > 0,
              "the Kitchen set renders under Storm");

        // hdEmbree does the tracing on HdRenderThread and Render() only starts
        // it. A 1788-mesh BVH build in _PreRenderSetup can take far longer than
        // the probe's read, so give the thread a generous budget and time it:
        // if the frame lights out once the thread is allowed to finish, the
        // black image is a display-path race, not a rendering failure.
        FrameProbe patient = kitchenProbe;
        patient.resolveBeforeRead = true;
        patient.maxPasses = 40;
        patient.pollMs = 250;
        patient.checkUpload = true;
        patient.label = "kitchen hdEmbree (patient)";

        const auto t0 = std::chrono::steady_clock::now();
        const auto kitchenEmbree =
            appFramesLuminance(&hgi, kitchenStage, "HdEmbreeRendererPlugin",
                               128, 96, 3, patient);
        const double secs =
            std::chrono::duration<double>(
                std::chrono::steady_clock::now() - t0).count();
        std::cout << "note  kitchen hdEmbree wall time " << secs << "s"
                  << std::endl;
        reportTrajectory("kitchen HdEmbreeRendererPlugin", kitchenEmbree);
        check(!kitchenEmbree.empty() && kitchenEmbree.back().lit > 0,
              "the Kitchen set renders under hdEmbree");

        // One asset from the same dataset: if a lone mesh lights up quickly, the
        // fault is scale/sync churn rather than how the assets are authored.
        const std::string spoon =
            std::string(DATA_DIR) + "/Kitchen_set/assets/Spoon/Spoon.usd";
        if (UsdStageRefPtr spoonStage = UsdStage::Open(spoon))
        {
            FrameProbe quick;
            quick.aovs = appAovs;
            quick.useAppCamera = true;
            quick.waitConverged = true;
            quick.resolveBeforeRead = true;
            quick.describe = true;
            quick.maxPasses = patient.maxPasses;
            quick.pollMs = patient.pollMs;
            quick.label = "spoon hdEmbree";
            const auto spoonStats =
                appFramesLuminance(&hgi, spoonStage,
                                   "HdEmbreeRendererPlugin", 128, 96, 2, quick);
            reportTrajectory("spoon HdEmbreeRendererPlugin", spoonStats);
            check(!spoonStats.empty() && spoonStats.back().lit > 0,
                  "a single Kitchen asset renders under hdEmbree");
        }
    }
    else
    {
        std::cout << "note  " << kitchen << " not found; kitchen checks skipped"
                  << std::endl;
    }

    return failures ? 1 : 0;
}
