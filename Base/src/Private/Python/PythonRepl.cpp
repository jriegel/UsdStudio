// (c)2026 Juergen Riegel, mail@juergen-riegel.net
#include "Python/PythonRepl.h"

#include "Python/PythonEngine.h"

#include <Python.h>

#include <algorithm>
#include <utility>

namespace UsdStudio::Base
{

namespace
{
// A prompt can complete to hundreds of module members; past that the list stops
// being readable and the work of producing it stops being worth it.
constexpr std::size_t kMaxMatches = 200;

// Small owned-reference guard; the interpreter outlives the REPL, so no GIL
// games are needed here - every caller already holds one.
class PyRef
{
public:
    explicit PyRef(PyObject* object = nullptr) : object_(object) {}
    ~PyRef()
    {
        Py_XDECREF(object_);
    }
    PyRef(const PyRef&) = delete;
    PyRef& operator=(const PyRef&) = delete;

    PyObject* get() const { return object_; }
    explicit operator bool() const { return object_ != nullptr; }

private:
    PyObject* object_;
};

// Console text travels as UTF-8 into the UI. 'replace' keeps a prompt alive
// even if some library emitted undecodable bytes.
std::string toUtf8(PyObject* object)
{
    if (!object)
        return {};
    const char* text = PyUnicode_AsUTF8(object);
    if (!text) {
        PyErr_Clear();
        return "<output could not be decoded>\n";
    }
    return text;
}

} // namespace

PythonRepl::~PythonRepl()
{
    // After PythonEngine::shutdown() the interpreter is gone; dropping refs
    // then would crash, so they simply die with the process (tests).
    if (!PythonEngine::instance().isInitialized())
        return;

    GilGuard guard;
    Py_XDECREF(console_);
    Py_XDECREF(completer_);
    console_ = nullptr;
    completer_ = nullptr;
}

bool PythonRepl::start(std::string* error)
{
    if (console_)
        return true;

    PythonEngine& engine = PythonEngine::instance();
    if (!engine.isInitialized() && !engine.initialize({}, error))
        return false;

    GilGuard guard;

    PyObject* main = PyImport_AddModule("__main__"); // borrowed
    if (!main) {
        if (error)
            *error = "could not reach the '__main__' module";
        return false;
    }
    PyObject* globals = PyModule_GetDict(main); // borrowed

    PyRef codeModule(PyImport_ImportModule("code"));
    if (!codeModule) {
        if (error)
            *error = "the deployed python runtime has no 'code' module: " + engine.fetchError();
        return false;
    }
    PyRef consoleClass(PyObject_GetAttrString(codeModule.get(), "InteractiveConsole"));
    if (!consoleClass) {
        if (error)
            *error = "'code.InteractiveConsole' is missing: " + engine.fetchError();
        return false;
    }

    // Passing __main__'s dict (instead of the default private one) is what
    // makes the prompt share its namespace with scripts and the app modules.
    console_ = PyObject_CallFunctionObjArgs(consoleClass.get(), globals, nullptr);
    if (!console_) {
        if (error)
            *error = "could not create the python console: " + engine.fetchError();
        return false;
    }

    PyRef completerModule(PyImport_ImportModule("rlcompleter"));
    if (completerModule) {
        PyRef completerClass(PyObject_GetAttrString(completerModule.get(), "Completer"));
        if (completerClass)
            completer_ = PyObject_CallFunctionObjArgs(completerClass.get(), globals, nullptr);
    }
    if (!completer_) {
        // Completion is a convenience, not a reason to refuse the console.
        PyErr_Clear();
    }
    return true;
}

PythonRepl::PushResult PythonRepl::push(const std::string& line)
{
    PushResult result;
    if (!console_) {
        result.output = "<python console is not running>\n";
        return result;
    }

    GilGuard guard;
    PythonEngine& engine = PythonEngine::instance();

    // This line's output only: sys.stdout/sys.stderr normally feed the engine's
    // handler (GUI log, CLI stderr), which must not see prompt text.
    PyRef io(PyImport_ImportModule("io"));
    PyRef buffer(io ? PyObject_CallMethod(io.get(), "StringIO", nullptr) : nullptr);
    PyRef sys(PyImport_ImportModule("sys"));
    PyObject* oldOut = sys ? PyObject_GetAttrString(sys.get(), "stdout") : nullptr; // owned
    PyObject* oldErr = sys ? PyObject_GetAttrString(sys.get(), "stderr") : nullptr; // owned

    if (buffer && sys) {
        PyObject_SetAttrString(sys.get(), "stdout", buffer.get());
        PyObject_SetAttrString(sys.get(), "stderr", buffer.get());
    }

    // Lines arrive from a text widget, so they may end with "\r\n".
    std::string text = line;
    text.erase(std::remove(text.begin(), text.end(), '\r'), text.end());
    PyRef lineObj(PyUnicode_DecodeUTF8(text.c_str(), static_cast<Py_ssize_t>(text.size()),
                                      "replace"));
    if (lineObj) {
        PyRef pushName(PyUnicode_FromString("push"));
        PyRef more(pushName ? PyObject_CallMethodObjArgs(console_, pushName.get(), lineObj.get(),
                                                        nullptr)
                            : nullptr);
        if (more) {
            result.more = PyObject_IsTrue(more.get()) == 1;
        } else {
            // Only SystemExit escapes a console push (exit(), sys.exit()); all
            // other errors are reported by the console itself. Swallow it, so
            // typing exit() cannot close the application.
            result.output += engine.fetchError();
            if (!result.output.empty() && result.output.back() != '\n')
                result.output += '\n';
            PyObject_CallMethod(console_, "resetbuffer", nullptr);
            PyErr_Clear();
        }
    } else {
        PyErr_Clear();
    }

    if (sys) {
        if (oldOut)
            PyObject_SetAttrString(sys.get(), "stdout", oldOut);
        if (oldErr)
            PyObject_SetAttrString(sys.get(), "stderr", oldErr);
    }
    Py_XDECREF(oldOut);
    Py_XDECREF(oldErr);

    if (buffer) {
        PyRef value(PyObject_CallMethod(buffer.get(), "getvalue", nullptr));
        result.output += toUtf8(value.get());
    }
    return result;
}

std::vector<std::string> PythonRepl::complete(const std::string& text) const
{
    if (!completer_ || text.empty() || text.front() == '.')
        return {};

    GilGuard guard;
    PyRef word(PyUnicode_DecodeUTF8(text.c_str(), static_cast<Py_ssize_t>(text.size()), "replace"));
    if (!word) {
        PyErr_Clear();
        return {};
    }

    std::vector<std::string> matches;
    for (int state = 0; state < static_cast<int>(kMaxMatches); ++state) {
        PyRef match(PyObject_CallMethod(completer_, "complete", "Oi", word.get(), state));
        if (!match || match.get() == Py_None) {
            PyErr_Clear();
            break;
        }
        const std::string candidate = toUtf8(match.get());
        if (!candidate.empty() && candidate != text)
            matches.push_back(candidate);
    }

    std::sort(matches.begin(), matches.end());
    matches.erase(std::unique(matches.begin(), matches.end()), matches.end());
    return matches;
}

void PythonRepl::interrupt()
{
    if (!console_)
        return;

    GilGuard guard;
    PyObject_CallMethod(console_, "resetbuffer", nullptr);
    PyErr_Clear();
}

void PythonRepl::seed(const std::vector<std::string>& statements, std::string* output)
{
    for (const std::string& statement : statements) {
        const PushResult result = push(statement);
        if (output && !result.output.empty())
            *output += result.output;
    }
}

} // namespace UsdStudio::Base
