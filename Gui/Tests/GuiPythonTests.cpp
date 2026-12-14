// (c)2026 Juergen Riegel, mail@juergen-riegel.net
//
// Tests the 'usdstudio.gui' python module: reading and changing the Scene Graph
// selection from a script, and that the selected prims arrive as real
// pxr.Usd.Prim objects so the script can edit them through the USD bindings.
//
// MainWindow is not usable without a window, so the test drives the same
// mechanism it uses: a UsdStageModel plus its QItemSelectionModel behind a small
// GuiSelectionContext. Run via ctest or the exe directly.

#include "Python/GuiPython.h"
#include "UsdStageModel.h"

#include <AppContext.h>
#include <Commands/AppCommands.h>
#include <Commands/CommandHistory.h>
#include <Commands/CommandRegistry.h>
#include <Commands/QueryRegistry.h>
#include <Document.h>
#include <Python/AppPython.h>

#include "pxr/base/gf/vec3d.h"
#include "pxr/usd/sdf/path.h"
#include "pxr/usd/usd/stage.h"
#include "pxr/usd/usdGeom/xformable.h"
#include "pxr/usd/usdGeom/xformOp.h"

#include <QItemSelectionModel>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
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

void run(const std::string& code, std::string_view what)
{
    std::string error;
    const bool ok = runPythonCode(code, &error);
    if (!ok)
        std::cout << "      python failed: " << error << std::endl;
    check(ok, what);
}

// Stands in for MainWindow: the same stage model + selection model pair the
// Scene Graph dock uses, with the log captured as text.
class ModelSelectionContext : public GuiSelectionContext
{
public:
    explicit ModelSelectionContext(UsdStageModel& model)
        : stageModel(model), selection(&model)
    {
    }
    pxr::UsdStageRefPtr stage() const override
    {
        return stageModel.stage();
    }

    std::vector<pxr::SdfPath> selectedPrimPaths() const override
    {
        std::vector<pxr::SdfPath> paths;
        for (const QModelIndex& row : selection.selectedRows(UsdStageModel::NameColumn))
        {
            const pxr::SdfPath path = stageModel.pathForIndex(row);
            if (!path.IsEmpty())
                paths.push_back(path);
        }
        return paths;
    }

    void selectPrimPaths(const std::vector<pxr::SdfPath>& paths, bool extend) override
    {
        if (!extend)
            selection.clear();
        for (const pxr::SdfPath& path : paths)
        {
            const QModelIndex index = stageModel.indexForPath(path);
            if (index.isValid())
                selection.select(index, QItemSelectionModel::Select | QItemSelectionModel::Rows);
        }
    }

    void appendGuiLog(const std::string& text) override
    {
        logText += text;
    }

    const std::string& log() const { return logText; }

private:
    UsdStageModel& stageModel;
    QItemSelectionModel selection;
    std::string logText;
};

// The prims the scripts below select and move.
constexpr const char* alphaPath = "/World/Alpha";
constexpr const char* betaPath = "/World/Beta";
constexpr const char* deepPath = "/World/Alpha/Deep";

void setEnv(const char* name, const char* value)
{
#ifdef _WIN32
    _putenv_s(name, value);
#else
    setenv(name, value, 1);
#endif
}

std::vector<GfVec3d> translateValues(const UsdStageRefPtr& stage, const char* path)
{
    std::vector<GfVec3d> values;
    const UsdPrim prim = stage->GetPrimAtPath(SdfPath(path));
    if (!prim)
        return values;

    bool resetsStack = false;
    for (const UsdGeomXformOp& op : UsdGeomXformable(prim).GetOrderedXformOps(&resetsStack))
    {
        if (op.GetOpType() != UsdGeomXformOp::TypeTranslate)
            continue;
        GfVec3d value;
        if (op.Get(&value))
            values.push_back(value);
    }
    return values;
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

    UsdStageModel stageModel;
    ModelSelectionContext selectionContext(stageModel);
    registerGuiPythonModule(selectionContext); // registers 'usdstudio.gui'

    // The example scripts in Data/Scripts read their inputs from the
    // environment, and python snapshots os.environ when the interpreter starts,
    // so this has to happen before initializeGuiPython().
    setEnv("USDSTUDIO_DEMO_SCENE", DATA_DIR "/Kitchen_set/Kitchen_set.usd");
    const std::filesystem::path demoOutFile =
        std::filesystem::temp_directory_path() / "usdstudio_demo_output_test.usda";
    setEnv("USDSTUDIO_DEMO_OUTPUT", demoOutFile.string().c_str());

    std::string error;
    if (!initializeGuiPython(&error))
    {
        std::cout << "FAIL  the interpreter did not start: " << error << std::endl;
        return 1;
    }

    // --- author a document from python, then let the model shadow it --------
    run(
        "import usdstudio.app as app\n"
        "app.new_document()\n"
        "for path in ('/World', '/World/Alpha', '/World/Alpha/Deep', '/World/Beta'):\n"
        "    app.define_prim(path)\n",
        "python authored a small stage");

    // What the MainWindow ObjectsChanged handler does after every command.
    stageModel.setStage(document.getStage());
    check(stageModel.rowCount() == 1, "scene graph shows one top level prim");

    // --- scripts see both modules ------------------------------------------
    run(
        "import usdstudio.app as app\n"
        "import usdstudio.gui as gui\n"
        "assert gui.get_selection() == [], 'selection should start empty'\n",
        "usdstudio.gui imports and starts with an empty selection");

    // --- select by path, get real pxr prims back ----------------------------
    run(
        std::string("import usdstudio.gui as gui\n"
                    "from pxr import Usd\n"
                    "gui.select('") +
            alphaPath + "')\n" +
            "sel = gui.get_selection()\n" +
            "assert len(sel) == 1, 'expected one prim, got %d' % len(sel)\n" +
            "assert type(sel[0]) is Usd.Prim, 'not a pxr.Usd.Prim: %r' % type(sel[0])\n" +
            "assert sel[0].GetName() == 'Alpha', sel[0].GetName()\n",
        "select(path) selects and get_selection() returns a pxr.Usd.Prim");

    check(selectionContext.selectedPrimPaths() == std::vector<SdfPath>{ SdfPath(alphaPath) },
          "the model selection matches the script");

    // --- paths, extend, prim objects, clearing ------------------------------
    run(
        std::string("import usdstudio.app as app\n"
                    "import usdstudio.gui as gui\n"
                    "gui.select(['") +
            betaPath + "'], extend=True)\n" +
            "gui.select(app.prim_at('" + deepPath + "'), extend=True)\n" +
            "paths = gui.get_selection_paths()\n" +
            "assert sorted(paths) == sorted(['" + alphaPath + "', '" + betaPath + "', '" + deepPath +
            "']), paths\n" +
            "gui.clear_selection()\n" +
            "assert gui.get_selection_paths() == [], gui.get_selection_paths()\n",
        "select(paths/prim, extend=True) and clear_selection()");

    // --- a script edits the selected prim straight through pxr --------------
    run(
        std::string("import usdstudio.gui as gui\n"
                    "from pxr import Gf, UsdGeom\n"
                    "gui.select('") +
            betaPath + "')\n" +
            "for prim in gui.get_selection():\n" +
            "    UsdGeom.Xformable(prim).AddTranslateOp().Set(Gf.Vec3d(4, 0, 0))\n",
        "a script moved the selected prim through pxr");

    const std::vector<GfVec3d> pxrValues = translateValues(document.getStage(), betaPath);
    check(pxrValues.size() == 1 && pxrValues[0] == GfVec3d(4, 0, 0),
          "the edit made through the USD bindings reached the document");

    // --- app.translate runs a command, so it behaves like a user edit -------
    run(
        std::string("import usdstudio.app as app\n"
                    "import usdstudio.gui as gui\n"
                    "gui.select('") +
            alphaPath + "')\n" +
            "for prim in gui.get_selection():\n" +
            "    app.translate(prim, 2, -3, 1)\n" +
            "    gui.log('moved ' + prim.GetPath().pathString)\n",
        "app.translate() moved the selected prim");

    const std::vector<GfVec3d> values = translateValues(document.getStage(), alphaPath);
    check(values.size() == 1, "moving the whole selection adds one translate op");
    check(!values.empty() && values[0] == GfVec3d(2, -3, 1), "translate op value = (2, -3, 1)");
    check(selectionContext.log().find("moved /World/Alpha") != std::string::npos,
          "gui.log() reached the application log");

    // --- errors carry the UsdStudio category into python -------------------
    {
        std::string scriptError;
        const bool ok =
            runPythonCode("import usdstudio.gui as gui\ngui.select('/Does/Not/Exist')\n", &scriptError);
        check(!ok && scriptError.find("notFound") != std::string::npos,
              "selecting an unknown prim reports notFound");
    }
    {
        std::string scriptError;
        const bool ok =
            runPythonCode("import usdstudio.gui as gui\ngui.select('World/Alpha')\n", &scriptError);
        check(!ok && scriptError.find("invalidValue") != std::string::npos,
              "a relative path reports invalidValue");
    }

    // --- command edits from scripts share the UI undo history; raw pxr edits
    // --- go straight to the stage, exactly like an imported file would ------
    check(history.canUndo(), "the app.translate() edit is undoable");
    const bool undone = history.undo();
    stageModel.setStage(document.getStage());
    check(undone && translateValues(document.getStage(), alphaPath).empty(),
          "undo removed the translate op app.translate() added");
    check(translateValues(document.getStage(), betaPath).size() == 1,
          "undo leaves edits made through the pxr bindings alone");

    // --- the example scripts that ship in Data/Scripts --------------------
    // Run them exactly as the app runs them (python.run of a file), from the
    // repository copy so an example that breaks fails the build. The move script
    // runs first; the load script replaces the document with the Kitchen set.
    const std::filesystem::path scripts = SCRIPTS_DIR;
    {
        const std::filesystem::path moveScript = scripts / "demo_move_selection.py";
        selectionContext.selectPrimPaths({ SdfPath(betaPath) }, false);
        std::string scriptError;
        const bool ok = runPythonFile(moveScript.string(), &scriptError);
        if (!ok)
            std::cout << "      " << moveScript.string() << ": " << scriptError << std::endl;
        const std::vector<GfVec3d> moved = translateValues(document.getStage(), betaPath);
        check(ok && moved.size() == 1 && moved[0] == GfVec3d(4, 0, 2),
              "demo_move_selection.py moved the selected prim by (0, 0, 2)");
    }
    {
        const std::filesystem::path loadScript = scripts / "demo_load_add_save.py";
        std::error_code ec;
        std::filesystem::remove(demoOutFile, ec);

        std::string scriptError;
        const bool ok = runPythonFile(loadScript.string(), &scriptError);
        if (!ok)
            std::cout << "      " << loadScript.string() << ": " << scriptError << std::endl;
        check(ok, "demo_load_add_save.py ran on the shipped Kitchen set");

        const UsdPrim mesh = document.getStage()->GetPrimAtPath(
            SdfPath("/Kitchen_set/PythonDemo/Pyramid"));
        check(mesh && mesh.GetTypeName() == "Mesh", "the script's mesh is in the document");

        std::ifstream saved(demoOutFile);
        const std::string contents((std::istreambuf_iterator<char>(saved)),
                                   std::istreambuf_iterator<char>());
        const bool savedOk = contents.find("def Xform \"PythonDemo\"") != std::string::npos
            && contents.find("def Mesh \"Pyramid\"") != std::string::npos;
        if (!savedOk)
            std::cout << "      '" << demoOutFile.string() << "' holds " << contents.size()
                      << " byte(s)" << std::endl;
        check(savedOk, "the script saved the new prim and mesh to disk");
        std::filesystem::remove(demoOutFile, ec);
    }

    std::cout << (failures ? "FAILED " : "OK     ") << failures << " failure(s)" << std::endl;
    return failures ? 1 : 0;
}
