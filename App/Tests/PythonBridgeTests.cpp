// (c)2024 Juergen Riegel, mail@juergen-riegel.net
//
// Tests the python document bridge: the 'usdstudio.app' module, the interplay
// with OpenUSD's own python bindings, and the undo integration. This is the
// proof that a script can take the live document and keep using the full pxr
// API with it. Run via ctest or the exe directly.

#include <AppContext.h>
#include <Commands/AppCommands.h>
#include <Commands/CommandError.h>
#include <Commands/CommandHistory.h>
#include <Commands/CommandRegistry.h>
#include <Commands/QueryRegistry.h>
#include <Document.h>
#include <Python/AppPython.h>

#include "Python/PythonEngine.h"

#include "pxr/base/gf/vec3f.h"
#include "pxr/base/tf/token.h"
#include "pxr/base/vt/array.h"
#include "pxr/base/vt/value.h"
#include "pxr/usd/sdf/path.h"
#include "pxr/usd/usd/attribute.h"
#include "pxr/usd/usd/prim.h"
#include "pxr/usd/usd/stage.h"
#include "pxr/usd/usdGeom/mesh.h"

#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#ifndef DATA_DIR
#define DATA_DIR "."
#endif

namespace
{
int failures = 0;

void check(bool condition, std::string_view what)
{
    std::cout << (condition ? "PASS  " : "FAIL  ") << what << std::endl;
    if (!condition)
        ++failures;
}

// Runs python code and reports the traceback when it failed.
void run(const std::string& code, std::string_view what)
{
    std::string error;
    const bool ok = runPythonCode(code, &error);
    if (!ok)
        std::cout << "      python failed: " << error << std::endl;
    check(ok, what);
}

} // namespace

int main()
{
    Document document;
    CommandHistory history;
    AppContext context{ document, history };

    CommandRegistry commands;
    QueryRegistry queries;
    registerAppCommands(commands, queries, context); // registers 'usdstudio.app'

    std::string error;
    if (!initializePython(&error))
    {
        std::cout << "FAIL  the interpreter did not start: " << error << std::endl;
        return 1;
    }

    const std::string kitchen = std::string(DATA_DIR) + "/Kitchen_set/Kitchen_set.usd";
    // Saved next to the source file so the model's relative references keep
    // resolving, and removed again at the end of the test.
    const std::filesystem::path exported =
        std::filesystem::path(DATA_DIR) / "Kitchen_set" / "_pythonBridgeTest.usda";
    const std::string exportedText = exported.generic_string();

    // ------------------------------------------------------------------
    // The dotted module name has to work inside the synthetic 'usdstudio'
    // package, and the pxr bindings have to be importable next to it.
    // ------------------------------------------------------------------
    check(runPythonCode("import usdstudio.app as app", &error), "import usdstudio.app");
    if (!error.empty())
        std::cout << "      " << error << std::endl;

    check(runPythonCode("from pxr import Usd, UsdGeom, Vt", &error), "import pxr bindings");
    if (!error.empty())
        std::cout << "      " << error << std::endl;

    // ------------------------------------------------------------------
    // Document access: load through the bridge, verify from C++ that the
    // *same* stage the GUI would show is now live.
    // ------------------------------------------------------------------
    run(
        "import usdstudio.app as app\n"
        "app.load(r'" + kitchen + "')\n"
        "app.log('loaded ' + app.file_name())\n",
        "app.load() opens the file");

    check(document.getStage() != nullptr && document.getFileName() == kitchen,
        "the document holds the stage the script loaded");
    check(history.undoDepth() == 1, "app.load() went through the undo stack");

    // ------------------------------------------------------------------
    // Interop: what comes back out of the bridge must be a real pxr object,
    // so the complete USD python API is available on the document.
    // ------------------------------------------------------------------
    check(runPythonCode(
              "import usdstudio.app as app\n"
              "from pxr import Usd, UsdGeom\n"
              "stage = app.stage()\n"
              "assert isinstance(stage, Usd.Stage), type(stage)\n"
              "root = app.root_prim()\n"
              "assert isinstance(root, Usd.Prim), type(root)\n"
              "assert root.GetPath() == '/Kitchen_set', root.GetPath()\n"
              "assert root.GetChildren()\n"
              "prim = app.prim_at('/Kitchen_set/Arch_grp')\n"
              "assert isinstance(prim, Usd.Prim) and prim.IsValid()\n"
              "assert isinstance(prim.GetChildren()[0], Usd.Prim)\n"
              "assert isinstance(stage.GetDefaultPrim(), Usd.Prim)\n",
              &error),
        "stage()/root_prim()/prim_at() return real pxr.Usd objects");
    if (!error.empty())
        std::cout << "      " << error << std::endl;

    // ------------------------------------------------------------------
    // Editing from python: define a prim and a mesh under the root prim,
    // using pxr's API on the object the bridge handed out.
    // ------------------------------------------------------------------
    check(runPythonCode(
              "import usdstudio.app as app\n"
              "from pxr import Usd, UsdGeom, Gf, Vt\n"
              "root = app.root_prim()\n"
              "leg = app.define_prim(root.GetPath().pathString + '/TableLeg')\n"
              "assert isinstance(leg, Usd.Prim) and leg.IsValid(), leg\n"
              "mesh = UsdGeom.Mesh.Define(app.stage(), leg.GetPath().AppendChild('LegMesh'))\n"
              "mesh.CreateFaceVertexCountsAttr([4])\n"
              "mesh.CreateFaceVertexIndicesAttr([0, 1, 3, 2])\n"
              "mesh.CreatePointsAttr([(-0.5, 0.0, -0.5), (0.5, 0.0, -0.5), (0.5, 1.5, -0.5), (-0.5, 1.5, -0.5)])\n"
              "assert mesh.GetPointsAttr().HasValue()\n"
              "app.log('added ' + str(leg.GetPath()) + ' and ' + str(mesh.GetPath()))\n",
              &error),
        "a prim and a mesh can be added to the root prim from python");
    if (!error.empty())
        std::cout << "      " << error << std::endl;

    if (document.getStage())
    {
        const pxr::UsdPrim leg = document.getStage()->GetPrimAtPath(pxr::SdfPath("/Kitchen_set/TableLeg"));
        check(leg && leg.IsValid(), "the prim added by python is in the document");

        const pxr::UsdPrim mesh =
            document.getStage()->GetPrimAtPath(pxr::SdfPath("/Kitchen_set/TableLeg/LegMesh"));
        check(mesh && mesh.IsA<pxr::UsdGeomMesh>(), "the mesh added by python is a UsdGeom.Mesh");
        if (mesh)
        {
            pxr::VtValue points;
            mesh.GetAttribute(pxr::TfToken("points")).Get(&points);
            check(points.IsHolding<pxr::VtArray<pxr::GfVec3f>>() &&
                    points.Get<pxr::VtArray<pxr::GfVec3f>>().size() == 4,
                "the mesh points authored in python arrived");
        }
    }

    // A pxr object handed *into* the bridge must be accepted by a C++ signature.
    check(runPythonCode(
              "import usdstudio.app as app\n"
              "from pxr import UsdGeom\n"
              "mesh = UsdGeom.Mesh(app.prim_at('/Kitchen_set/TableLeg/LegMesh'))\n"
              "beam = app.define_prim(mesh.GetPath().GetParentPath().pathString + '/LegBeam')\n"
              "assert beam.IsValid() and beam.GetPath().pathString.endswith('/LegBeam'), beam\n"
              "assert app.prim_at('/Kitchen_set/TableLeg/LegMesh').GetTypeName() == 'Mesh'\n",
              &error),
        "pxr objects can be passed back into the bridge");
    if (!error.empty())
        std::cout << "      " << error << std::endl;

    // ------------------------------------------------------------------
    // Saving through the bridge, then reading the file back from disk.
    // ------------------------------------------------------------------
    check(runPythonCode("import usdstudio.app as app\napp.save(r'" + exportedText + "')\n", &error),
        "app.save() writes the document");
    if (!error.empty())
        std::cout << "      " + error << std::endl;

    // Document::Save() exports the root layer, and USD's Export() deliberately
    // leaves the layer's dirty flag alone - so is_modified() stays true here,
    // exactly as it does for the GUI's save.
    check(document.isModified(), "the document stays modified after an export-based save()");
    check(document.getFileName() == exportedText, "app.save() re-targeted the document file");
    run(
        "import usdstudio.app as app\n"
        "assert app.is_modified()\n"
        "assert app.file_name() == r'" + exportedText + "'\n",
        "app.is_modified() and app.file_name() match the document");

    pxr::UsdStageRefPtr saved = pxr::UsdStage::Open(exportedText);
    check(saved != nullptr, "the saved file opens");
    if (saved)
    {
        const pxr::UsdPrim mesh = saved->GetPrimAtPath(pxr::SdfPath("/Kitchen_set/TableLeg/LegMesh"));
        check(mesh && mesh.IsA<pxr::UsdGeomMesh>(), "the python-authored mesh is in the saved file");
    }
    std::error_code ec;
    std::filesystem::remove(exported, ec);

    // ------------------------------------------------------------------
    // Undo integration: a script edit is undone exactly like a GUI edit.
    // ------------------------------------------------------------------
    run(
        "import usdstudio.app as app\n"
        "stage = app.stage()\n"
        "assert app.can_undo() and app.can_redo() is False\n"
        "assert stage.GetPrimAtPath('/Kitchen_set/TableLeg/LegBeam').IsValid()\n"
        "assert app.undo()\n"
        "assert not stage.GetPrimAtPath('/Kitchen_set/TableLeg/LegBeam').IsValid()\n"
        "assert app.undo()\n"
        "assert not stage.GetPrimAtPath('/Kitchen_set/TableLeg').IsValid()\n"
        "assert app.can_undo()\n", // the load is still on the stack
        "app.undo() reverts script edits one command at a time");

    check(!document.getStage() || !document.getStage()->GetPrimAtPath(pxr::SdfPath("/Kitchen_set/TableLeg")),
        "the prims added by python are gone after undo()");
    run("import usdstudio.app as app\nassert app.redo() and app.redo()\n",
        "app.redo() re-applies them");
    check(document.getStage() && document.getStage()->GetPrimAtPath(pxr::SdfPath("/Kitchen_set/TableLeg")) &&
            document.getStage()->GetPrimAtPath(pxr::SdfPath("/Kitchen_set/TableLeg/LegBeam")),
        "the prims are back after redo()");

    // ------------------------------------------------------------------
    // app.translate() runs a command, so a script move is undoable and reuses
    // the prim's existing translate op instead of stacking another one.
    // ------------------------------------------------------------------
    run("import usdstudio.app as app\n"
        "from pxr import Gf, UsdGeom\n"
        "prim = app.prim_at('/Kitchen_set/TableLeg')\n"
        "app.translate(prim, 2, -3, 1)\n"
        "ops = UsdGeom.Xformable(prim).GetOrderedXformOps()\n"
        "assert len(ops) == 1, ops\n"
        "assert ops[0].Get() == Gf.Vec3d(2, -3, 1), ops[0].Get()\n"
        "app.translate(prim, 0, 0, 0)\n"
        "ops = UsdGeom.Xformable(prim).GetOrderedXformOps()\n"
        "assert len(ops) == 1, ops\n"
        "assert ops[0].Get() == Gf.Vec3d(0, 0, 0), ops[0].Get()\n",
        "app.translate() authors one translate op and reuses it");

    run("import usdstudio.app as app\n"
        "from pxr import UsdGeom\n"
        "prim = app.prim_at('/Kitchen_set/TableLeg')\n"
        "assert app.undo() and app.undo()\n"
        "assert UsdGeom.Xformable(prim).GetOrderedXformOps() == [], 'undo should remove the op'\n",
        "two undos take the script moves back to no translate op");

    check(!document.getStage()->GetPrimAtPath(pxr::SdfPath("/Kitchen_set/TableLeg"))
             .GetAttribute(pxr::TfToken("xformOp:translate"))
             .HasAuthoredValue(),
        "undo removed the authored translate attribute");

    // ------------------------------------------------------------------
    // Errors surface as python exceptions with UsdStudio's error category,
    // and script failures reach the caller of the bridge.
    // ------------------------------------------------------------------
    std::string scriptError;
    check(!runPythonCode("import usdstudio.app as app\napp.prim_at('/Does/Not/Exist')\n", &scriptError),
        "a missing prim raises");
    check(scriptError.find("notFound") != std::string::npos,
        "the python error carries the error category");
    std::cout << "      reported: " << scriptError << std::endl;

    check(!runPythonCode("import usdstudio.app as app\napp.load('C:/nope/missing.usd')\n", &scriptError),
        "loading a missing file raises");

    // The CLI and the GUI run scripts through commands, so an AI frontend and a
    // user share one interpreter and one undo history.
    const std::vector<std::string> names = commands.commandNames();
    check(std::find(names.begin(), names.end(), "python.exec") != names.end() &&
            std::find(names.begin(), names.end(), "python.run") != names.end(),
        "python.exec and python.run are registered");

    const std::array<std::string_view, 1> execArgs{
        std::string_view("import usdstudio.app as app\napp.prim_at('/Nope')")
    };
    bool commandReported = false;
    try
    {
        history.executeAndPush(commands.create("python.exec", std::span(execArgs)));
    } catch (const CommandError& error)
    {
        commandReported = true;
        check(error.code() == ErrorCode::Failed, "a script failure is CommandError::Failed");
        check(std::string(error.hint()).find("notFound") != std::string::npos,
            "the CommandError hint carries the python traceback");
    }
    check(commandReported, "python.exec reports script errors to the caller");

    // A script file runs against the same live document.
    const std::filesystem::path script =
        std::filesystem::temp_directory_path() / "UsdStudioBridgeScript.py";
    {
        std::ofstream out(script);
        out << "import usdstudio.app as app\napp.define_prim('/BridgeRan')\napp.log('ran')\n";
    }
    // The views point into this string: generic_string() would return a
    // temporary whose buffer is freed (and reused) before create() reads it.
    const std::string scriptPath = script.generic_string();
    const std::array<std::string_view, 1> runArgs{ std::string_view(scriptPath) };
    bool runOk = true;
    try
    {
        history.executeAndPush(commands.create("python.run", std::span(runArgs)));
    } catch (const CommandError& error)
    {
        runOk = false;
        std::cout << "      python.run failed: " << error.what() << " / " << error.hint() << std::endl;
    }
    check(runOk, "python.run executes a script file");
    check(document.getStage() && document.getStage()->GetPrimAtPath(pxr::SdfPath("/BridgeRan")),
        "the script edit landed in the live document");
    std::filesystem::remove(script, ec);

    UsdStudio::Base::PythonEngine::instance().shutdown();

    std::cout << (failures == 0 ? "All python bridge tests passed.\n" : "FAILURES!\n");
    return failures == 0 ? 0 : 1;
}
