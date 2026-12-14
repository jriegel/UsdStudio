# (c)2026 Juergen Riegel, mail@juergen-riegel.net
"""Load a USD file into the live document, add a prim with a mesh, save it.

Run it inside the running application (File > Run Python Script...) or
headless through the CLI:

    UsdStudioCmd --command "python.run Data/Scripts/demo_load_add_save.py"

The interesting part is that everything from `app.root_prim()` on is plain
OpenUSD python: `stage`, `root` and `demo` are genuine pxr.Usd objects, so the
whole USD python API works on the document's own data.
"""

import os

from pxr import Gf, UsdGeom

import usdstudio.app as app


def _walk_up(start, depth=8):
    path = os.path.abspath(start)
    for _ in range(depth):
        yield path
        parent = os.path.dirname(path)
        if parent == path:
            return
        path = parent


def find_sample():
    """Locate the Kitchen set that ships with USDStudio.

    USDSTUDIO_DEMO_SCENE wins; otherwise look next to the script (the deployed
    copy lives in <exe>/scripts, so walk up towards the repository) and next to
    the working directory.
    """
    fromEnv = os.environ.get("USDSTUDIO_DEMO_SCENE")
    if fromEnv:
        return fromEnv

    starts = [os.path.dirname(os.path.abspath(__file__)), os.getcwd()]
    for start in starts:
        for root in _walk_up(start):
            candidate = os.path.join(root, "Data", "Kitchen_set", "Kitchen_set.usd")
            if os.path.isfile(candidate):
                return candidate
    return None


def authorPyramid(stage, path):
    """Use OpenUSD's python bindings directly on the document's stage."""
    mesh = UsdGeom.Mesh.Define(stage, path)
    mesh.CreatePointsAttr([(-0.5, -0.5, 0.0), (0.5, -0.5, 0.0),
                           (0.5, 0.5, 0.0), (-0.5, 0.5, 0.0), (0.0, 0.0, 1.0)])
    mesh.CreateFaceVertexCountsAttr([4, 3, 3, 3, 3])
    mesh.CreateFaceVertexIndicesAttr([0, 3, 2, 1, 0, 1, 4, 1, 2, 4, 2, 3, 4, 3, 0, 4])
    mesh.CreateDisplayColorAttr([Gf.Vec3f(0.9, 0.4, 0.1)])
    mesh.CreateDisplayOpacityAttr([1.0])
    return mesh


def main():
    scene = find_sample()
    if scene:
        app.load(scene)                       # undoable, like opening the file
        app.log("loaded " + scene)
    else:
        app.new_document()
        app.log("no sample found (set USDSTUDIO_DEMO_SCENE), using a new document")

    stage = app.stage()                       # pxr.Usd.Stage
    root = app.root_prim()                    # pxr.Usd.Prim (default prim or '/')
    app.log("root prim: %s (%s)" % (root.GetPath(), root.GetTypeName()))
    app.log("prims before: %d" % sum(1 for _ in stage.Traverse()))

    # app.define_prim() runs a document command: undoable, and the Scene Graph
    # dock updates exactly like for a user edit.
    rootPath = root.GetPath().pathString
    demo = app.define_prim(rootPath + "/PythonDemo", "Xform")
    app.log("added " + str(demo.GetPath()))

    # From here on it is pure pxr: author a mesh under the new prim. Note that
    # edits made through the bindings are not tracked by the command history
    # (same as an imported file); use app.define_prim()/app.translate() when a
    # step should be undoable.
    pyramid = authorPyramid(stage, demo.GetPath().pathString + "/Pyramid")
    app.log("mesh points: %d" % len(pyramid.GetPointsAttr().Get()))

    app.log("prims after: %d" % sum(1 for _ in stage.Traverse()))

    target = os.environ.get("USDSTUDIO_DEMO_OUTPUT")
    if not target:
        target = os.path.join(os.path.dirname(os.path.abspath(__file__)),
                              "demo_output.usda")
    app.save(target)
    app.log("saved %s" % app.file_name())
    app.log("undo available: %s" % app.can_undo())


main()
