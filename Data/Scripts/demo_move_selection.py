# (c)2026 Juergen Riegel, mail@juergen-riegel.net
"""Move whatever the user selected in the Scene Graph dock.

This is a GUI script: 'usdstudio.gui' only exists in the running application.
Select one or more prims, then run it with File > Run Python Script..., or from
a shell against the running instance:

    UsdStudioCmd --remote --command "python.run Data/Scripts/demo_move_selection.py"

`usdstudio.gui.get_selection()` returns the selected prims as pxr.Usd.Prim
objects - the same objects a pxr traversal would produce. When nothing is
selected the script falls back to the first child of the root prim.
"""

import usdstudio.app as app
import usdstudio.gui as gui

OFFSET = (0.0, 0.0, 2.0)  # stage units; the Kitchen set is Z-up


def current_translate(prim):
    """The prim's authored translate, or (0, 0, 0) when it has none."""
    attribute = prim.GetAttribute("xformOp:translate")
    if attribute and attribute.HasAuthoredValue():
        value = attribute.Get()
        if value is not None:
            return tuple(value)
    return (0.0, 0.0, 0.0)


def main():
    selection = gui.get_selection()
    if not selection:
        # Nothing selected (a headless run, or an empty view): fall back to the
        # first child of the root prim and push it back into the selection, so
        # the view shows what was moved.
        root = app.root_prim()
        children = list(root.GetChildren())
        if not children:
            app.log("nothing selected and no prim to move")
            return
        gui.select(children[0])
        selection = gui.get_selection()
        app.log("nothing was selected, using " + str(children[0].GetPath()))

    app.log("moving %d prim(s) by %s" % (len(selection), OFFSET))

    for prim in selection:
        before = current_translate(prim)
        after = tuple(a + b for a, b in zip(before, OFFSET))

        # app.translate() authors the op through a document command, so the move
        # is undoable and the Scene Graph dock updates. Writing the attribute
        # through pxr works too, but the command history would not see it.
        app.translate(prim, after[0], after[1], after[2])
        app.log("%s: %s -> %s" % (prim.GetPath(), before, after))

    app.log("selected paths: %s" % ", ".join(gui.get_selection_paths()))
    app.log("undo available: %s" % app.can_undo())


main()
