// (c)2026 Juergen Riegel, mail@juergen-riegel.net
#include "../../Public/Python/GuiPython.h"

// Shares the interpreter startup and the error translation with /App.
#include <Commands/CommandError.h>
#include <Python/AppPython.h>
#include "Python/PythonEngine.h"

// OpenUSD's own Boost.Python: the same type registry the pxr bindings use, so
// get_selection() hands out real pxr.Usd.Prim objects and a pxr.Usd.Prim passed
// back into select() is unwrapped by USD's own converter.
#include "pxr/external/boost/python.hpp"

#include "pxr/base/tf/token.h"
#include "pxr/usd/sdf/path.h"
#include "pxr/usd/usd/prim.h"

#include <utility>

namespace bp = PXR_BOOST_PYTHON_NAMESPACE;

using UsdStudio::Base::PythonEngine;

PXR_NAMESPACE_USING_DIRECTIVE

namespace
{
GuiSelectionContext* g_context = nullptr;

// The selection stays paths on the C++ side; prims are resolved on demand, so
// a script that only asks for paths pays nothing.
std::vector<UsdPrim> selectionPrims()
{
    const UsdStageRefPtr stage = g_context->stage();
    std::vector<SdfPath> paths = g_context->selectedPrimPaths();

    std::vector<UsdPrim> prims;
    prims.reserve(paths.size());
    if (stage)
    {
        for (const SdfPath& path : paths)
        {
            if (UsdPrim prim = stage->GetPrimAtPath(path))
                prims.push_back(std::move(prim));
        }
    }
    return prims;
}

std::vector<std::string> selectionPaths()
{
    std::vector<std::string> text;
    for (const SdfPath& path : g_context->selectedPrimPaths())
        text.push_back(path.GetAsString());
    return text;
}

// Validates a path string from a script before the view has to look it up, so
// the error says what is wrong instead of "nothing got selected".
SdfPath toPrimPath(const std::string& text)
{
    const SdfPath path(text);
    // IsPrimPath() also accepts relative paths; the view can only address rows
    // of prims that exist on the stage, so require a fully qualified path.
    if (!path.IsAbsolutePath() || !path.IsPrimPath())
        throw CommandError::invalidValue("'" + text + "' is not an absolute prim path.",
            "Use a prim path like '/Kitchen_set/Arch_grp'.");
    return path;
}

std::vector<SdfPath> toPrimPaths(const std::vector<std::string>& text)
{
    std::vector<SdfPath> paths;
    paths.reserve(text.size());
    for (const std::string& entry : text)
        paths.push_back(toPrimPath(entry));
    return paths;
}

void selectPaths(const std::vector<std::string>& text, bool extend)
{
    const std::vector<SdfPath> paths = toPrimPaths(text);
    if (const UsdStageRefPtr stage = g_context->stage())
    {
        for (const SdfPath& path : paths)
        {
            if (!stage->GetPrimAtPath(path))
                throw CommandError::notFound("No prim at '" + path.GetAsString() + "'.");
        }
    }
    g_context->selectPrimPaths(paths, extend);
}

void selectOne(const std::string& text, bool extend)
{
    selectPaths(std::vector<std::string>{ text }, extend);
}

// Takes a pxr.Usd.Prim, so 'gui.select(prim)' works with whatever a pxr
// traversal or the app module handed out.
void selectPrim(const UsdPrim& prim, bool extend)
{
    if (!prim)
        throw CommandError::invalidValue("The given prim is not valid.");
    g_context->selectPrimPaths({ prim.GetPath() }, extend);
}

void clearSelection()
{
    g_context->selectPrimPaths({}, false);
}

void log(const std::string& text)
{
    g_context->appendGuiLog(text);
}

// ------------------------------------------------------------------
// Module construction. Same hand-built PyModuleDef as usdstudio.app: the
// dotted module name rules out the BOOST_PYTHON_MODULE macro.
// ------------------------------------------------------------------

void defineModule()
{
    // Registers pxr's types in the shared Boost.Python registry, which is what
    // lets the selection travel to scripts as pxr.Usd.Prim.
    PyObject* usdModule = PyImport_ImportModule("pxr.Usd");
    if (!usdModule)
    {
        PyErr_Clear();
        PyErr_SetString(PyExc_ImportError,
            "usdstudio.gui needs the OpenUSD python bindings: 'import pxr.Usd' failed. "
            "The deployed python runtime must carry pxr (see Build.md).");
        return;
    }
    Py_DECREF(usdModule);

    installPythonErrorTranslators();

    bp::def("get_selection", &selectionPrims,
        "get_selection()\n\nThe selected prims as pxr.Usd.Prim objects.");
    bp::def("get_selection_paths", &selectionPaths,
        "get_selection_paths()\n\nThe selection as prim path strings.");
    bp::def("select", &selectOne,
        "select(path, extend=False)\n\nSelect the prim at a path.",
        bp::arg("extend") = false);
    bp::def("select", &selectPaths,
        "select(paths, extend=False)\n\nSelect several prims.",
        bp::arg("extend") = false);
    bp::def("select", &selectPrim,
        "select(prim, extend=False)\n\nSelect a pxr.Usd.Prim.",
        bp::arg("extend") = false);
    bp::def("clear_selection", &clearSelection,
        "clear_selection()\n\nEmpty the selection.");
    bp::def("log", &log,
        "log(text)\n\nWrite text to the Script Output dock.");
}

PyObject* initModule()
{
    // Body of the BOOST_PYTHON_MODULE macro (pxr/external/boost/python/
    // module_init.hpp). PyObject_HEAD_INIT(NULL) already closes the initializer,
    // so no comma may follow it.
    static PyModuleDef_Base initialMBase = { PyObject_HEAD_INIT(NULL) 0, 0, 0 };
    static PyMethodDef initialMethods[] = { { nullptr, nullptr, 0, nullptr } };
    static PyModuleDef moduleDef = {
        initialMBase,
        "usdstudio.gui",
        "UsdStudio selection access for python scripts.",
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

void registerGuiPythonModule(GuiSelectionContext& context)
{
    g_context = &context;

    PythonEngine& engine = PythonEngine::instance();
    if (engine.isInitialized())
    {
        // The inittab is read while the runtime starts, so registering now
        // would silently miss this module.
        engine.emitOutput("usdstudio: 'usdstudio.gui' was not registered - the python runtime "
                          "is already running (register the module before initialize()).\n");
        return;
    }

    engine.registerModule("usdstudio.gui", &initModule);
}

bool initializeGuiPython(std::string* error)
{
    PythonEngine& engine = PythonEngine::instance();
    if (!engine.initialize({}, error))
        return false;

    // Scripts always run on the GUI thread here: both the menu action and the
    // remote CLI server are event driven, so writing into the log dock is safe.
    engine.setOutputHandler([](const std::string& text)
    {
        if (g_context)
            g_context->appendGuiLog(text);
    });
    return true;
}

std::filesystem::path pythonScriptDirectory()
{
    return PythonEngine::executableDirectory() / "scripts";
}
