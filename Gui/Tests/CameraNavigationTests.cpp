// (c)2024 Juergen Riegel, mail@juergen-riegel.net
//
// Headless checks for the Unreal-5-style camera navigation model in
// HydraCameraController: Z-up upright camera, LMB rotate+dolly, MMB pan,
// RMB fly, wheel dolly. No Qt event loop needed - the controller is a
// pure value type over OpenUSD Gf math.

#include <HydraCameraController.h>
#include <HydraDefaultLight.h>
#include <HydraViewportItem.h>

#include "pxr/base/gf/matrix4d.h"
#include "pxr/base/gf/vec3d.h"

#include <QGuiApplication>
#include <QMouseEvent>
#include <QQmlApplicationEngine>
#include <QQmlEngine>
#include <QQmlError>
#include <QQuickView>
#include <QString>

#include <cmath>
#include <cstring>
#include <iostream>
#include <string_view>

namespace
{

int failures = 0;

void check(bool condition, std::string_view what)
{
    std::cout << (condition ? "PASS  " : "FAIL  ") << what << std::endl;
    if (!condition)
        ++failures;
}

bool nearEq(double a, double b, double eps = 1e-6)
{
    return std::abs(a - b) <= eps;
}

double dot(const GfVec3d& a, const GfVec3d& b)
{
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

GfVec3d cross(const GfVec3d& a, const GfVec3d& b)
{
    return GfVec3d(a[1] * b[2] - a[2] * b[1],
                   a[2] * b[0] - a[0] * b[2],
                   a[0] * b[1] - a[1] * b[0]);
}

GfVec3d forwardOf(const HydraCameraController& cam)
{
    // View direction = from eye toward target.
    return (cam.target() - cam.eye()).GetNormalized();
}

// Camera axes in world space derived from the actual view matrix the
// renderer consumes (its inverse maps camera space back to the world).
GfMatrix4d cameraToWorldMatrix(const HydraCameraController& cam)
{
    return cam.viewMatrix().GetInverse();
}

} // namespace

// Injects a real middle-button drag into the loaded Default.qml scene and
// requires the view matrix to change: proves the ViewportNavigation MouseArea
// is hit-testable and its Q_INVOKABLE navigation calls are reachable.
void checkMouseReachesQml(QQuickView& view)
{
    auto* vp = view.findChild<HydraViewportItem*>();
    check(vp != nullptr, "viewport item found in the loaded scene");
    if (!vp)
        return;

    const GfMatrix4d v0 = vp->captureSyncState().view;
    auto send = [&](QEvent::Type type, const QPointF& pos, Qt::MouseButton btn) {
        // Mirror real delivery: move events carry NoButton in button(), the
        // held button only appears in buttons().
        const Qt::MouseButton eventButton =
            type == QEvent::MouseMove ? Qt::NoButton : btn;
        const Qt::MouseButtons held =
            type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::MouseButtons(btn);
        QMouseEvent ev(type, pos, eventButton, held, Qt::NoModifier);
        QCoreApplication::sendEvent(&view, &ev);
    };
    // MMB press + 50 px move (past the 4 px drag threshold) + release.
    send(QEvent::MouseButtonPress, QPointF(400, 300), Qt::MiddleButton);
    send(QEvent::MouseMove, QPointF(450, 300), Qt::MiddleButton);
    send(QEvent::MouseButtonRelease, QPointF(450, 300), Qt::MiddleButton);

    const GfMatrix4d v1 = vp->captureSyncState().view;
    bool changed = false;
    for (int r = 0; r < 4 && !changed; ++r)
        for (int c = 0; c < 4; ++c)
            if (std::abs(v0[r][c] - v1[r][c]) > 1e-9)
                changed = true;
    check(changed, "synthetic MMB drag pans the camera (QML navigation wiring)");
}

// Headless check that the viewer QML (shared ViewportNavigation component,
// qmldir module resolution) compiles and instantiates, i.e. that every
// QML->C++ navigation call actually exists. The viewport item is created but
// never exposed, so no Vulkan/RHI work happens (runs on the standard
// `windows` Qt platform, like SceneTreeViewTests).
void runQmlSmokeChecks()
{
    int argc = 0;
    QGuiApplication app(argc, nullptr);
    Q_INIT_RESOURCE(resources);
    HydraViewportItem::registerQmlType();

    for (const char* src : { "qrc:/Default.qml", "qrc:/Viewer.qml" }) {
        // Same QML module search path the app windows use (mainwindow.cpp,
        // HydraViewerWindow.cpp): WinDeployQt copies the qml modules there.
        const QUrl url(QString::fromUtf8(src));
        bool ok = false;
        QString detail;
        if (std::strcmp(src, "qrc:/Default.qml") == 0) {
            // The main window hosts Default.qml (an Item) in a QQuickView.
            QQuickView view;
            view.setResizeMode(QQuickView::SizeRootObjectToView);
            view.resize(800, 600);
            view.engine()->addImportPath(
                QCoreApplication::applicationDirPath() + QStringLiteral("/qml"));
            view.setSource(url);
            ok = view.status() == QQuickView::Ready && view.rootObject()
                && view.errors().isEmpty();
            for (const QQmlError& e : view.errors())
                detail += e.toString() + " | ";

            if (ok)
                checkMouseReachesQml(view);
        }
        else {
            // HydraViewerWindow loads Viewer.qml (a Window) via
            // QQmlApplicationEngine; visible:false keeps it hidden here.
            QQmlApplicationEngine engine;
            engine.addImportPath(
                QCoreApplication::applicationDirPath() + QStringLiteral("/qml"));
            bool created = false;
            QObject::connect(&engine, &QQmlApplicationEngine::objectCreated,
                [&created](QObject* obj, const QUrl&) { created = obj != nullptr; });
            engine.load(url);
            ok = created && !engine.rootObjects().isEmpty();
        }
        check(ok, std::string("QML loads cleanly: ") + src
            + (detail.isEmpty() ? "" : (" -> " + detail.toStdString())));
    }
}

// The viewer's default light rig must satisfy both shipped renderers: Storm
// shades from the position (a point light), hdEmbree from the transform's +Z
// axis, which has to point from the scene toward the light.
void checkDefaultLightRig()
{
    HydraCameraController cam;
    cam.setViewportSize(800, 600);
    const GfMatrix4d view = cam.viewMatrix();
    const double dist = cam.distance();

    const HydraDefaultLightRig rig = MakeDefaultLightRig(view, dist);
    const GfMatrix4d c2w = view.GetInverse();
    const GfVec3d eye = c2w.ExtractTranslation();
    const GfVec3d up = c2w.GetRow3(1);
    const GfVec3d target = cam.target();

    GfVec3d pos(rig.position[0], rig.position[1], rig.position[2]);
    check(rig.position[3] == 1.0f, "default light position is w=1 (Storm point light)");
    check((pos - (eye + up * dist)).GetLength() < 1e-3,
        "default light sits directly above the camera, offset by the framing distance");
    check(pos[2] > eye[2], "the light is above the eye in world Z for the default pitched-down view");

    // hdEmbree: light-space +Z must point from the shaded surface to the light.
    const GfVec3d toLight = (pos - target).GetNormalized();
    const GfVec3d lightZ = rig.transform.TransformDir(GfVec3d(0, 0, 1)).GetNormalized();
    check(dot(lightZ, toLight) > 0.9999,
        "the light transform's +Z axis aims from the scene toward the light (hdEmbree)");

    // The rig must scale with zoom-out rather than staying a fixed size.
    HydraCameraController zoomedOut = cam;
    zoomedOut.dolly(4.0);
    const HydraDefaultLightRig rigFar = MakeDefaultLightRig(zoomedOut.viewMatrix(),
                                                           zoomedOut.distance());
    const GfVec3d posFar(rigFar.position[0], rigFar.position[1], rigFar.position[2]);
    check((posFar - zoomedOut.eye()).GetLength() > (pos - eye).GetLength() * 3.0,
        "the light rig scales with the framing distance");

    // A degenerate distance must still produce a usable rig.
    const HydraDefaultLightRig zero = MakeDefaultLightRig(view, 0.0);
    check(std::isfinite(double(zero.position[0])) && std::isfinite(zero.transform[0][0]),
        "a zero framing distance still yields a finite rig");
}

int main()
{
    // Navigation invokables ViewportNavigation.qml calls must exist.
    check(HydraViewportItem::staticMetaObject.indexOfMethod(
              "flyMove(double,double,double,double)") >= 0,
        "flyMove is exposed to QML");

    HydraCameraController cam;
    cam.setViewportSize(800, 600);

    // --- Default pose: upright for Z-up ---------------------------------
    // Defaults: yaw 35, pitch -20 (eye above target), distance 10.
    check(nearEq(cam.distance(), 10.0), "default distance is 10");
    const double sin20 = std::sin(20.0 * M_PI / 180.0);
    check(nearEq(cam.eye()[2], 10.0 * sin20, 1e-9),
        "default eye is above the target (negative pitch = camera up)");

    {
        const GfVec3d f = forwardOf(cam);
        const GfVec3d z(0, 0, 1);
        // No roll: the camera's up axis must align with the world up
        // projected into the view plane.
        const GfVec3d idealUp = (z - f * dot(z, f)).GetNormalized();
        const GfMatrix4d c2w = cameraToWorldMatrix(cam);
        const GfVec3d up = c2w.TransformDir(GfVec3d(0, 1, 0)).GetNormalized();
        const GfVec3d right = c2w.TransformDir(GfVec3d(1, 0, 0)).GetNormalized();
        check((up - idealUp).GetLength() < 1e-9, "default camera is upright for Z-up (no roll)");
        check(dot(right, cross(f, z).GetNormalized()) > 0.999999,
            "right axis is f x worldUp (right-handed frame)");
    }

    // --- rotateAndDolly (LMB drag) ---------------------------------------
    {
        HydraCameraController c;
        c.setViewportSize(800, 600);
        const GfVec3d f0 = forwardOf(c);
        const GfVec3d e0 = c.eye();
        c.rotateAndDolly(100.0, 0.0); // 100 px right -> view turns right
        const GfVec3d f1 = forwardOf(c);
        check((c.eye() - e0).GetLength() < 1e-9,
            "LMB turn pivots about the eye: head turn, the camera does not orbit (turn) the scene");
        // Yaw turns exactly 0.25 deg/px; measure the horizontal azimuth so
        // the (unchanged) pitch doesn't foreshorten the 3D angle.
        const double az0 = std::atan2(f0[1], f0[0]);
        const double az1 = std::atan2(f1[1], f1[0]);
        double dAz = (az1 - az0) * 180.0 / M_PI;
        if (dAz < -180.0)
            dAz += 360.0;
        check(nearEq(dAz, -25.0, 1e-6), "LMB drag right turns the view by 0.25 deg/px about +Z");
        check(nearEq(f0[2], f1[2], 1e-9), "horizontal LMB motion keeps the pitch (view z)");
        check(cross(f0, f1)[2] < 0.0, "LMB drag right turns the view clockwise about +Z (right)");
        check(nearEq(c.distance(), 10.0), "horizontal LMB motion does not change distance");
    }
    {
        HydraCameraController c;
        const GfVec3d t0 = c.target();
        c.rotateAndDolly(0.0, 50.0);  // mouse down -> dolly backward
        check(nearEq(c.distance(), 10.0 * std::exp(0.2), 1e-9),
            "LMB drag down dollies backward (distance grows exponentially)");
        check((c.target() - t0).GetLength() < 1e-9,
            "dolly slides the eye along the view axis, the look-at point stays put");
        c.rotateAndDolly(0.0, -50.0, 2.0); // mouse up, doubled speed -> forward
        check(nearEq(c.distance(), 10.0 * std::exp(0.2) * std::exp(-0.4), 1e-9),
            "LMB drag up dollies forward and speed scales the dolly");
    }

    // --- pan (MMB drag) ---------------------------------------------------
    {
        HydraCameraController c;
        c.setViewportSize(800, 600);
        const double upp = 2.0 * std::tan(45.0 * M_PI / 180.0) * 10.0 / 600.0;
        const GfVec3d right = cameraToWorldMatrix(c).TransformDir(GfVec3d(1, 0, 0));
        const GfVec3d t0 = c.target();
        c.pan(100.0, 0.0); // drag right -> scene follows cursor -> target moves left
        check(nearEq(dot(c.target() - t0, right.GetNormalized()), -100.0 * upp, 1e-9)
                && nearEq(c.target()[2], 0.0, 1e-12),
            "MMB drag right pans the target against the motion along the camera right axis");
        c.pan(0.0, 100.0); // vertical drag component moves the target along camera up
        check(dot(c.target() - t0, GfVec3d(0, 0, 1)) > 0.0,
            "vertical pan has a +Z component (camera up tilts toward world up)");
    }

    // --- fly (RMB drag) ---------------------------------------------------
    {
        HydraCameraController c;
        c.setViewportSize(800, 600);
        const GfVec3d e0 = c.eye();
        const GfVec3d f0 = forwardOf(c);
        c.fly(100.0, 0.0); // horizontal look only
        check((c.eye() - e0).GetLength() < 1e-9,
            "RMB look keeps the eye fixed (head turn, no orbiting the scene)");
        const GfVec3d f1 = forwardOf(c);
        const double az0 = std::atan2(f0[1], f0[0]);
        const double az1 = std::atan2(f1[1], f1[0]);
        double dAz = (az1 - az0) * 180.0 / M_PI;
        if (dAz < -180.0)
            dAz += 360.0;
        check(nearEq(dAz, -25.0, 1e-6), "RMB drag right looks right by 0.25 deg/px");
    }
    {
        HydraCameraController c;
        c.setViewportSize(800, 600);
        const GfVec3d e0 = c.eye();
        const GfVec3d f0 = forwardOf(c);
        c.fly(0.0, -100.0); // mouse up: raise the view and fly forward
        const GfVec3d f1 = forwardOf(c);
        check(f1[2] > f0[2], "RMB drag up raises the view direction");
        // upp = 2*tan(45deg)*10/600; the eye translates along the NEW forward.
        const double step = 100.0 * 2.0 * std::tan(45.0 * M_PI / 180.0) * 10.0 / 600.0;
        const GfVec3d de = c.eye() - e0;
        check(nearEq(de.GetLength(), step, 1e-9) && dot(de, f1) > 0.999 * step,
            "RMB drag up flies the eye forward along the (new) view direction");
        HydraCameraController c2;
        const GfVec3d e1 = c2.eye();
        c2.fly(0.0, 100.0); // mouse down: lower the view, fly backward
        check(forwardOf(c2)[2] < 0.0, "RMB drag down lowers the view direction");
        const GfVec3d de2 = c2.eye() - e1;
        check(dot(de2, forwardOf(c2)) < 0.0, "RMB drag down flies backward along the view direction");
        HydraCameraController c3;
        c3.fly(0.0, 5000.0); // extreme drag down: pitch clamps, no flip
        const double z = forwardOf(c3)[2];
        check(z < -0.999 && z > -1.0, "pitch clamp: the view never flips past straight down");
    }

    // --- flyMove (WASD/QE while RMB is held) -----------------------------
    {
        HydraCameraController c;
        c.setViewportSize(800, 600);
        // fov 90 -> unitsPerPixel*height = 2*distance, step = 1% of distance.
        const double step = 0.01 * c.distance();
        const GfVec3d f0 = forwardOf(c);
        const GfVec3d right =
            cameraToWorldMatrix(c).TransformDir(GfVec3d(1, 0, 0)).GetNormalized();
        {
            const GfVec3d t0 = c.target();
            c.flyMove(1.0, 0.0, 0.0); // W
            const GfVec3d d = c.target() - t0;
            check(nearEq(d.GetLength(), step, 1e-9) && dot(d, f0) > 0.99 * step,
                "W flies forward along the view direction");
            check(nearEq(dot(forwardOf(c), f0), 1.0, 1e-9),
                "W keeps the view orientation (mouse look stays separate)");
        }
        {
            const GfVec3d t0 = c.target();
            c.flyMove(0.0, 1.0, 0.0); // D
            const GfVec3d d = c.target() - t0;
            check(nearEq(d.GetLength(), step, 1e-9) && dot(d, right) > 0.99 * step,
                "D strafes along the camera right axis");
        }
        {
            const GfVec3d t0 = c.target();
            c.flyMove(-1.0, 0.0, 0.0, 2.0); // S at doubled wheel speed
            const GfVec3d d = c.target() - t0;
            check(nearEq(d.GetLength(), 2.0 * step, 1e-9) && dot(d, f0) < -0.99 * step,
                "S flies backward and the wheel speed scales the step");
        }
        {
            const GfVec3d t0 = c.target();
            c.flyMove(0.0, 0.0, 1.0); // E
            check(nearEq(c.target()[2] - t0[2], step, 1e-9)
                    && nearEq(c.target()[0], t0[0], 1e-9)
                    && nearEq(c.target()[1], t0[1], 1e-9),
                "E lifts the camera straight along world +Z (Z-up)");
        }
    }

    // --- dolly (wheel) -----------------------------------------------------
    {
        HydraCameraController c;
        c.dolly(0.5);
        check(nearEq(c.distance(), 5.0), "wheel dolly multiplies the distance");
        check(nearEq((c.eye() - c.target()).GetLength(), 5.0, 1e-9),
            "eye-to-target length tracks distance after dolly");
    }

    // --- frustum sanity -----------------------------------------------------
    {
        HydraCameraController c;
        c.setViewportSize(800, 600);
        const GfFrustum f = c.frustum();
        check((f.GetPosition() - c.eye()).GetLength() < 1e-9, "frustum sits at the eye");
        check(f.GetNearFar().GetMin() < c.distance() && f.GetNearFar().GetMax() > c.distance(),
            "near/far planes bracket the target distance");
        check(std::isfinite(c.projectionMatrix()[0][0]), "projection matrix is finite");
    }

    checkDefaultLightRig();
    runQmlSmokeChecks();

    std::cout << (failures ? "FAILED " : "OK     ") << failures << " failure(s)" << std::endl;
    return failures ? 1 : 0;
}
