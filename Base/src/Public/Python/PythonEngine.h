// (c)2026 Juergen Riegel, mail@juergen-riegel.net
#pragma once

#include <filesystem>
#include <functional>
#include <string>
#include <vector>

// CPython forward declaration, keeps this header Python.h-free while still
// allowing native module init callbacks. Layout-compatible with the
// "typedef struct _object PyObject;" inside Python.h.
struct _object;
using PyObject = _object;

namespace UsdStudio::Base
{

// Owns the single process-wide CPython interpreter.
//
// The interpreter is the one the OpenUSD build was compiled against: the pxr
// python bindings (_usd.pyd & friends) are plain CPython extension modules and
// only load into that exact major/minor ABI, so everything python related in
// the app funnels through this class:
//   * start/stop of the runtime, using the python home deployed next to the
//     executable ("python" folder with Lib/, DLLs/ and pythonXY.dll),
//   * sys.path setup, so "import pxr.Usd" finds the OpenUSD site-packages and
//     "import usdstudio.app" finds the in-process modules the App/Gui layers
//     register,
//   * script execution with proper tracebacks,
//   * "pip install" into the application folder, so additional libraries become
//     part of the app instead of the machine.
//
// Threading: any thread can drive the engine - every entry point acquires the
// GIL itself (see GilGuard, which native module callbacks also use), and the
// interpreter releases its GIL after startup so other threads can take it.
class PythonEngine
{
public:
    // Returns a new module object; see registerModule().
    using ModuleInit = PyObject* (*)();

    // Receives everything python writes to sys.stdout/sys.stderr. The frontend
    // decides where that goes (GUI log pane, CLI stderr) - stdout itself always
    // belongs to the CLI JSON contract.
    using OutputHandler = std::function<void(const std::string& text)>;

    struct Config
    {
        // Folder containing Lib/ (plus DLLs/ on Windows) and pythonXY.dll.
        // Empty selects defaultPythonHome().
        std::filesystem::path pythonHome;
        // Extra sys.path entries, e.g. the OpenUSD installation's "site-packages"
        // directory that carries the pxr bindings.
        std::vector<std::filesystem::path> searchPaths;
        // Windows only: directories added to the process DLL search path so
        // extension modules can resolve their OpenUSD dependencies.
        std::vector<std::filesystem::path> dllDirectories;
        // Ignore PYTHONPATH/PYTHONHOME and the user's site-packages, so a
        // script behaves the same on every machine.
        bool safePaths = true;
    };

    // One interpreter per process; CPython itself is process global state.
    static PythonEngine& instance();

    // Starts the interpreter. Calling it again with the same or an empty config
    // is a no-op that returns true. On failure 'error' holds the reason.
    // Two overloads instead of a default argument: GCC rejects Config{} as a
    // default argument while PythonEngine itself is still incomplete.
    bool initialize(std::string* error = nullptr);
    bool initialize(const Config& config, std::string* error = nullptr);

    // Finalizes the interpreter again. Only meant for tests: afterwards no
    // further python call may happen except a fresh initialize().
    void shutdown();

    bool isInitialized() const { return initialized_; }
    const Config& config() const { return config_; }

    // Registers an in-process module importable under 'name'. Dotted names
    // ("usdstudio.app") are allowed and land inside the "usdstudio" package
    // created during initialize(). Must be called before initialize().
    void registerModule(std::string name, ModuleInit init);

    // Runs one script. All three return false on failure and store a formatted
    // traceback in 'error' (which is also handed to the output handler).
    bool runFile(const std::string& path, std::string* error = nullptr);
    bool runString(const std::string& code, std::string* error = nullptr,
                   const std::string& chunkName = "<usdstudio>");
    bool importModule(const std::string& name, std::string* error = nullptr);

    // Inserts 'path' at the front of sys.path (no-op before initialize()).
    void addSearchPath(const std::filesystem::path& path);

    // Directory "pip install" writes into: the site-packages of the interpreter
    // deployed with the app, i.e. additional libraries become part of the app.
    std::filesystem::path packageDirectory() const;

    // Runs "pip install <spec>" inside this interpreter and returns whether pip
    // reported success. 'output' receives pip's report.
    bool pipInstall(const std::string& spec, std::string* output = nullptr);

    // Route python's stdout/stderr (and script tracebacks). The default handler
    // writes to stderr. The handler stays installed until replaced, so it must
    // not capture objects that can die while scripts may still run - replace it
    // with an empty one first when the capture goes out of scope.
    void setOutputHandler(OutputHandler handler);

    // Directory of the running executable; used to locate the deployed python
    // home and handy for the app layers (script folder, ...).
    static std::filesystem::path executableDirectory();

    // Forwards script output to the handler. Called by the stream objects that
    // replace sys.stdout/sys.stderr, which cannot hold a C++ callback itself.
    void emitOutput(const std::string& text);

    // "3.13.7" of the running (or, before initialize(), of the build's) runtime.
    static std::string version();

    // Formats and clears the pending python exception. Empty when none.
    static std::string fetchError();

    // <folder of the running executable>/python, overridable through the
    // USDSTUDIO_PYTHON_HOME environment variable.
    static std::filesystem::path defaultPythonHome();

private:
    PythonEngine() = default;
    ~PythonEngine();
    PythonEngine(const PythonEngine&) = delete;
    PythonEngine& operator=(const PythonEngine&) = delete;

    bool startRuntime(std::string* error);
    void installPackage();
    void installOutputRedirect();
    void installSearchPaths();
    void applyDllDirectories();

    struct ModuleEntry
    {
        std::string name;
        ModuleInit init;
    };

    Config config_;
    std::vector<ModuleEntry> modules_;
    OutputHandler outputHandler_;
    bool initialized_ = false;
};

// Acquires the GIL for the calling thread; used when python is driven from a
// thread other than the one that initialized the runtime.
class GilGuard
{
public:
    GilGuard();
    ~GilGuard();
    GilGuard(const GilGuard&) = delete;
    GilGuard& operator=(const GilGuard&) = delete;

private:
    void* state_ = nullptr;
};

} // namespace UsdStudio::Base
