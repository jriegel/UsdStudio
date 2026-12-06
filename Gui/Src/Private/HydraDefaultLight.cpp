#include "../Public/HydraDefaultLight.h"

#include "pxr/base/gf/rotation.h"
#include "pxr/base/gf/vec3d.h"
#include "pxr/base/tf/token.h"
#include "pxr/base/vt/value.h"
#include "pxr/imaging/glf/simpleLight.h"
#include "pxr/imaging/glf/simpleMaterial.h"
#include "pxr/usdImaging/usdImagingGL/engine.h"

// The free functions are declared inside the pxr namespace in the header, so
// the definitions must open it too; a using-directive would silently define
// them at global scope and leave the callers with unresolved externs.
PXR_NAMESPACE_OPEN_SCOPE

// The light's defaults are the useful ones here and are deliberately left
// untouched: GlfSimpleLight's ambient (0.2) gives Storm a floor so backfaces
// are not pitch black, its attenuation (1,0,0) means no distance falloff and
// its 180 deg cutoff disables the spot cone, so the point light Storm builds
// behaves like a directional fill. GlfSimpleMaterial's defaults (ambient 0.2,
// diffuse 0.8, specular 0.5, shininess 32) are the classic fixed-function
// response. Passing constant material/ambient keeps
// HdxTaskControllerSceneIndex::_SetSimpleLightTaskParams from dirtying its
// params every frame.
void SetDefaultLightOnEngine(UsdImagingGLEngine* engine,
                             const HydraDefaultLightRig& rig)
{
    if (!engine)
        return;

    GlfSimpleLight light;
    light.SetPosition(rig.position);
    light.SetTransform(rig.transform);
    engine->SetLightingState({ light }, GlfSimpleMaterial(),
                             GfVec4f(0.0, 0.0, 0.0, 1.0));
}

void EnableLightingOnEngine(UsdImagingGLEngine* engine)
{
    if (!engine)
        return;
    engine->SetRendererSetting(TfToken("enableLighting"), VtValue(true));
}

// The view matrix carries the camera frame: its translation is the eye, row 1
// is the camera up and row 2 the (backward) view axis.
HydraDefaultLightRig MakeDefaultLightRig(const GfMatrix4d& view, double distance)
{
    const GfMatrix4d cameraToWorld = view.GetInverse();
    const double span = distance > 0.0 ? distance : 1.0;
    const GfVec3d eye = cameraToWorld.ExtractTranslation();
    const GfVec3d up = cameraToWorld.GetRow3(1);
    const GfVec3d viewDir = -cameraToWorld.GetRow3(2);

    // "Right above the camera", offset by the framing distance. fitToStage puts
    // the look-at point at the stage centre and the eye ~1.1 * distance away,
    // so this keeps the light outside the stage whatever its size while scaling
    // with zoom.
    const GfVec3d lightPos = eye + up * span;
    // Direction from the look-at point to the light. up and viewDir are
    // orthonormal, so this never degenerates.
    const GfVec3d towardLight = (lightPos - (eye + viewDir * span)).GetNormalized();

    HydraDefaultLightRig rig;
    rig.position = GfVec4f(lightPos[0], lightPos[1], lightPos[2], 1.0f);
    // Rotate light-space +Z onto the direction the light shines from, which is
    // what hdEmbree's distant-light sampler expects.
    rig.transform = GfMatrix4d(1.0).SetRotate(
        GfRotation(GfVec3d(0.0, 0.0, 1.0), towardLight));
    return rig;
}

PXR_NAMESPACE_CLOSE_SCOPE
