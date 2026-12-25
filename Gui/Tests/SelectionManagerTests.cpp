// (c)2026 Juergen Riegel, mail@juergen-riegel.net
//
// SelectionManager: the single selection truth shared by the Scene Graph
// tree, Hydra viewport picking and the 'usdstudio.gui' python module.
// Covers the manager semantics (dedupe, change-only signals, pick rules,
// stage rebinding) and the tree<->manager bridge exactly as MainWindow
// wires it (guard flag + UsdStageModel row realization), plus the camera
// helper that turns a click into narrowed pick matrices.
//
// Headless: no windows, run via ctest or the exe directly.

#include "Selection/SelectionManager.h"
#include "Selection/SelectionCommand.h"
#include "Commands/CommandHistory.h"
#include "UsdStageModel.h"
#include "HydraCameraController.h"

#include "pxr/base/gf/frustum.h"
#include "pxr/base/gf/vec3d.h"
#include "pxr/usd/sdf/path.h"
#include "pxr/usd/usd/stage.h"
#include "pxr/usd/usdGeom/mesh.h"

#include <QItemSelectionModel>
#include <QModelIndex>

#include <memory>

#include <cmath>
#include <iostream>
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

SdfPathVector paths(std::initializer_list<const char*> strs)
{
    SdfPathVector out;
    for (const char* s : strs)
        out.emplace_back(s);
    return out;
}

UsdStageRefPtr makeStage()
{
    UsdStageRefPtr stage = UsdStage::CreateNew("anonymous.usda");
    UsdGeomMesh::Define(stage, SdfPath("/World/Alpha"));
    UsdGeomMesh::Define(stage, SdfPath("/World/Beta"));
    UsdGeomMesh::Define(stage, SdfPath("/World/Alpha/Deep"));
    return stage;
}

// ---- manager semantics -----------------------------------------------------

void testManagerBasics()
{
    SelectionManager sel;
    int changes = 0;
    QObject::connect(&sel, &SelectionManager::selectionChanged,
                     [&]() { ++changes; });

    check(sel.isEmpty() && sel.count() == 0, "starts empty");

    // Duplicates and empty paths are dropped; order follows insertion.
    sel.setSelection(paths({"/World/Beta", "/World/Alpha", "/World/Beta"}));
    check(sel.count() == 2 && sel.selected()[0] == SdfPath("/World/Beta") &&
              sel.selected()[1] == SdfPath("/World/Alpha"),
          "setSelection dedupes, keeps order");
    check(changes == 1, "setSelection emits once");

    sel.setSelection(paths({"/World/Beta", "/World/Alpha"}));
    check(changes == 1, "identical setSelection is silent");

    sel.addSelection(paths({"/World/Beta"}));
    check(changes == 1 && sel.count() == 2, "addSelection existing is silent");

    sel.addSelection(paths({"/World/Alpha/Deep"}));
    check(changes == 2 && sel.isSelected(SdfPath("/World/Alpha/Deep")),
          "addSelection new emits");

    sel.removeSelection(paths({"/World/Alpha"}));
    check(changes == 3 && sel.count() == 2 &&
              !sel.isSelected(SdfPath("/World/Alpha")),
          "removeSelection emits once");

    sel.toggleSelection(SdfPath("/World/Alpha"));
    check(changes == 4 && sel.count() == 3, "toggle adds");
    sel.toggleSelection(SdfPath("/World/Alpha"));
    check(changes == 5 && sel.count() == 2, "toggle removes");
    sel.toggleSelection(SdfPath());
    check(changes == 5, "toggle of empty path is silent");

    sel.clearSelection();
    check(changes == 6 && sel.isEmpty(), "clearSelection emits");
    sel.clearSelection();
    check(changes == 6, "clearing an empty selection is silent");
}

void testPickRules()
{
    SelectionManager sel;
    const SdfPath alpha("/World/Alpha"), beta("/World/Beta");

    sel.applyPick(alpha, false);
    check(sel.count() == 1 && sel.isSelected(alpha), "plain pick replaces");

    sel.applyPick(beta, false);
    check(sel.count() == 1 && sel.isSelected(beta), "second plain pick replaces");

    sel.applyPick(SdfPath(), false);
    check(sel.isEmpty(), "pick miss clears");

    sel.applyPick(alpha, false);
    int changes = 0;
    QObject::connect(&sel, &SelectionManager::selectionChanged,
                     [&]() { ++changes; });
    sel.applyPick(alpha, false);
    check(changes == 0, "re-picking the only prim does not churn");

    sel.applyPick(beta, true);
    check(sel.count() == 2 && sel.isSelected(alpha) && sel.isSelected(beta),
          "append pick adds");

    sel.applyPick(beta, true);
    check(sel.count() == 1 && !sel.isSelected(beta),
          "append pick on selected prim toggles it off");

    sel.applyPick(SdfPath(), true);
    check(sel.count() == 1 && sel.isSelected(alpha),
          "append pick miss leaves selection");
}

void testStageRebinding()
{
    SelectionManager sel;
    int changes = 0;
    QObject::connect(&sel, &SelectionManager::selectionChanged,
                     [&]() { ++changes; });

    // Nothing exists to validate before a stage is bound.
    sel.setSelection(paths({"/World/Alpha", "/World/Gone"}));
    check(sel.count() == 2, "no stage: nothing pruned");

    sel.setStage(makeStage());
    check(changes == 2 && sel.count() == 1 && sel.isSelected(SdfPath("/World/Alpha")),
          "setStage prunes prims the stage does not have (emits once)");

    sel.setStage(sel.stage());
    check(changes == 2, "re-binding the same stage is silent");

    sel.setStage(UsdStageRefPtr());
    check(changes == 3 && sel.isEmpty(), "closing the document clears");
}

// ---- tree <-> manager bridge (as MainWindow wires it) ----------------------

void testTreeBridge()
{
    UsdStageModel model;
    model.setStage(makeStage());
    QItemSelectionModel selection(&model);

    SelectionManager sel;
    bool applyingFromManager = false;

    // tree -> manager (MainWindow::onTreeSelectionChanged)
    QObject::connect(&selection, &QItemSelectionModel::selectionChanged,
                     [&](const QItemSelection&, const QItemSelection&) {
                         if (applyingFromManager)
                             return;
                         SdfPathVector picked;
                         for (const QModelIndex& row :
                              selection.selectedRows(UsdStageModel::NameColumn)) {
                             const SdfPath path = model.pathForIndex(row);
                             if (!path.IsEmpty())
                                 picked.push_back(path);
                         }
                         sel.setSelection(picked);
                     });

    // manager -> tree (MainWindow::syncViewsFromSelection)
    int viewSyncs = 0;
    QObject::connect(&sel, &SelectionManager::selectionChanged, [&]() {
        ++viewSyncs;
        applyingFromManager = true;
        selection.clear();
        for (const SdfPath& path : sel.selected()) {
            const QModelIndex index = model.indexForPath(path);
            if (index.isValid())
                selection.select(index, QItemSelectionModel::Select |
                                            QItemSelectionModel::Rows);
        }
        applyingFromManager = false;
    });

    // Manager first: the tree rows light up, without echoing back.
    sel.setSelection(paths({"/World/Beta"}));
    const QModelIndex betaIndex = model.indexForPath(SdfPath("/World/Beta"));
    check(betaIndex.isValid() && selection.isSelected(betaIndex),
          "manager selection reaches the tree rows");
    check(sel.count() == 1, "tree echo did not clobber the selection");

    // Tree first: the manager adopts the rows (clear first, like a click on
    // a fresh row does in the view).
    selection.clear();
    const QModelIndex alphaIndex = model.indexForPath(SdfPath("/World/Alpha"));
    selection.select(alphaIndex,
                     QItemSelectionModel::Select | QItemSelectionModel::Rows);
    check(sel.count() == 1 && sel.isSelected(SdfPath("/World/Alpha")),
          "tree selection reaches the manager");
}

// ---- camera pick matrices ---------------------------------------------------

void testPickMatrices()
{
    HydraCameraController cam;
    cam.setViewportSize(800, 600);
    // Default pose looks at the origin from _distance along its view axis.
    const GfMatrix4d view = cam.viewMatrix();
    const GfMatrix4d proj = cam.projectionMatrix();

    GfMatrix4d pickView, pickProj;
    check(cam.pickMatrices(400.0, 300.0, 3.0, &pickView, &pickProj),
          "center pick matrices computed");

    // The look-at point sits on the camera axis: with the window centered on
    // the click it must land dead center in pick NDC. (pxr row-vector
    // convention: point * view * projection.)
    const GfVec4d clip = GfVec4d(0.0, 0.0, 0.0, 1.0) * view * pickProj;
    const GfVec3d ndc(clip[0] / clip[3], clip[1] / clip[3], clip[2] / clip[3]);
    check(std::abs(ndc[0]) < 1e-5 && std::abs(ndc[1]) < 1e-5,
          "center pick maps the view axis to NDC origin");

    // A click right/above center shifts the window that way: the view axis
    // then projects far into the opposite (lower-left) corner of pick NDC.
    check(cam.pickMatrices(780.0, 20.0, 3.0, &pickView, &pickProj),
          "off-center pick matrices computed");
    const GfVec4d clip2 = GfVec4d(0.0, 0.0, 0.0, 1.0) * view * pickProj;
    check(clip2[3] > 0.0 && clip2[0] / clip2[3] < -0.5 &&
              clip2[1] / clip2[3] < -0.5,
          "off-center pick window is centered on the click ray");

    // Degenerate inputs are rejected rather than producing a bad frustum.
    check(!cam.pickMatrices(10.0, 10.0, 3.0, nullptr, &pickProj),
          "null output pointer rejected");
}

// ---- selection changes on the shared undo/redo stack -----------------------

void testSelectionUndo()
{
    SelectionManager mgr;
    mgr.setStage(makeStage());

    // Mirrors the MainWindow bridge: every real selection change is pushed
    // as a SelectionCommand onto the same history the stage edits use.
    bool guard = false;
    CommandHistory history;

    const SdfPathVector empty;
    const SdfPathVector alpha = paths({"/World/Alpha"});
    const SdfPathVector both = paths({"/World/Alpha", "/World/Beta"});

    history.executeAndPush(std::make_unique<SelectionCommand>(mgr, guard, empty, alpha));
    check(mgr.selected() == alpha, "select /World/Alpha applied through history");

    history.executeAndPush(std::make_unique<SelectionCommand>(mgr, guard, alpha, both));
    check(mgr.selected() == both, "second selection applied through history");

    history.undo();
    check(mgr.selected() == alpha, "undo steps selection back to just Alpha");

    history.undo();
    check(mgr.isEmpty(), "second undo clears the selection");

    history.redo();
    check(mgr.selected() == alpha, "redo re-applies the first selection");

    // The 'applying' guard is only raised while a command runs, so the
    // bridge never pushes the command's own echo.
    check(!guard, "guard released after execute/undo");

    const auto descs = history.descriptions();
    check(descs.size() == 2 && descs[0] == "Select /World/Alpha" &&
              descs[1] == "Select /World/Alpha /World/Beta",
          "history shows readable selection entries");

    // A command that replays onto an already-matching selection is a no-op
    // (setSelection only emits on real change).
    SelectionCommand noop(mgr, guard, alpha, alpha);
    noop.execute();
    check(mgr.selected() == alpha && !guard, "no-op selection command stays clean");
}

} // namespace

int main()
{
    testManagerBasics();
    testPickRules();
    testStageRebinding();
    testTreeBridge();
    testPickMatrices();
    testSelectionUndo();

    std::cout << (failures == 0 ? "ALL PASSED" : "FAILURES: ") ;
    if (failures != 0)
        std::cout << failures;
    std::cout << std::endl;
    return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
