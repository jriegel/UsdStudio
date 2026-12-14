// (c)2026 Juergen Riegel, mail@juergen-riegel.net
#include "../../Public/Python/PythonConsoleWidget.h"

#include "../../Public/Python/GuiPython.h"
#include "../../Public/Python/PythonSyntaxHighlighter.h"
#include <Python/PythonEngine.h>

#include <QApplication>
#include <QFontDatabase>
#include <QKeyEvent>
#include <QMimeData>
#include <QTextCursor>

#include <string>
#include <vector>

using UsdStudio::Base::PythonEngine;

namespace
{
const QString kTopPrompt = QStringLiteral(">>> ");
const QString kBlockPrompt = QStringLiteral("... ");

constexpr int kIndent = 4;          // what Tab inserts on an empty block line
constexpr int kMaxHistory = 500;    // typed lines kept for Up/Down
constexpr int kMaxShownMatches = 60;

// Modules the prompt starts with: the document, the selection and the USD types
// a user needs most. Import failures are reported in the console instead of
// stopping it (a machine without pxr in the runtime still gets a python prompt).
const std::vector<std::string> kSeed = {
    "import usdstudio.app as app",
    "import usdstudio.gui as gui",
    "from pxr import Usd, UsdGeom, Gf, Sdf",
};

bool isWordChar(QChar character)
{
    return character.isLetterOrNumber() || character == QLatin1Char('_')
        || character == QLatin1Char('.');
}

QString commonPrefix(const QStringList& values)
{
    QString prefix;
    for (int i = 0; i < values.size(); ++i)
    {
        if (i == 0) {
            prefix = values.at(0);
            continue;
        }
        int length = 0;
        while (length < prefix.size() && length < values.at(i).size()
            && prefix.at(length) == values.at(i).at(length))
            ++length;
        prefix.truncate(length);
    }
    return prefix;
}
} // namespace

PythonConsoleWidget::PythonConsoleWidget(QWidget* parent)
    : QPlainTextEdit(parent)
{
    setLineWrapMode(QPlainTextEdit::NoWrap);
    setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    // Ctrl+Z is the document's undo (the shared CommandHistory), and console
    // text that can be undone/re-done would only scramble the prompt.
    setUndoRedoEnabled(false);
    setTabChangesFocus(false);
    setContextMenuPolicy(Qt::DefaultContextMenu);

    // Colouring of the prompt lines (interpreter output stays plain); it owns
    // itself through the document, which the widget destroys.
    new PythonSyntaxHighlighter(document());

    appendText(tr("UsdStudio python console - python against the live document.\n"
                  "Tab completes, Up/Down walks the history, Escape or Ctrl+C cancels a block.\n"
                  "The first line starts the interpreter and imports app, gui and the pxr modules.\n\n"));
    appendPrompt();
}

bool PythonConsoleWidget::executeLine(const QString& line, bool* more)
{
    // Close the input line first: everything the console reports goes below it.
    appendText(QStringLiteral("\n"));

    draft_.clear();
    // Consecutive duplicates come from history recall; a terminal does not
    // store those twice either.
    if (!line.trimmed().isEmpty() && (history_.isEmpty() || history_.last() != line))
    {
        history_.append(line);
        if (history_.size() > kMaxHistory)
            history_.removeFirst();
    }
    // Not browsing any more: the next Up starts at the line just typed.
    historyIndex_ = history_.size();

    if (!ensureStarted())
    {
        blockOpen_ = false;
        appendPrompt();
        if (more)
            *more = false;
        return false;
    }

    const UsdStudio::Base::PythonRepl::PushResult result = repl_.push(line.toStdString());
    blockOpen_ = result.more;
    if (more)
        *more = result.more;

    if (!result.output.empty())
    {
        QString output = QString::fromStdString(result.output);
        if (!output.endsWith(QLatin1Char('\n')))
            output += QLatin1Char('\n');
        appendText(output);
    }
    appendPrompt();

    if (!line.trimmed().isEmpty())
        Q_EMIT lineExecuted();
    return true;
}

QStringList PythonConsoleWidget::completions(const QString& text) const
{
    QStringList result;
    if (!repl_.isStarted())
        return result;
    for (const std::string& match : repl_.complete(text.toStdString()))
        result << QString::fromStdString(match);
    return result;
}

// ---------------------------------------------------------------------------
// input handling
// ---------------------------------------------------------------------------

void PythonConsoleWidget::keyPressEvent(QKeyEvent* event)
{
    const bool control = (event->modifiers() & Qt::ControlModifier) != 0;

    // Ctrl+C copies a selection; on an empty selection it behaves like the
    // terminal's interrupt and drops the line/block being typed.
    if (control && event->key() == Qt::Key_C)
    {
        if (textCursor().hasSelection())
        {
            QPlainTextEdit::keyPressEvent(event);
            return;
        }
        cancelInput();
        return;
    }

    switch (event->key())
    {
    case Qt::Key_Return:
    case Qt::Key_Enter:
        executeLine(currentInput());
        return;

    case Qt::Key_Tab:
    {
        if (textCursor().position() < inputStart_)
            return;
        // Inside an indented block Tab has to indent, otherwise it completes.
        if (blockOpen_ && currentInput().trimmed().isEmpty())
            insertPlainText(QString(kIndent, QLatin1Char(' ')));
        else
            completeWord();
        return;
    }

    case Qt::Key_Up:
        if (!control && textCursor().position() >= inputStart_)
        {
            browseHistory(-1);
            return;
        }
        break;

    case Qt::Key_Down:
        if (!control && textCursor().position() >= inputStart_)
        {
            browseHistory(1);
            return;
        }
        break;

    case Qt::Key_Escape:
        cancelInput();
        return;

    default:
        break;
    }

    // Editing above the prompt is not a thing: navigate and copy there, but
    // typing jumps back to the prompt instead of corrupting output.
    const bool typing = (!event->text().isEmpty() && event->text().at(0).isPrint())
        || event->key() == Qt::Key_Backspace || event->key() == Qt::Key_Delete;
    if (typing)
    {
        const QTextCursor cursor = textCursor();
        if (cursor.hasSelection() && cursor.selectionStart() < inputStart_)
            return;
        if (cursor.position() < inputStart_)
            moveCursor(QTextCursor::End);
    }

    QPlainTextEdit::keyPressEvent(event);
}

void PythonConsoleWidget::insertFromMimeData(const QMimeData* source)
{
    const QString text = source ? source->text() : QString();
    if (text.indexOf(QLatin1Char('\n')) < 0 || textCursor().position() < inputStart_)
    {
        QPlainTextEdit::insertFromMimeData(source);
        return;
    }

    // Several lines at once means a snippet was pasted: run it line by line so
    // indentation and block completion behave exactly as if it had been typed.
    const QStringList lines = text.split(QLatin1Char('\n'));
    for (QString line : lines)
    {
        if (line.endsWith(QLatin1Char('\r')))
            line.chop(1);
        replaceInput(line);
        executeLine(line);
    }
}

// ---------------------------------------------------------------------------
// prompt / output plumbing
// ---------------------------------------------------------------------------

bool PythonConsoleWidget::ensureStarted()
{
    if (started_)
        return true;

    std::string error;
    // Same entry point the "Run Python Script..." action uses, so the console
    // and the scripts share interpreter, modules and undo history.
    if (!initializeGuiPython(&error))
    {
        appendText(tr("python could not start: %1\n").arg(QString::fromStdString(error)));
        return false;
    }
    if (!repl_.start(&error))
    {
        appendText(tr("python console could not start: %1\n").arg(QString::fromStdString(error)));
        return false;
    }
    started_ = true;

    appendText(tr("Python %1 - document and selection are live.\n")
                   .arg(QString::fromStdString(PythonEngine::version())));

    std::string seedOutput;
    repl_.seed(kSeed, &seedOutput);
    if (!seedOutput.empty())
        appendText(QString::fromStdString(seedOutput));
    return true;
}

void PythonConsoleWidget::appendText(const QString& text)
{
    // Through the widget's cursor, which keeps the view scrolled to the prompt.
    moveCursor(QTextCursor::End);
    insertPlainText(text);
}

void PythonConsoleWidget::appendPrompt()
{
    prompt_ = blockOpen_ ? kBlockPrompt : kTopPrompt;
    appendText(prompt_);
    inputStart_ = textCursor().position();
}

QString PythonConsoleWidget::currentInput() const
{
    QTextCursor cursor = textCursor();
    cursor.setPosition(inputStart_);
    cursor.movePosition(QTextCursor::End, QTextCursor::KeepAnchor);
    QString typed = cursor.selectedText();
    // A QPlainTextEdit selection marks line breaks with U+2028.
    typed.replace(QChar(0x2028), QLatin1Char('\n'));
    return typed;
}

void PythonConsoleWidget::replaceInput(const QString& text)
{
    QTextCursor cursor = textCursor();
    cursor.setPosition(inputStart_);
    cursor.movePosition(QTextCursor::End, QTextCursor::KeepAnchor);
    cursor.insertText(text);
    setTextCursor(cursor);
}

void PythonConsoleWidget::browseHistory(int delta)
{
    if (history_.isEmpty())
        return;

    if (historyIndex_ == history_.size())
        draft_ = currentInput(); // remember what was typed while browsing
    historyIndex_ = qBound(0, historyIndex_ + delta, history_.size());

    replaceInput(historyIndex_ == history_.size() ? draft_ : history_.at(historyIndex_));
}

void PythonConsoleWidget::cancelInput()
{
    repl_.interrupt(); // discard a half-written block on the python side too
    blockOpen_ = false;
    replaceInput(QString());
    appendText(QStringLiteral("\n"));
    appendPrompt();
}

// ---------------------------------------------------------------------------
// completion
// ---------------------------------------------------------------------------

QString PythonConsoleWidget::wordAtCursor() const
{
    const int cursorPosition = textCursor().position();
    if (cursorPosition < inputStart_)
        return QString();

    QTextCursor cursor = textCursor();
    cursor.setPosition(inputStart_);
    cursor.setPosition(cursorPosition, QTextCursor::KeepAnchor);
    const QString typed = cursor.selectedText();

    int start = typed.size();
    while (start > 0 && isWordChar(typed.at(start - 1)))
        --start;
    return typed.mid(start);
}

void PythonConsoleWidget::replaceWord(const QString& word, const QString& replacement)
{
    QTextCursor cursor = textCursor();
    cursor.movePosition(QTextCursor::Left, QTextCursor::KeepAnchor, word.size());
    cursor.insertText(replacement);
    setTextCursor(cursor);
}

void PythonConsoleWidget::completeWord()
{
    const QString word = wordAtCursor();
    if (word.isEmpty() || word == QLatin1String("."))
    {
        QApplication::beep();
        return;
    }

    const QStringList matches = completions(word);
    if (matches.isEmpty())
    {
        QApplication::beep();
        return;
    }

    if (matches.size() == 1)
    {
        replaceWord(word, matches.first());
        return;
    }

    // Grow the word as far as all candidates agree, then list what is left.
    const QString prefix = commonPrefix(matches);
    if (prefix.size() > word.size())
        replaceWord(word, prefix);
    showMatches(matches, word);
}

void PythonConsoleWidget::showMatches(const QStringList& matches, const QString& word)
{
    const QString input = currentInput();

    // Move the line that is still being typed out of the way, print the
    // candidates, then put it back: the prompt stays the last line.
    QTextCursor cursor = textCursor();
    cursor.setPosition(inputStart_);
    cursor.movePosition(QTextCursor::End, QTextCursor::KeepAnchor);
    cursor.removeSelectedText();

    QStringList names;
    names.reserve(matches.size());
    for (const QString& match : matches)
        names << (match.startsWith(word) ? match.mid(word.size()) : match);

    const int shown = qMin(names.size(), kMaxShownMatches);
    cursor.insertText(names.mid(0, shown).join(QStringLiteral("  ")) + QLatin1Char('\n'));
    if (names.size() > shown)
        cursor.insertText(tr("... %1 more\n").arg(names.size() - shown));

    cursor.insertText(prompt_);
    inputStart_ = cursor.position();
    cursor.insertText(input);
    setTextCursor(cursor);
}
