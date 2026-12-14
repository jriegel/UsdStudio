// (c)2026 Juergen Riegel, mail@juergen-riegel.net
#pragma once

#include <Python/PythonRepl.h>

#include <QPlainTextEdit>
#include <QStringList>

QT_BEGIN_NAMESPACE
class QKeyEvent;
class QMimeData;
QT_END_NAMESPACE

// A real python prompt inside the app: ">>> "/"... " prompts, command history
// and Tab completion over /Base's PythonRepl, which drives python's own
// code/rlcompleter modules (see Base/src/Public/Python/PythonRepl.h). Nothing
// here interprets python - the interpreter does, so completion sees exactly the
// C++ types usdstudio.app, usdstudio.gui and the pxr bindings expose.
//
// The view is append-only: everything above the current prompt is finished
// output and cannot be edited. That single rule is what keeps history,
// completion and multi-line blocks predictable.
class PythonConsoleWidget : public QPlainTextEdit
{
    Q_OBJECT

public:
    explicit PythonConsoleWidget(QWidget* parent = nullptr);

    // Hands one line (no trailing newline) to the interpreter, appends what it
    // printed and prompts again. Public because the Return key, a multi-line
    // paste and the tests all take this same route.
    bool executeLine(const QString& line, bool* more = nullptr);

    // python's candidates for 'text'; each one is the full replacement for it.
    QStringList completions(const QString& text) const;

    // What has been typed so far, oldest first.
    QStringList history() const { return history_; }

Q_SIGNALS:
    // Emitted once a line reached the interpreter, so the shell can refresh what
    // a script may have changed (Scene Graph, Command History, title).
    void lineExecuted();

protected:
    void keyPressEvent(QKeyEvent* event) override;
    // Pasting several lines runs them as input instead of dumping them into one
    // line, so a def or a for-loop survives a paste.
    void insertFromMimeData(const QMimeData* source) override;

private:
    // Brings up the interpreter and the console (lazily, so opening the app
    // stays cheap until python is actually used).
    bool ensureStarted();

    void appendText(const QString& text);
    void appendPrompt();
    void replaceInput(const QString& text);
    void browseHistory(int delta);
    void replaceWord(const QString& word, const QString& replacement);
    void completeWord();
    void showMatches(const QStringList& matches, const QString& word);
    void cancelInput();

    QString currentInput() const;
    // The identifier (plus dots) in front of the cursor, e.g. "gui.get_".
    QString wordAtCursor() const;

    UsdStudio::Base::PythonRepl repl_;

    QString prompt_ = QStringLiteral(">>> ");
    // Document position right after prompt_; text before it is read-only.
    int inputStart_ = 0;
    // True while python waits for the rest of an indented block.
    bool blockOpen_ = false;
    bool started_ = false;

    QStringList history_;
    int historyIndex_ = 0; // == history_.size() while not browsing
    QString draft_;        // input that history browsing temporarily replaced
};
