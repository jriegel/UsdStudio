// (c)2026 Juergen Riegel, mail@juergen-riegel.net
#pragma once

#include <pxr/usd/sdf/path.h>
#include <pxr/usd/usd/stage.h>

#include <filesystem>
#include <string>
#include <vector>

// What the 'usdstudio.gui' python module needs from the shell. MainWindow
// implements it on top of the Scene Graph dock's selection model; a test can
// implement it over a bare QItemSelectionModel, which keeps the module
// independent of the window.
class GuiSelectionContext
{
public:
    virtual ~GuiSelectionContext() = default;

    // Stage the selection paths refer to (the live document).
    virtual pxr::UsdStageRefPtr stage() const = 0;

    // Paths of the currently selected prims.
    virtual std::vector<pxr::SdfPath> selectedPrimPaths() const = 0;

    // Selects the given prims; paths with no visible row are skipped.
    // extend == false clears the current selection first.
    virtual void selectPrimPaths(const std::vector<pxr::SdfPath>& paths, bool extend) = 0;

    // Writes a line into the application's script log.
    virtual void appendGuiLog(const std::string& text) = 0;
};

// Injects the 'usdstudio.gui' module (selection access) into the interpreter
// owned by /Base. Like usdstudio.app, it must be registered before the
// interpreter starts, i.e. before initializeGuiPython()/initializePython().
void registerGuiPythonModule(GuiSelectionContext& context);
// Starts the interpreter (idempotent) and routes all script output into the
// context's log, so print() and tracebacks show up in the Script Output dock.
// Returns false and fills 'error' when the runtime cannot be brought up.
bool initializeGuiPython(std::string* error = nullptr);

// Folder scripts ship with the app: "<exe>/scripts", which the build populates
// from the repository's Data/Scripts.
std::filesystem::path pythonScriptDirectory();
