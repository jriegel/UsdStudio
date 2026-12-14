// (c)2024 Juergen Riegel, mail@juergen-riegel.net
#pragma once

#include <string>

class AppContext;
class CommandRegistry;

// Python bindings for the document layer.
//
// A module named 'usdstudio.app' is injected into the interpreter owned by
// /Base and exposes the *live* document of an AppContext:
//
//     import usdstudio.app as app
//     app.load( "C:/Models/Kitchen_set.usd" )
//     root = app.root_prim()
//
// The module is built with OpenUSD's own Boost.Python (pxr's vendored,
// name-mangled `pxr_boost` namespace), so conversions happen inside pxr's
// shared type registry: root_prim() hands out a genuine pxr.Usd.Prim carrying
// the complete USD python API, and a pxr.Usd.Prim passed back into a bridge
// function is unwrapped by the real USD converter. Nothing is proxied or copied.
//
// The GUI registers the module before it starts the interpreter; headless tools
// (CLI, tests) call initializePython().
void registerPythonModule(AppContext& context);

// Starts the interpreter with the app module installed (idempotent). Returns
// false and fills 'error' when the interpreter cannot be brought up.
bool initializePython(std::string* error = nullptr);

// Runs a script. Both return false when it failed, with 'error' set to the
// formatted python traceback. Script output (print, log()) goes to the
// interpreter's output handler.
bool runPythonCode(const std::string& code, std::string* error = nullptr);
bool runPythonFile(const std::string& path, std::string* error = nullptr);

// Adds 'python.exec <code>' and 'python.run <scriptPath>'. The CLI and the GUI
// run scripts through these, so an AI front-end and a user drive the same
// interpreter and the same undo history.
void registerPythonCommands(CommandRegistry& commands, AppContext& context);

// Makes C++ errors carry UsdStudio's error categories into python exceptions
// (see CommandError). Every usdstudio module installs this when it is imported;
// it is process wide and safe to call more than once.
void installPythonErrorTranslators();
