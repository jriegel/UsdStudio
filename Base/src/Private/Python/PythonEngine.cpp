// (c)2026 Juergen Riegel, mail@juergen-riegel.net
#include "Python/PythonEngine.h"

#include <Python.h>

#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <utility>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

namespace UsdStudio::Base
{

namespace
{

// std::filesystem::u8path() is deprecated in C++20 (and warns on GCC 15);
// this is the same UTF-8 string -> path conversion without it.
std::filesystem::path u8path(const std::string& text)
{
    return std::filesystem::path(std::u8string(text.begin(), text.end()));
}

// Replaces sys.stdout/sys.stderr. Every write goes to the engine's handler, so
// script output can show up in the GUI log or on the CLI's stderr while stdout
// itself stays reserved for the CLI's JSON contract.
const char* kOutputRedirect =
    "import sys\n"
    "from usdstudio.internal import emit as _usdstudio_emit\n"
    "class _UsdStudioStream:\n"
    "    def __init__(self, name):\n"
    "        self.name = name\n"
    "    def write(self, text):\n"
    "        _usdstudio_emit(text)\n"
    "        return len(text)\n"
    "    def writelines(self, lines):\n"
    "        for line in lines:\n"
    "            _usdstudio_emit(line)\n"
    "    def flush(self):\n"
    "        pass\n"
    "    def isatty(self):\n"
    "        return False\n"
    "    def writable(self):\n"
    "        return True\n"
    "sys.stdout = _UsdStudioStream('stdout')\n"
    "sys.stderr = _UsdStudioStream('stderr')\n";

PyObject* emitCallback(PyObject*, PyObject* arg)
{
    const char* text = PyUnicode_AsUTF8(arg);
    if (text)
        PythonEngine::instance().emitOutput(text);
    Py_RETURN_NONE;
}

PyMethodDef internalMethods[] = {
    {"emit", emitCallback, METH_O, "Forward one chunk of script output to the application."},
    {nullptr, nullptr, 0, nullptr}};

PyModuleDef internalModuleDef = {PyModuleDef_HEAD_INIT, "usdstudio.internal",
                                 "Output plumbing for scripts running inside USDStudio.",
                                 -1, internalMethods, nullptr, nullptr, nullptr, nullptr};

PyObject* createInternalModule()
{
    return PyModule_Create(&internalModuleDef);
}

// Directory of the running executable (empty if it cannot be determined).
std::filesystem::path executablePath()
{
#if defined(_WIN32)
    wchar_t buffer[4096];
    const DWORD length = GetModuleFileNameW(nullptr, buffer, static_cast<DWORD>(std::size(buffer)));
    if (length == 0 || length >= std::size(buffer))
        return {};
    return std::filesystem::path(std::wstring(buffer, length));
#else
    std::error_code ec;
    auto path = std::filesystem::read_symlink("/proc/self/exe", ec);
    return ec ? std::filesystem::path() : path;
#endif
}

// Windows: extends the process DLL search path so that extension modules
// (_usd.pyd & friends) find the OpenUSD DLLs they were built against.
void addDllDirectoryToProcess(const std::filesystem::path& directory)
{
#if defined(_WIN32)
    static std::vector<HANDLE> cookies; // intentionally kept for the process lifetime
    std::error_code ec;
    if (directory.empty() || !std::filesystem::is_directory(directory, ec))
        return;
    if (HANDLE cookie = AddDllDirectory(directory.wstring().c_str()))
        cookies.push_back(cookie);
#endif
}

// Reads back the exception raised by the last failed call and hands it to
// python's traceback module. The exception is consumed.
std::string formatPendingException()
{
    PyObject* type = nullptr;
    PyObject* value = nullptr;
    PyObject* traceback = nullptr;
    PyErr_Fetch(&type, &value, &traceback);
    if (!type && !value && !traceback)
        return {};

    PyErr_NormalizeException(&type, &value, &traceback);

    std::string result;
    PyObject* tracebackModule = PyImport_ImportModule("traceback");
    PyObject* ioModule = PyImport_ImportModule("io");
    PyObject* buffer = ioModule ? PyObject_CallMethod(ioModule, "StringIO", nullptr) : nullptr;
    PyObject* printer = tracebackModule ? PyObject_GetAttrString(tracebackModule, "print_exception") : nullptr;

    if (buffer && printer) {
        PyObject* args = PyTuple_New(3);
        if (args) {
            // The tuple takes over the exception references.
            PyTuple_SET_ITEM(args, 0, type ? type : Py_NewRef(Py_None));
            PyTuple_SET_ITEM(args, 1, value ? value : Py_NewRef(Py_None));
            PyTuple_SET_ITEM(args, 2, traceback ? traceback : Py_NewRef(Py_None));
            type = value = traceback = nullptr;
        }

        PyObject* kwargs = PyDict_New();
        if (kwargs)
            PyDict_SetItemString(kwargs, "file", buffer);

        PyObject* printed = (args && kwargs) ? PyObject_Call(printer, args, kwargs) : nullptr;
        if (printed) {
            PyObject* contents = PyObject_CallMethod(buffer, "getvalue", nullptr);
            if (contents) {
                const char* text = PyUnicode_AsUTF8(contents);
                if (text)
                    result = text;
                Py_DECREF(contents);
            }
            Py_DECREF(printed);
        } else {
            PyErr_Clear();
        }
        Py_XDECREF(args); // releases the exception references
        Py_XDECREF(kwargs);
    }

    Py_XDECREF(type);
    Py_XDECREF(value);
    Py_XDECREF(traceback);
    Py_XDECREF(tracebackModule);
    Py_XDECREF(ioModule);
    Py_XDECREF(buffer);
    Py_XDECREF(printer);
    PyErr_Clear();

    while (!result.empty() && (result.back() == '\n' || result.back() == '\r'))
        result.pop_back();
    return result;
}

// Exit status when a python program called sys.exit() (pip does), -1 when the
// pending exception is something else.
int pendingSystemExitCode()
{
    PyObject* exception = PyErr_Occurred();
    if (!exception || !PyErr_GivenExceptionMatches(exception, PyExc_SystemExit))
        return -1;

    int code = -1;
    PyObject* value = nullptr;
    if (PyErr_GivenExceptionMatches(exception, PyExc_SystemExit)) {
        // Fetch to get the normalized instance, then clear it.
        PyObject* type = nullptr;
        PyObject* traceback = nullptr;
        PyErr_Fetch(&type, &value, &traceback);
        PyErr_NormalizeException(&type, &value, &traceback);
        if (value) {
            PyObject* codeAttr = PyObject_GetAttrString(value, "code");
            if (codeAttr) {
                if (PyLong_Check(codeAttr))
                    code = static_cast<int>(PyLong_AsLong(codeAttr));
                Py_DECREF(codeAttr);
            } else {
                PyErr_Clear();
            }
        }
        Py_XDECREF(type);
        Py_XDECREF(value);
        Py_XDECREF(traceback);
    }
    PyErr_Clear();
    return code;
}

bool runPythonStatement(const char* code, std::string* error)
{
    if (PyRun_SimpleString(code) == 0)
        return true;
    if (error)
        *error = PythonEngine::fetchError();
    else
        PyErr_Clear();
    return false;
}

} // namespace

PythonEngine& PythonEngine::instance()
{
    // Deliberately never destroyed: CPython's teardown interacts badly with the
    // static destructors of extension modules, and an interpreter that lives as
    // long as the process is the normal arrangement for an embedded runtime.
    static PythonEngine* engine = new PythonEngine();
    return *engine;
}

PythonEngine::~PythonEngine()
{
    if (initialized_)
        Py_FinalizeEx();
}

std::filesystem::path PythonEngine::executableDirectory()
{
    static const std::filesystem::path directory = [] {
        std::error_code ec;
        std::filesystem::path path = executablePath();
        return path.empty() ? std::filesystem::path() : path.parent_path();
    }();
    return directory;
}

std::filesystem::path PythonEngine::defaultPythonHome()
{
    if (const char* env = std::getenv("USDSTUDIO_PYTHON_HOME")) {
        if (*env)
            return std::filesystem::path(env);
    }

    // Layout created by Base/cmake/DeployPython.py.
    return executableDirectory() / "python";
}

std::string PythonEngine::version()
{
    return PY_VERSION;
}

std::string PythonEngine::fetchError()
{
    return formatPendingException();
}

void PythonEngine::setOutputHandler(OutputHandler handler)
{
    // Scripts only emit while they hold the GIL, so acquiring it here keeps the
    // swap race-free against a script running on another thread.
    if (initialized_) {
        GilGuard gil;
        outputHandler_ = std::move(handler);
        return;
    }
    outputHandler_ = std::move(handler);
}

void PythonEngine::emitOutput(const std::string& text)
{
    if (outputHandler_) {
        outputHandler_(text);
        return;
    }
    std::cerr << text;
}

void PythonEngine::registerModule(std::string name, ModuleInit init)
{
    if (name.empty() || !init)
        return;

    if (initialized_) {
        std::cerr << "PythonEngine: registerModule('" << name
                  << "') must run before initialize(); the import will fail\n";
        return;
    }

    modules_.erase(std::remove_if(modules_.begin(), modules_.end(),
                                  [&](const ModuleEntry& entry) { return entry.name == name; }),
                   modules_.end());
    modules_.push_back({std::move(name), init});
}

bool PythonEngine::initialize(std::string* error)
{
    return initialize(Config{}, error);
}

bool PythonEngine::initialize(const Config& config, std::string* error)
{
    if (initialized_) {
        if (config.pythonHome.empty() && config.searchPaths.empty() && config.dllDirectories.empty())
            return true;
        if (error)
            *error = "the interpreter is already running";
        return false;
    }

    if (!config.pythonHome.empty())
        config_.pythonHome = config.pythonHome;
    else if (config_.pythonHome.empty())
        config_.pythonHome = defaultPythonHome();

    if (!config.safePaths)
        config_.safePaths = false;
    config_.searchPaths.insert(config_.searchPaths.end(), config.searchPaths.begin(),
                               config.searchPaths.end());
    config_.dllDirectories.insert(config_.dllDirectories.end(), config.dllDirectories.begin(),
                                  config.dllDirectories.end());

    return startRuntime(error);
}

bool PythonEngine::startRuntime(std::string* error)
{
    std::error_code ec;
    if (config_.pythonHome.empty() || !std::filesystem::is_directory(config_.pythonHome / "Lib", ec)) {
        if (error) {
            *error = "no python runtime found in '" +
                     (config_.pythonHome.empty() ? std::string("<unset>") : config_.pythonHome.string()) +
                     "'. Build the application target first - it deploys the interpreter "
                     "next to the executable - or set USDSTUDIO_PYTHON_HOME.";
        }
        return false;
    }

    applyDllDirectories();

    // CPython only knows single-phase module init here; the dotted name is put
    // into the 'usdstudio' package created below.
    const bool hasInternal = std::any_of(modules_.begin(), modules_.end(),
                                         [](const ModuleEntry& entry) {
                                             return entry.name == "usdstudio.internal";
                                         });
    if (!hasInternal && PyImport_AppendInittab("usdstudio.internal", createInternalModule) != 0) {
        if (error)
            *error = "failed to register the python output module";
        return false;
    }

    for (const auto& module : modules_) {
        if (PyImport_AppendInittab(module.name.c_str(), module.init) != 0) {
            if (error)
                *error = "failed to register the python module '" + module.name + "'";
            return false;
        }
    }

    PyPreConfig preConfig;
    PyPreConfig_InitPythonConfig(&preConfig);
    preConfig.utf8_mode = 1;
    if (config_.safePaths)
        preConfig.use_environment = 0; // ignore PYTHONPATH / PYTHONHOME of the shell

    PyStatus status = Py_PreInitialize(&preConfig);
    if (PyStatus_Exception(status)) {
        if (error)
            *error = std::string("python pre-initialization failed: ") +
                     (status.err_msg ? status.err_msg : status.func ? status.func : "unknown");
        return false;
    }

    PyConfig pyConfig;
    PyConfig_InitPythonConfig(&pyConfig);
    pyConfig.safe_path = config_.safePaths ? 1 : 0;
    if (config_.safePaths)
        pyConfig.use_environment = 0; // no PYTHONPATH from the shell either
    pyConfig.user_site_directory = 0; // the app's own site-packages only
    pyConfig.configure_c_stdio = 0;   // stdio stays under the application's control
    pyConfig.write_bytecode = 0;
    pyConfig.buffered_stdio = 0;

    const std::string home = config_.pythonHome.string();
    const std::string executable =
        (config_.pythonHome /
         ("python" + std::to_string(PY_MAJOR_VERSION) + std::to_string(PY_MINOR_VERSION) + ".exe"))
            .string();
    // DeployPython.py keeps one layout on every platform: the stdlib lives in
    // <home>/Lib. POSIX would otherwise derive it from the home directory as
    // <home>/lib/pythonXY, so point CPython at the deployed folder explicitly.
    const std::wstring stdlib = (config_.pythonHome / "Lib").wstring();
    const PyStatus homeStatus = PyConfig_SetBytesString(&pyConfig, &pyConfig.home, home.c_str());
    const PyStatus exeStatus = PyConfig_SetBytesString(&pyConfig, &pyConfig.executable,
                                                       executable.c_str());
    const PyStatus stdlibStatus = PyConfig_SetString(&pyConfig, &pyConfig.stdlib_dir,
                                                     stdlib.c_str());
    if (PyStatus_Exception(homeStatus) || PyStatus_Exception(exeStatus) ||
        PyStatus_Exception(stdlibStatus)) {
        PyConfig_Clear(&pyConfig);
        if (error)
            *error = "failed to configure the python home";
        return false;
    }

    status = Py_InitializeFromConfig(&pyConfig);
    PyConfig_Clear(&pyConfig);
    if (PyStatus_Exception(status)) {
        if (error) {
            *error = "python initialization failed";
            if (status.func)
                *error += std::string(" in ") + status.func;
            if (status.err_msg)
                *error += std::string(": ") + status.err_msg;
        }
        return false;
    }

    initialized_ = true;

    installPackage();
    installOutputRedirect();
    installSearchPaths();

    // Give up the GIL that initialization left on this thread: entry points
    // acquire it again through GilGuard, which is also what lets scripts run
    // from any other thread (GUI worker, CLI, ...).
    PyEval_SaveThread();
    return true;
}

void PythonEngine::applyDllDirectories()
{
#if defined(_WIN32)
    if (!config_.pythonHome.empty()) {
        addDllDirectoryToProcess(config_.pythonHome);
        addDllDirectoryToProcess(config_.pythonHome / "DLLs");
    }
    addDllDirectoryToProcess(executableDirectory());
    for (const auto& directory : config_.dllDirectories)
        addDllDirectoryToProcess(directory);
#endif
}

void PythonEngine::installPackage()
{
    // Synthetic parent package: 'import usdstudio.app' then resolves against the
    // modules registered through PyImport_AppendInittab, without needing a
    // folder on disk.
    PyObject* package = PyImport_AddModule("usdstudio");
    if (!package) {
        PyErr_Clear();
        return;
    }

    PyObject* path = PyObject_GetAttrString(package, "__path__");
    if (!path) {
        PyErr_Clear();
        path = PyList_New(0);
        if (path) {
            PyObject_SetAttrString(package, "__path__", path);
            Py_DECREF(path);
        }
    } else {
        Py_DECREF(path);
    }
}

void PythonEngine::installOutputRedirect()
{
    if (runPythonStatement(kOutputRedirect, nullptr))
        return;

    PyErr_Clear();
    std::cerr << "PythonEngine: could not redirect the script output\n";
}

void PythonEngine::installSearchPaths()
{
    // The app's own site-packages: DeployPython.py puts the pxr bindings and
    // every 'pip install' there. POSIX would otherwise derive the location
    // from the executable's prefix instead of the configured home.
    if (!config_.pythonHome.empty())
        addSearchPath(config_.pythonHome / "Lib" / "site-packages");

    for (const auto& path : config_.searchPaths)
        addSearchPath(path);
}

void PythonEngine::addSearchPath(const std::filesystem::path& path)
{
    if (path.empty())
        return;

    if (!initialized_) {
        if (std::find(config_.searchPaths.begin(), config_.searchPaths.end(), path) ==
            config_.searchPaths.end())
            config_.searchPaths.push_back(path);
        return;
    }

    std::error_code ec;
    if (!std::filesystem::is_directory(path, ec))
        return;

    GilGuard guard;
    PyObject* sysPath = PySys_GetObject("path"); // borrowed
    if (!sysPath || !PyList_Check(sysPath))
        return;

    const std::string entry = path.string();
    const Py_ssize_t count = PyList_GET_SIZE(sysPath);
    for (Py_ssize_t i = 0; i < count; ++i) {
        const char* existing = PyUnicode_AsUTF8(PyList_GET_ITEM(sysPath, i));
        if (existing && entry == existing)
            return;
    }

    PyObject* text = PyUnicode_FromStringAndSize(entry.data(), static_cast<Py_ssize_t>(entry.size()));
    if (!text) {
        PyErr_Clear();
        return;
    }
    if (PyList_Insert(sysPath, 0, text) != 0)
        PyErr_Clear();
    Py_DECREF(text);
}

bool PythonEngine::importModule(const std::string& name, std::string* error)
{
    if (!initialized_ && !initialize({}, error))
        return false;

    GilGuard guard;
    PyObject* module = PyImport_ImportModule(name.c_str());
    if (module) {
        Py_DECREF(module);
        return true;
    }

    if (error) {
        *error = formatPendingException();
        if (error->empty())
            *error = "import of '" + name + "' failed";
    } else {
        PyErr_Clear();
    }
    return false;
}

bool PythonEngine::runString(const std::string& code, std::string* error, const std::string& chunkName)
{
    if (!initialized_ && !initialize({}, error))
        return false;

    // Compile/execute instead of PyRun_SimpleString: that keeps the exception
    // pending so the traceback can be formatted (and named) by the caller.
    GilGuard guard;
    PyObject* main = PyImport_AddModule("__main__"); // borrowed
    if (!main) {
        if (error)
            *error = "could not reach the '__main__' module";
        return false;
    }
    PyObject* globals = PyModule_GetDict(main); // borrowed

    PyObject* compiled = Py_CompileString(code.c_str(), chunkName.c_str(), Py_file_input);
    if (!compiled) {
        std::string message = formatPendingException();
        if (!message.empty())
            emitOutput(message + "\n");
        if (error)
            *error = message.empty() ? "the script did not compile" : message;
        return false;
    }

    PyObject* result = PyEval_EvalCode(compiled, globals, globals);
    Py_DECREF(compiled);

    if (result) {
        Py_DECREF(result);
        return true;
    }

    std::string message = formatPendingException();
    if (!message.empty())
        emitOutput(message + "\n");
    if (error)
        *error = message.empty() ? "the script failed" : message;
    return false;
}

bool PythonEngine::runFile(const std::string& path, std::string* error)
{
    if (!initialized_ && !initialize({}, error))
        return false;

    FILE* file = nullptr;
#if defined(_WIN32)
    if (_wfopen_s(&file, u8path(path).wstring().c_str(), L"rb") != 0 || !file)
        file = nullptr;
#else
    file = fopen(path.c_str(), "rb");
#endif
    if (!file) {
        if (error)
            *error = "could not open '" + path + "'";
        return false;
    }

    GilGuard guard;
    PyObject* main = PyImport_AddModule("__main__"); // borrowed
    PyObject* globals = main ? PyModule_GetDict(main) : nullptr; // borrowed

    // Run the script the way "python script.py" would: __file__ is set and the
    // modules next to the script are importable. Scripts rely on both.
    addSearchPath(u8path(path).parent_path());
    if (globals) {
        PyObject* file = PyUnicode_DecodeFSDefaultAndSize(path.data(),
            static_cast<Py_ssize_t>(path.size()));
        if (file) {
            PyDict_SetItemString(globals, "__file__", file);
            Py_DECREF(file);
        } else {
            PyErr_Clear();
        }
    }

    // closeit = 1: python owns the handle from here on, also on errors.
    PyObject* result = PyRun_FileExFlags(file, path.c_str(), Py_file_input, globals, globals, 1, nullptr);
    if (result) {
        Py_DECREF(result);
        return true;
    }

    std::string message = formatPendingException();
    if (!message.empty())
        emitOutput(message + "\n");
    if (error)
        *error = message.empty() ? "the script failed" : message;
    return false;
}

std::filesystem::path PythonEngine::packageDirectory() const
{
    // DeployPython.py keeps one layout on every platform: the app's packages
    // live in <home>/Lib/site-packages. A running interpreter would report the
    // host's sysconfig scheme instead (posix_local on Debian:
    // <home>/local/lib/pythonXY/dist-packages), which is neither where the
    // deploy puts pxr nor where pipInstall() lands packages.
    if (!config_.pythonHome.empty())
        return config_.pythonHome / "Lib" / "site-packages";

    if (initialized_) {
        GilGuard guard;
        PyObject* sysconfig = PyImport_ImportModule("sysconfig");
        PyObject* paths = sysconfig ? PyObject_CallMethod(sysconfig, "get_paths", nullptr) : nullptr;
        PyObject* purelib = paths ? PyMapping_GetItemString(paths, "purelib") : nullptr;
        std::filesystem::path result;
        if (purelib) {
            const char* text = PyUnicode_AsUTF8(purelib);
            if (text)
                result = u8path(text);
            Py_DECREF(purelib);
        } else {
            PyErr_Clear();
        }
        Py_XDECREF(paths);
        Py_XDECREF(sysconfig);
        if (!result.empty())
            return result;
    }

    return config_.pythonHome.empty() ? std::filesystem::path()
                                      : config_.pythonHome / "Lib" / "site-packages";
}

bool PythonEngine::pipInstall(const std::string& spec, std::string* output)
{
    if (!initialized_ && !initialize({}, output))
        return false;

    // Run pip inside this interpreter instead of launching python.exe: that
    // reuses the deployed home, sys.path and DLL search path of the application
    // and works even without python.exe.
    GilGuard guard;

    std::string captured;
    OutputHandler previous = outputHandler_;
    if (output)
        outputHandler_ = [&](const std::string& text) { captured += text; };

    bool succeeded = false;
    PyObject* argv = PyList_New(0);
    for (const char* argument : {"-m", "pip", "install"}) {
        PyObject* text = PyUnicode_FromString(argument);
        if (text) {
            PyList_Append(argv, text);
            Py_DECREF(text);
        }
    }
    // Land the install in the app's own site-packages: without --target pip
    // follows the interpreter's sysconfig scheme (posix_local on Debian),
    // which points outside the deployed layout.
    const std::string target = packageDirectory().string();
    if (!target.empty()) {
        PyObject* flag = PyUnicode_FromString("--target");
        PyObject* dir = PyUnicode_DecodeFSDefault(target.c_str());
        if (flag && dir) {
            PyList_Append(argv, flag);
            PyList_Append(argv, dir);
        }
        Py_XDECREF(flag);
        Py_XDECREF(dir);
    }
    PyObject* specText = PyUnicode_FromStringAndSize(spec.data(), static_cast<Py_ssize_t>(spec.size()));
    if (specText) {
        PyList_Append(argv, specText);
        Py_DECREF(specText);
    }

    PyObject* runpy = PyImport_ImportModule("runpy");
    if (argv && runpy && PySys_SetObject("argv", argv) == 0) {
        PyObject* runModule = PyObject_GetAttrString(runpy, "run_module");
        PyObject* args = PyTuple_New(1);
        PyTuple_SET_ITEM(args, 0, PyUnicode_FromString("pip"));
        PyObject* kwargs = PyDict_New();
        PyObject* runName = PyUnicode_FromString("__main__");
        PyDict_SetItemString(kwargs, "run_name", runName);
        Py_DECREF(runName);

        PyObject* result = runModule ? PyObject_Call(runModule, args, kwargs) : nullptr;
        if (result) {
            succeeded = true;
        } else {
            const int exitCode = pendingSystemExitCode();
            succeeded = exitCode == 0;
            if (exitCode != 0)
                captured += "pip exited with status " + std::to_string(exitCode) + "\n";
        }

        Py_XDECREF(result);
        Py_XDECREF(kwargs);
        Py_XDECREF(args);
        Py_XDECREF(runModule);
    }

    Py_XDECREF(argv);
    Py_XDECREF(runpy);
    PyErr_Clear();

    outputHandler_ = std::move(previous);
    if (output)
        *output = captured;
    return succeeded;
}

void PythonEngine::shutdown()
{
    if (!initialized_)
        return;

    // Finalization runs with the GIL held by this thread and destroys it, so the
    // acquired state is deliberately not released afterwards.
    PyGILState_Ensure();
    Py_Finalize();
    initialized_ = false;
    outputHandler_ = {}; // the streams the handler fed no longer exist
}

GilGuard::GilGuard()
{
    state_ = reinterpret_cast<void*>(static_cast<uintptr_t>(PyGILState_Ensure()));
}

GilGuard::~GilGuard()
{
    PyGILState_Release(static_cast<PyGILState_STATE>(reinterpret_cast<uintptr_t>(state_)));
}

} // namespace UsdStudio::Base
