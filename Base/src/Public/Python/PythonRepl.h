// (c)2026 Juergen Riegel, mail@juergen-riegel.net
#pragma once

#include <string>
#include <vector>

// CPython forward declaration, keeps this header Python.h-free.
struct _object;
using PyObject = _object;

namespace UsdStudio::Base
{

// Interactive python prompt on top of the interpreter PythonEngine owns: the
// part a UI needs (one line at a time, multi-line blocks, tab completion).
//
// It is the thin end of a REPL - the semantics come from python's own
// standard library ("code.InteractiveConsole" decides when a block is complete,
// "rlcompleter" knows how to complete attributes of *any* object, including the
// C++ types USD's bindings register). That keeps behaviour identical to a real
// "python" terminal and needs no third-party widget toolkit inside the app.
//
// The namespace is the interpreter's "__main__" dict, exactly like a normal
// terminal: assignments persist between push() calls, and what a script or a
// module put there is visible to the prompt (and the other way round).
class PythonRepl
{
public:
    struct PushResult
    {
        // Everything the line produced: printed text, the repr() of a bare
        // expression, and any traceback. Captured for this call only.
        std::string output;
        // True when an indented block is still open, i.e. the UI should prompt
        // with "..." and keep the indentation going.
        bool more = false;
    };

    PythonRepl() = default;
    ~PythonRepl();
    PythonRepl(const PythonRepl&) = delete;
    PythonRepl& operator=(const PythonRepl&) = delete;

    // Creates the console and the completer. Starts the interpreter when
    // nothing else has yet; calling it again is a no-op that returns true.
    bool start(std::string* error = nullptr);
    bool isStarted() const { return console_ != nullptr; }

    // Feeds one line (without its trailing newline) to the console. While the
    // line runs, sys.stdout/sys.stderr point into a buffer instead of the
    // engine's output handler, so console text never lands in the GUI log or on
    // the CLI's stderr. Exceptions are reported through 'output' as well -
    // including SystemExit from exit()/sys.exit(), which must not take the host
    // application down.
    PushResult push(const std::string& line);

    // Tab completion for 'text', the word in front of the cursor: names in the
    // console's namespace, or - when 'text' contains a dot - the attributes of
    // that object. Each candidate is the full replacement for 'text' (python
    // appends "(" to callables). Sorted, de-duplicated, capped.
    std::vector<std::string> complete(const std::string& text) const;

    // Drops a half-written block ("for x in y:" with no body) so the next line
    // starts fresh, the way Ctrl-C behaves in a real terminal.
    void interrupt();

    // Namespace the console executes in, for callers that want to seed it
    // (the Gui console imports usdstudio.app/.gui here). Empty before start().
    void seed(const std::vector<std::string>& statements, std::string* output = nullptr);

private:
    PyObject* console_ = nullptr;   // code.InteractiveConsole, owned
    PyObject* completer_ = nullptr; // rlcompleter.Completer, owned
};

} // namespace UsdStudio::Base
