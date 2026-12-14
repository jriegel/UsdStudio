#include "../Public/HydraCameraController.h"

#include "pxr/base/gf/bbox3d.h"
#include "pxr/base/gf/matrix4d.h"
#include "pxr/base/gf/rotation.h"
#include "pxr/base/gf/vec3d.h"
#include "pxr/base/tf/token.h"
#include "pxr/usd/usd/timeCode.h"
#include "pxr/usd/usdGeom/bboxCache.h"

#include <algorithm>
#include <cmath>

namespace
{
constexpr double kPitchLimit = 89.0;
constexpr double kLookRate = 0.25;       // degrees of view rotation per pixel
constexpr double kDollyPerPixel = 0.004; // exp() dolly exponent per pixel
}

void HydraCameraController::setViewportSize(double width, double height)
{
    _width = std::max(1.0, width);
    _height = std::max(1.0, height);
}

GfRotation HydraCameraController::cameraRotation() const
{
    const GfRotation tilt(GfVec3d(1, 0, 0), 90.0);
    const GfRotation pitch(GfVec3d(1, 0, 0), _pitch);
    const GfRotation yaw(GfVec3d(0, 0, 1), _yaw);
    return tilt * pitch * yaw;
}

GfMatrix4d HydraCameraController::cameraToWorld() const
{
    GfMatrix4d m(1.0);
    m.SetRotate(cameraRotation());
    return m;
}

GfVec3d HydraCameraController::forward() const
{
    return -cameraToWorld().TransformDir(GfVec3d(0, 0, 1)).GetNormalized();
}

double HydraCameraController::unitsPerPixel() const
{
    // Scaling with distance keeps the grab-the-scene feel resolution and
    // zoom independent.
    return 2.0 * std::tan(_fov * M_PI / 360.0) * _distance / _height;
}

void HydraCameraController::rotateView(double dYaw, double dPitch)
{
    // Head-turn: the eye stays exactly where it is and only the view
    // direction changes. The target is re-derived so it always sits
    // _distance ahead of the eye along the (new) view axis. Orbiting the
    // target instead would make the scene appear to turn like a piece on
    // a lazy Susan - turning the head is what the user expects.
    const GfVec3d e = eye();
    _yaw += dYaw;
    _pitch = std::clamp(_pitch + dPitch, -kPitchLimit, kPitchLimit);
    _target = e - cameraToWorld().TransformDir(GfVec3d(0, 0, 1)) * _distance;
}

void HydraCameraController::rotateAndDolly(double dx, double dy, double speed)
{
    // Mouse right turns the view right (clockwise seen from +Z); the eye
    // does not move. Mouse up dollies toward what the camera looks at,
    // mouse up = forward.
    rotateView(-dx * kLookRate, 0.0);
    const double s = std::max(0.05, std::max(0.0, speed));
    _distance = std::clamp(_distance * std::exp(dy * kDollyPerPixel * s), 1e-3, 1e6);
}

void HydraCameraController::pan(double dx, double dy)
{
    // Move the target in the camera's local XY plane; the scene appears to
    // follow the cursor.
    const GfMatrix4d camToWorld = cameraToWorld();
    const GfVec3d right = camToWorld.TransformDir(GfVec3d(1, 0, 0));
    const GfVec3d up = camToWorld.TransformDir(GfVec3d(0, 1, 0));
    const double upp = unitsPerPixel();
    _target += right * (-dx * upp) + up * (dy * upp);
}

void HydraCameraController::fly(double dx, double dy, double speed)
{
    // Look toward the motion: the view turns about the eye itself (head
    // turn), mouse right looks right, mouse up raises the view direction
    // (pitch increases because negative pitch means the eye looks down).
    rotateView(-dx * kLookRate, -dy * kLookRate);

    // ... and fly along the (new) view direction: mouse up flies forward.
    // Translating the target carries the eye with it (orientation fixed).
    const double s = std::max(0.05, std::max(0.0, speed));
    _target += forward() * (-dy * unitsPerPixel() * s);
}

void HydraCameraController::dolly(double factor)
{
    _distance = std::clamp(_distance * factor, 1e-3, 1e6);
}

void HydraCameraController::flyMove(double fwd, double strafe, double up, double speed)
{
    // One "tick" of the held-key repeat: scale with distance so the speed
    // feels the same at every zoom level (a few percent of the screen
    // height per tick at 60 Hz).
    const double step = unitsPerPixel() * _height * 0.005 * std::max(0.0, speed);
    const GfVec3d right = cameraToWorld().TransformDir(GfVec3d(1, 0, 0));
    _target += forward() * (fwd * step) + right * (strafe * step)
             + GfVec3d(0, 0, 1) * (up * step);
}

void HydraCameraController::fitToStage(const UsdStageRefPtr& stage, double time)
{
    GfVec3d center(0.0, 0.0, 0.0);
    double radius = 1.0;

    if (stage) {
        UsdGeomBBoxCache cache(UsdTimeCode(time),
            TfTokenVector{ TfToken("default") }, /*useExtentsHint=*/true);
        const GfBBox3d box = cache.ComputeWorldBound(stage->GetPseudoRoot());
        if (!box.GetRange().IsEmpty()) {
            const GfVec3d min = box.GetRange().GetMin();
            const GfVec3d max = box.GetRange().GetMax();
            center = 0.5 * (min + max);
            radius = 0.5 * (max - min).GetLength();
            if (radius < 1e-4)
                radius = 1.0;
        }
    }

    _target = center;
    const double halfFov = _fov * M_PI / 360.0;
    _distance = radius / std::sin(0.5 * halfFov) * 1.1;
}

void HydraCameraController::setFieldOfView(double degrees)
{
    _fov = std::clamp(degrees, 10.0, 170.0);
}

GfVec3d HydraCameraController::eye() const
{
    // The camera frame's +Z axis points from the target to the eye.
    return _target + cameraToWorld().TransformDir(GfVec3d(0, 0, 1)) * _distance;
}

GfFrustum HydraCameraController::frustum() const
{
    GfFrustum f;
    f.SetProjectionType(GfFrustum::Perspective);
    f.SetPosition(eye());
    f.SetRotation(cameraRotation());

    // GfFrustum's perspective window is specified at the fixed reference
    // plane z=1 (fov = 2*atan(halfTan)), NOT at the view distance - scaling
    // it by _distance would squeeze the field of view to ~180 degrees of
    // nothing for far views. Scale X by the viewport aspect to keep pixels
    // square.
    const double halfTan = std::tan(_fov * M_PI / 360.0);
    const double hw = halfTan * (_width / _height);
    const double hh = halfTan;
    f.SetWindow(GfRange2d(GfVec2d(-hw, -hh), GfVec2d(hw, hh)));
    f.SetViewDistance(_distance);

    // Near clips just in front of the closest geometry we can orbit to.
    const double nearPlane = std::max(1e-3, _distance * 0.001);
    f.SetNearFar(GfRange1d(nearPlane, _distance * 100.0));
    return f;
}

bool HydraCameraController::pickMatrices(double x, double y, double radiusPx,
                                         GfMatrix4d* view, GfMatrix4d* proj) const
{
    if (!view || !proj || _width < 1.0 || _height < 1.0)
        return false;

    // Click position in NDC (item y runs top-to-bottom, NDC y bottom-to-top).
    const double nx = 2.0 * x / _width - 1.0;
    const double ny = 1.0 - 2.0 * y / _height;

    // The full frustum window maps to NDC [-1,1], so one NDC unit equals
    // half the window extent in window-plane units; express the pick radius
    // (in pixels) in those units and center the window on the click ray.
    GfFrustum f = frustum();
    const GfRange2d win = f.GetWindow();
    const double hw = (win.GetMax()[0] - win.GetMin()[0]) * 0.5;
    const double hh = (win.GetMax()[1] - win.GetMin()[1]) * 0.5;
    const double cx = nx * hw;
    const double cy = ny * hh;
    const double rx = std::max(1.0, radiusPx) * 2.0 / _width * hw;
    const double ry = std::max(1.0, radiusPx) * 2.0 / _height * hh;
    f.SetWindow(GfRange2d(GfVec2d(cx - rx, cy - ry), GfVec2d(cx + rx, cy + ry)));

    *view = f.ComputeViewMatrix();
    *proj = f.ComputeProjectionMatrix();
    return true;
}
