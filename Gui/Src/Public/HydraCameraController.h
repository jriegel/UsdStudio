#ifndef USDSTUDIO_HYDRACAMERACONTROLLER_H
#define USDSTUDIO_HYDRACAMERACONTROLLER_H

#include "pxr/pxr.h"
#include "pxr/base/gf/frustum.h"
#include "pxr/base/gf/matrix4d.h"
#include "pxr/base/gf/rotation.h"
#include "pxr/base/gf/vec3d.h"
#include "pxr/usd/usd/stage.h"

PXR_NAMESPACE_USING_DIRECTIVE

// Trackball-free, pivot-centered camera: the eye is the center of the
// rotation, the look-at point is a virtual point _distance ahead along the
// view axis. Turning the mouse turns the camera like turning your head
// (the eye stays put) - it never orbits the scene like a piece on a
// turntable. Expressed as the view/projection matrices consumed by
// UsdImagingGLEngine::SetCameraState. The world is assumed Z-up and the
// camera frame stays upright for Z-up (never rolls).
// The mouse operations mirror the Unreal 5 editor viewport model:
// rotateAndDolly (LMB drag), pan (MMB drag), fly (RMB drag), dolly (wheel).
// Pure value type: the GUI thread mutates it, the render thread only reads
// a copied pair of matrices handed over by the viewport item.
class HydraCameraController
{
public:
    void setViewportSize(double width, double height);

    // Deltas are in device pixels; `speed` is a user-controlled factor
    // (mouse wheel while dragging) that scales the dolly/fly movement.
    // LMB drag: horizontal motion turns the camera left/right about its
    // own eye (yaw about world +Z, like turning your head), vertical
    // motion dollies forward on mouse up and backward on mouse down along
    // the view axis.
    void rotateAndDolly(double dx, double dy, double speed = 1.0);
    // MMB drag: move the camera sideways in the view plane (the world
    // stays left/right/up/down of where it was).
    void pan(double dx, double dy);
    // RMB drag: look toward the motion (yaw and pitch about the eye) and
    // fly forward on mouse up / backward on mouse down along the (new)
    // view direction.
    void fly(double dx, double dy, double speed = 1.0);
    // RMB held + WASD/QE: move the camera - `fwd` along the view
    // direction (W/S), `strafe` along the camera right axis (A/D), `up`
    // along world +Z (E/Q, Z-up). The step scales with the view distance
    // and `speed`; the view orientation is unchanged.
    void flyMove(double fwd, double strafe, double up, double speed = 1.0);
    // Multiplicative dolly for the mouse wheel.
    void dolly(double factor);

    // Frames the stage's world-space bounding box (falls back to a unit
    // cube when the stage has no geometry).
    void fitToStage(const UsdStageRefPtr& stage, double time = 0.0);

    // Horizontal field of view of the (square-window) frustum, degrees.
    void setFieldOfView(double degrees);

    GfVec3d eye() const;
    GfVec3d target() const { return _target; }
    double distance() const { return _distance; }

    GfFrustum frustum() const;
    GfMatrix4d viewMatrix() const { return frustum().ComputeViewMatrix(); }
    GfMatrix4d projectionMatrix() const { return frustum().ComputeProjectionMatrix(); }

    // View/projection for a pick ray at item coordinates (x, y): the
    // frustum window is narrowed to a small rectangle (radiusPx wide)
    // around the click, so TestIntersection against these matrices hits
    // whatever covers that pixel (and is forgiving about sub-pixel misses).
    // Uses the size last passed to setViewportSize.
    bool pickMatrices(double x, double y, double radiusPx,
                      GfMatrix4d* view, GfMatrix4d* proj) const;

private:
    // Camera-to-world orientation. Composed left-to-right (OpenUSD
    // convention): the 90 deg tilt about X turns the default frustum frame
    // (looking along -Z, +Y up) into an upright Z-up pose (horizontal view,
    // +Z up); the pitch elevates/lowers the eye, then the yaw spins about
    // world +Z. Negative pitch therefore places the camera above the target
    // looking down.
    GfRotation cameraRotation() const;
    GfMatrix4d cameraToWorld() const;
    // Unit view direction (eye toward target) in world space.
    GfVec3d forward() const;
    // Turn the view about the eye itself (head turn): yaw/pitch change
    // while the eye position stays exactly fixed; the target follows the
    // view axis at the current distance.
    void rotateView(double dYaw, double dPitch);

    // Scene units covered by one screen pixel at the target distance.
    double unitsPerPixel() const;

    GfVec3d _target{ 0.0, 0.0, 0.0 };
    double _yaw = 35.0;     // degrees about world +Z (3/4 view on first fit)
    double _pitch = -20.0;  // eye elevation, negative = camera above target
    double _distance = 10.0;
    double _fov = 90.0;     // matches the GfFrustum default window (+-1)
    double _width = 1.0;
    double _height = 1.0;
};

#endif // USDSTUDIO_HYDRACAMERACONTROLLER_H
