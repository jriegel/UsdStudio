// (c)2026 Juergen Riegel, mail@juergen-riegel.net
//
// Checks that the embedded interpreter starts from the runtime deployed next to
// the executable, that it is isolated from the developer machine, and that
// script output and errors reach the application.

#include "Python/PythonEngine.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>

using UsdStudio::Base::GilGuard;
using UsdStudio::Base::PythonEngine;

namespace
{

int failures = 0;

void check(bool condition, std::string_view what)
{
    std::cout << (condition ? "PASS  " : "FAIL  ") << what << std::endl;
    if (!condition)
        ++failures;
}

bool contains(std::string_view haystack, std::string_view needle)
{
    return haystack.find(needle) != std::string_view::npos;
}

// Runs 'code' and returns everything the script wrote, plus the error text.
struct RunResult
{
    bool ok = false;
    std::string output;
    std::string error;
};

// Captured script output. The engine's output handler stays installed for the
// whole run (it must not refer to objects that die between calls).
std::ostringstream g_output;

RunResult run(PythonEngine& engine, const std::string& code)
{
    RunResult result;
    g_output.str({});
    result.ok = engine.runString(code, &result.error);
    result.output = g_output.str();
    return result;
}

std::string trimmed(std::string text)
{
    const auto notSpace = [](char c) { return !std::isspace(static_cast<unsigned char>(c)); };
    const auto begin = std::find_if(text.begin(), text.end(), notSpace);
    const auto end = std::find_if(text.rbegin(), text.rend(), notSpace).base();
    return begin < end ? std::string(begin, end) : std::string();
}

std::string normalizePath(std::string path)
{
    std::replace(path.begin(), path.end(), '\\', '/');
    while (path.size() > 1 && path.back() == '/')
        path.pop_back();
    std::transform(path.begin(), path.end(), path.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return path;
}

std::filesystem::path writeScriptIn(const std::filesystem::path& directory, const std::string& name,
                                   const std::string& body)
{
    const std::filesystem::path path = directory / name;
    std::ofstream stream(path, std::ios::binary);
    stream << body;
    stream.close();
    return path;
}

} // namespace

int main()
{
    PythonEngine& engine = PythonEngine::instance();

    check(!engine.isInitialized(), "the interpreter starts down");
    check(engine.version().rfind("3.", 0) == 0, "python 3 is the linked runtime: " + engine.version());

    const std::filesystem::path home = PythonEngine::defaultPythonHome();
    std::string error;
    const bool started = engine.initialize({.pythonHome = home}, &error);
    check(started, "the deployed interpreter starts from '" + home.string() + "'");
    if (!started) {
        std::cout << "  " << error << std::endl;
        return failures;
    }
    check(engine.isInitialized(), "the interpreter reports itself as running");
    check(engine.initialize({}, &error), "initialize() is idempotent");
    engine.setOutputHandler([](const std::string& text) { g_output << text; });

    // Output routing.
    {
        RunResult result = run(engine, "print('hello from python')");
        check(result.ok, "a script runs");
        check(contains(result.output, "hello from python"), "script output reaches the host");
    }
    {
        RunResult result = run(engine, "import sys\nprint('to stderr', file=sys.stderr)");
        check(result.ok && contains(result.output, "to stderr"),
              "script error output reaches the host as well");
    }
    {
        RunResult result = run(engine, "print('partial', end='')");
        check(result.ok && contains(result.output, "partial"),
              "incomplete lines are forwarded without a newline");
    }

    // The runtime has to be the one deployed next to the executable, otherwise
    // the pxr bindings (same ABI) could never be imported.
    {
        RunResult result = run(engine, "import sys\nprint(sys.prefix)");
        check(result.ok && normalizePath(trimmed(result.output)) == normalizePath(home.string()),
              "sys.prefix is the deployed python home");
    }
    {
        RunResult result = run(engine, "import sys\nprint(sys.version)");
        check(result.ok && trimmed(result.output).rfind(engine.version(), 0) == 0,
              "the running interpreter matches the linked one");
    }
    {
        RunResult result = run(engine, R"(
import os, sys
prefix = os.path.realpath(sys.prefix).replace('\\', '/').lower()
outside = [p for p in sys.path
           if 'site-packages' in p
           and not os.path.realpath(p).replace('\\', '/').lower().startswith(prefix)]
print('OUTSIDE:' + repr(outside))
print('PYTHONPATH:' + repr([p for p in sys.path
                            if p.rstrip('\\/') == os.environ.get('PYTHONPATH', 'none').strip()]))
)");
        check(result.ok && contains(result.output, "OUTSIDE:[]"),
              "only the deployed site-packages are on sys.path: " + result.output);
        check(result.ok && contains(result.output, "PYTHONPATH:[]"),
              "the shell's PYTHONPATH is ignored: " + result.output);
    }

    // 'pip install' needs a package folder inside the app plus a working pip.
    {
        const std::filesystem::path packages = engine.packageDirectory();
        check(!packages.empty() && std::filesystem::is_directory(packages),
              "the app owns a site-packages folder: " + packages.string());
        check(normalizePath(packages.string()).find(normalizePath(home.string())) == 0,
              "installed libraries land inside the app");
        check(engine.importModule("pip", &error), "pip is available inside the app");
    }

    // Module handling.
    check(engine.importModule("json", &error), "standard library modules import");
    check(engine.importModule("usdstudio", &error), "the usdstudio package exists");
    error.clear();
    check(!engine.importModule("this_module_does_not_exist", &error),
          "a missing module is reported as an error");
    check(contains(error, "ModuleNotFoundError"), "the error names the exception type: " + error);

    // Error reporting has to read like a console traceback.
    {
        RunResult result = run(engine, "def broken():\n    raise ValueError('boom')\n\nbroken()");
        check(!result.ok, "an exception fails the script");
        check(contains(result.error, "ValueError: boom"), "the exception is reported");
        check(contains(result.error, "Traceback"), "a traceback is included");
        check(contains(result.error, "broken"), "the traceback names the failing function");
    }
    {
        RunResult result = run(engine, "def broken(:\n    pass\n");
        check(!result.ok && contains(result.error, "SyntaxError"),
              "syntax errors are reported: " + result.error);
    }

    // Scripts on disk. The folder that holds them is put on sys.path, which is
    // also how script collections become importable.
    const std::filesystem::path scripts = PythonEngine::executableDirectory() / "usdstudio_scripts";
    std::filesystem::create_directories(scripts);
    engine.addSearchPath(scripts);
    {
        const std::filesystem::path script =
            writeScriptIn(scripts, "engine_check.py", "print('script ran')\nvalue = 6 * 7\n");

        g_output.str({});
        std::string fileError;
        const bool ran = engine.runFile(script.string(), &fileError);
        check(ran && fileError.empty(), "a script file runs");
        check(contains(g_output.str(), "script ran"), "the script file produced output");

        RunResult result = run(engine, "import engine_check as s\nprint(s.value)");
        check(result.ok && contains(result.output, "42"),
              "a folder added at runtime is used for imports as well");

        // A script has to behave like 'python script.py': __file__ set and its
        // own folder importable, so example scripts can find their helpers.
        writeScriptIn(scripts, "engine_helper.py", "answer = 7\n");
        const std::filesystem::path fileAware = writeScriptIn(scripts, "engine_file.py",
            "import os\n"
            "assert os.path.basename(__file__) == 'engine_file.py', __file__\n"
            "import engine_helper\n"
            "print('file aware', engine_helper.answer)\n");
        g_output.str({});
        fileError.clear();
        check(engine.runFile(fileAware.string(), &fileError),
              "a script sees __file__ and runs without error");
        check(contains(g_output.str(), "file aware 7"),
              "the folder of a script file is importable from it");

        const std::filesystem::path failing =
            writeScriptIn(scripts, "engine_failing.py", "raise RuntimeError('from a file')\n");
        check(!engine.runFile(failing.string(), &fileError), "a failing script file is reported");
        check(contains(fileError, "engine_failing.py"), "the traceback names the script file");
        check(contains(fileError, "RuntimeError: from a file"), "the exception of a script file is reported");
        check(!engine.runFile((scripts / "no_such_script.py").string(), &fileError),
              "a missing script file is reported");
    }
    std::filesystem::remove_all(scripts);

    // Driven from another thread (the GUI case).
    {
        bool ok = false;
        std::string threadOutput;
        std::thread worker([&] {
            GilGuard guard;
            PythonEngine& other = PythonEngine::instance();
            other.setOutputHandler([&](const std::string& text) { threadOutput += text; });
            ok = other.runString("print('from a worker thread')");
        });
        worker.join();
        engine.setOutputHandler([](const std::string& text) { g_output << text; });
        check(ok && contains(threadOutput, "from a worker thread"),
              "scripts can run on another thread with the GIL acquired");
    }

    engine.shutdown();
    check(!engine.isInitialized(), "the interpreter shuts down");

    std::cout << (failures ? "FAILED " : "OK ") << failures << " failure(s)" << std::endl;
    return failures;
}
