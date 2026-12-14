// (c)2024 Juergen Riegel, mail@juergen-riegel.net
#include "../../Public/Python/AppPython.h"

#include "../../Public/AppContext.h"
#include "../../Public/Commands/CommandError.h"
#include "../../Public/Commands/CommandHistory.h"
#include "../../Public/Commands/CommandRegistry.h"
#include "../../Public/Commands/DocumentCommands.h"
#include "../../Public/Commands/StageEditCommands.h"
#include "../../Public/Document.h"

// The interpreter itself is owned by /Base.
#include "Python/PythonEngine.h"

#include "pxr/external/boost/python.hpp"

#include "pxr/base/gf/vec3d.h"
#include "pxr/base/tf/token.h"
#include "pxr/usd/sdf/path.h"
#include "pxr/usd/usd/prim.h"
#include "pxr/usd/usd/stage.h"

#include <array>
#include <memory>
#include <string>
#include <string_view>

// OpenUSD's own Boost.Python (its vendored, name-mangled `pxr_boost`) is what
// makes the pxr bindings usable from here: pxr registers UsdPrim,
// UsdStageRefPtr and the rest in *its* type registry, so bp::object(prim)
// hands out a genuine pxr.Usd.Prim and USD types travel between python and C++
// without a single line of conversion code of our own. A second, separately
// built Boost.Python (or pybind11) could not do that.
namespace bp = PXR_BOOST_PYTHON_NAMESPACE;

using UsdStudio::Base::PythonEngine;

PXR_NAMESPACE_USING_DIRECTIVE

namespace
{
// The document the module exposes. The GUI has one AppContext for the whole
// session; a headless tool builds one per process.
AppContext* g_context = nullptr;

Document& document() { return g_context->document; }
CommandHistory& history() { return g_context->history; }

// ------------------------------------------------------------------
// Error plumbing. A C++ exception must never leave a python frame, so the
// module registers translators that report UsdStudio's machine-readable error
// categories as python RuntimeErrors.
// ------------------------------------------------------------------

void raisePython(const char* message)
{
    PyErr_SetString(PyExc_RuntimeError, message);
}

std::string describeError(const CommandError& error)
{
    std::string text = std::string(errorCodeName(error.code())) + ": " + error.what();
    if (!error.hint().empty())
        text += " (" + error.hint() + ")";
    return text;
}

void translateCommandError(const CommandError& error)
{
    const std::string text = describeError(error);
    raisePython(text.c_str());
}

void translateStdException(const std::exception& error)
{
    // The most-derived translator wins on most compilers, but keeping the
    // dynamic check here guarantees the error category survives everywhere.
    if (const auto* commandError = dynamic_cast<const CommandError*>(&error))
        raisePython(describeError(*commandError).c_str());
    else
        raisePython(error.what());
}

// Resolved per call, so a stage swapped in by the script (or by the user) is
// always the one the script sees.
UsdStageRefPtr requireStage()
{
    UsdStageRefPtr stage = document().getStage();
    if (!stage)
        throw CommandError::precondition("The document holds no USD stage.");
    return stage;
}

// ------------------------------------------------------------------
// Module functions
// ------------------------------------------------------------------

void newDocument()
{
    history().executeAndPush(std::make_unique<NewDocumentCommand>(document()));
}

// Opens a file in the document. Undoable: undo() restores the previous stage.
void loadDocument(const std::string& fileName)
{
    history().executeAndPush(std::make_unique<OpenDocumentCommand>(document(), fileName));
}

// Saves the document. An empty name writes to the file it was loaded from.
void saveDocument(const std::string& fileName)
{
    std::string target = fileName;
    if (target.empty())
    {
        target = document().getFileName();
        if (target.empty())
        {
            throw CommandError::precondition("The document has no file name.",
                "Pass a file name to save().");
        }
    }

    history().executeAndPush(std::make_unique<SaveDocumentCommand>(document(), target));
}

bool isModified() { return document().isModified(); }

std::string documentFileName() { return document().getFileName(); }

// The live stage as a pxr.Usd.Stage.
bp::object stage() { return bp::object(requireStage()); }

// The stage's default prim when it defines one, otherwise the pseudo root ('/'),
// which is always a valid parent for define_prim().
bp::object rootPrim()
{
    const UsdStageRefPtr stage = requireStage();
    UsdPrim prim = stage->GetDefaultPrim();
    if (!prim)
        prim = stage->GetPseudoRoot();
    return bp::object(prim);
}

bp::object primAt(const std::string& pathText)
{
    const UsdStageRefPtr stage = requireStage();
    const SdfPath path(pathText);
    if (!path.IsAbsolutePath())
        throw CommandError::invalidValue("Prim path must start with '/': '" + pathText + "'.");

    const UsdPrim prim = stage->GetPrimAtPath(path);
    if (!prim)
        throw CommandError::notFound("No prim at '" + pathText + "'.");
    return bp::object(prim);
}

// Runs the same command as 'prim.define', so an edit made by a script lands in
// the undo stack and refreshes the GUI scene graph just like a user edit.
bp::object definePrim(const std::string& pathText, const std::string& typeName)
{
    history().executeAndPush(std::make_unique<PrimDefineCommand>(document(), pathText, typeName));

    const UsdPrim prim = requireStage()->GetPrimAtPath(SdfPath(pathText));
    if (!prim)
        throw CommandError::failed("Prim '" + pathText + "' was not created.");
    return bp::object(prim);
}

bp::object defineUntypedPrim(const std::string& pathText) { return definePrim(pathText, {}); }

// Authors the translate op through a command, so a script move lands in the
// same undo stack as the UI and refreshes the scene graph.
void translatePrim(const std::string& pathText, double x, double y, double z)
{
    history().executeAndPush(
        std::make_unique<PrimTranslateCommand>(document(), pathText, GfVec3d(x, y, z)));
}

// Accepts the pxr.Usd.Prim a traversal or usdstudio.gui handed out. Distinct
// name because Boost.Python takes one function pointer per bp::def.
void translatePrimObject(const UsdPrim& prim, double x, double y, double z)
{
    if (!prim)
        throw CommandError::invalidValue("The given prim is not valid.");
    translatePrim(prim.GetPath().GetAsString(), x, y, z);
}

bool undo() { return history().undo(); }
bool redo() { return history().redo(); }
bool canUndo() { return history().canUndo(); }
bool canRedo() { return history().canRedo(); }

void log(const std::string& text)
{
    PythonEngine::instance().emitOutput(text + "\n");
}

// ------------------------------------------------------------------
// Module construction
// ------------------------------------------------------------------

void defineModule()
{
    // Importing the bindings first registers pxr's types in the shared
    // Boost.Python type registry; only then can bp::object(UsdPrim) convert,
    // which is what hands out real pxr.Usd objects to scripts.
    PyObject* usdModule = PyImport_ImportModule("pxr.Usd");
    if (!usdModule)
    {
        PyErr_Clear();
        PyErr_SetString(PyExc_ImportError,
            "usdstudio.app needs the OpenUSD python bindings: 'import pxr.Usd' failed. "
            "The deployed python runtime must carry pxr (see Build.md).");
        return;
    }
    Py_DECREF(usdModule);

    // Reports document errors as python exceptions instead of letting a C++
    // exception escape through the interpreter.
    installPythonErrorTranslators();

    bp::def("new_document", &newDocument,
        "new_document()\n\nReplace the document with a fresh, empty in-memory stage. Undoable.");
    bp::def("load", &loadDocument,
        "load(file_name)\n\nOpen a USD file in the document. Undoable.");
    bp::def("save", &saveDocument,
        "save(file_name)\n\nWrite the document to disk. An empty file_name uses the file\n"
        "the document was loaded from.");

    bp::def("is_modified", &isModified,
        "is_modified()\n\nTrue when the document has unsaved changes.");
    bp::def("file_name", &documentFileName,
        "file_name()\n\nFile the document was last loaded from or saved to; empty when unsaved.");

    bp::def("stage", &stage,
        "stage()\n\nThe live document as a pxr.Usd.Stage.");
    bp::def("root_prim", &rootPrim,
        "root_prim()\n\nThe document's default prim, or the pseudo root '/' when none is set.");
    bp::def("prim_at", &primAt,
        "prim_at(path)\n\nThe pxr.Usd.Prim at an absolute prim path.");

    bp::def("define_prim", &definePrim,
        "define_prim(path, type_name)\n\nDefine (or activate) a prim. Undoable.");
    bp::def("define_prim", &defineUntypedPrim,
        "define_prim(path)\n\nDefine an untyped prim. Undoable.");

    bp::def("translate", &translatePrim,
        "translate(path, x, y, z)\n\nSet an absolute translate op on the prim at a path.\n"
        "Undoable, and the Scene Graph dock updates like for a user edit.");
    bp::def("translate", &translatePrimObject,
        "translate(prim, x, y, z)\n\nSame, for a pxr.Usd.Prim from stage traversal or\n"
        "usdstudio.gui.get_selection().");

    bp::def("undo", &undo, "undo()\n\nUndo the last document edit; False when there is none.");
    bp::def("redo", &redo, "redo()\n\nRedo the last undone edit; False when there is none.");
    bp::def("can_undo", &canUndo, "can_undo()\n\nTrue when an undo is available.");
    bp::def("can_redo", &canRedo, "can_redo()\n\nTrue when a redo is available.");

    bp::def("log", &log,
        "log(text)\n\nWrite text to the application's script output.");
}

PyObject* initModule()
{
    // The module name has to be dotted, so BOOST_PYTHON_MODULE cannot be used.
    // This is the body of that macro (see
    // pxr/external/boost/python/module_init.hpp).
    static PyModuleDef_Base initialMBase = { PyObject_HEAD_INIT(NULL) 0, 0, 0 };
    static PyMethodDef initialMethods[] = { { nullptr, nullptr, 0, nullptr } };
    static PyModuleDef moduleDef = {
        initialMBase,
        "usdstudio.app",
        "UsdStudio document access for python scripts.",
        -1, // single-phase init
        initialMethods,
        nullptr,
        nullptr,
        nullptr,
        nullptr,
    };

    return bp::detail::init_module(moduleDef, &defineModule);
}
} // namespace

void installPythonErrorTranslators()
{
    static bool installed = false;
    if (installed)
        return;
    installed = true;

    bp::register_exception_translator<CommandError>(&translateCommandError);
    bp::register_exception_translator<std::exception>(&translateStdException);
}

void registerPythonModule(AppContext& context)
{
    g_context = &context;

    PythonEngine& engine = PythonEngine::instance();
    if (engine.isInitialized())
    {
        // The inittab is read while the runtime starts, so registering now
        // would silently miss this module.
        engine.emitOutput("usdstudio: 'usdstudio.app' was not registered - the python runtime "
                          "is already running (register the module before initialize()).\n");
        return;
    }

    engine.registerModule("usdstudio.app", &initModule);
}

bool initializePython(std::string* error)
{
    return PythonEngine::instance().initialize({}, error);
}

bool runPythonCode(const std::string& code, std::string* error)
{
    return PythonEngine::instance().runString(code, error);
}

bool runPythonFile(const std::string& path, std::string* error)
{
    return PythonEngine::instance().runFile(path, error);
}

// ------------------------------------------------------------------
// Commands
// ------------------------------------------------------------------

// Runs code in the shared interpreter. Not undoable itself: what the script
// changes goes through the document commands it calls, which stay individually
// undoable (see usdstudio.app).
class PythonExecCommand : public ICommand
{
public:
    explicit PythonExecCommand(std::string code)
        : code_(std::move(code))
    {
    }

    static constexpr bool undoable = false;
    bool isUndoable() const override { return false; }

    void execute() override
    {
        std::string error;
        if (!runPythonCode(code_, &error))
            throw CommandError::failed("The python code failed.", error);
    }

    void undo() override {}

    std::string description() const override { return "python.exec"; }

    static constexpr std::array<std::string_view, 1> argNames() { return { "code" }; }

private:
    std::string code_;
};

// Runs a script file. The interpreter keeps running, so a script can be
// re-run against the current document state.
class PythonRunCommand : public ICommand
{
public:
    explicit PythonRunCommand(std::string scriptPath)
        : scriptPath_(std::move(scriptPath))
    {
    }

    static constexpr bool undoable = false;
    bool isUndoable() const override { return false; }

    void execute() override
    {
        std::string error;
        if (!runPythonFile(scriptPath_, &error))
            throw CommandError::failed("The python script failed.", error);
    }

    void undo() override {}

    std::string description() const override { return "python.run " + scriptPath_; }

    static constexpr std::array<std::string_view, 1> argNames() { return { "scriptPath" }; }

private:
    std::string scriptPath_;
};

void registerPythonCommands(CommandRegistry& commands, AppContext& /*context*/)
{
    commands.registerCommand<PythonExecCommand, std::string>(
        "python.exec", "Run python code in the embedded interpreter (see usdstudio.app).");
    commands.registerCommand<PythonRunCommand, std::string>(
        "python.run", "Run a python script file in the embedded interpreter.");
}
