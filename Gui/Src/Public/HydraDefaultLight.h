#pragma once
// The Hydra viewer always injects one light so a scene is never unlit. It lives
// in each engine's application state (never in the document), and is derived
// from the camera. This header holds the pure value-type part of that rig so
// the geometry can be unit tested without a stage or a GPU.
//
// The two shipped renderers consume a legacy GlfSimpleLight differently, which
// is why the rig carries both a position and a transform:
//   * hdStorm shades from `position`; w = 1 makes it a point light at that spot,
//     and direct lighting ignores the prim transform.
//   * hdEmbree ignores `position` and shades from the light prim's world
//     transform, whose +Z axis must point from the shaded surface toward the
//     light (its distant-light sampler samples about light-space +Z).

#include "pxr/base/gf/matrix4d.h"
#include "pxr/base/gf/vec4f.h"
#include "pxr/pxr.h"

PXR_NAMESPACE_OPEN_SCOPE

class UsdImagingGLEngine;

struct HydraDefaultLightRig
{
    GfVec4f position;    // w = 1: a point light at this world position
    GfMatrix4d transform;
};

// Builds the rig from a view matrix and the camera's framing distance. The
// light sits directly above the camera, offset by the framing distance so it
// stays outside the stage whatever its size and scales with zoom.
HydraDefaultLightRig MakeDefaultLightRig(const GfMatrix4d& view, double distance);

// Pushes a rig into an engine's legacy lighting state. The engine copies the
// light into the task controller's *retained* scene index as a light prim under
// a private path, so it exists for the renderer only and never reaches the
// document.
void SetDefaultLightOnEngine(UsdImagingGLEngine* engine,
                             const HydraDefaultLightRig& rig);

// Turns on the renderer setting that makes legacy delegates (hdEmbree) shade
// with scene lights. Its default is off, which leaves them with only their
// built-in camera light plus ambient occlusion. Storm has no such setting, so
// the call is stored and ignored there.
void EnableLightingOnEngine(UsdImagingGLEngine* engine);

PXR_NAMESPACE_CLOSE_SCOPE
