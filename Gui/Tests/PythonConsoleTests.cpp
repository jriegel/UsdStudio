// (c)2026 Juergen Riegel, mail@juergen-riegel.net
//
// The Python Console dock: the prompt runs against the live document and the
// live selection. The test drives a PythonConsoleWidget exactly like the dock
// does and checks that what is typed there lands in the document, in the
// selection - and back in the view. Keys go in as real key events, so the
// widget's own prompt/history/completion handling is covered as well.
//
// Needs a QApplication (widgets), so it runs on an interactive session only.

#include "Python/GuiPython.h"
#include "Python/PythonConsoleWidget.h"
#include "UsdStageModel.h"

#include <AppContext.h>
#include <Commands/AppCommands.h>
#include <Commands/CommandHistory.h>
#include <Commands/CommandRegistry.h>
#include <Commands/QueryRegistry.h>
#include <Document.h>
#include <Python/AppPython.h>

#include "pxr/usd/sdf/path.h"
#include "pxr/usd/usd/stage.h"

#include <QApplication>
#include <QKeyEvent>
#include <QMimeData>
#include <QItemSelectionModel>

#include <algorithm>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

PXR_NAMESPACE_USING_DIRECTIVE

namespace
{
int failures = 0;

void check(bool condition, std::string_view what)
{
    std::cout << (condition ? "PASS  " : "FAIL  ") << what << std::endl;
    if (!condition)
        ++failures;
}

// Stands in for MainWindow: the same stage model + selection model pair the
// Scene Graph dock uses.
class ModelSelectionContext : public GuiSelectionContext
{
public:
    explicit ModelSelectionContext(UsdStageModel& model)
        : stageModel(model), selection(&model)
    {
    }

    pxr::UsdStageRefPtr stage() const override
    {
        return stageModel.stage();
    }

    std::vector<pxr::SdfPath> selectedPrimPaths() const override
    {
        std::vector<pxr::SdfPath> paths;
        for (const QModelIndex& row : selection.selectedRows(UsdStageModel::NameColumn))
        {
            const pxr::SdfPath path = stageModel.pathForIndex(row);
            if (!path.IsEmpty())
                paths.push_back(path);
        }
        return paths;
    }

    void selectPrimPaths(const std::vector<pxr::SdfPath>& paths, bool extend) override
    {
        if (!extend)
            selection.clear();
        for (const pxr::SdfPath& path : paths)
        {
            const QModelIndex index = stageModel.indexForPath(path);
            if (index.isValid())
                selection.select(index, QItemSelectionModel::Select | QItemSelectionModel::Rows);
        }
    }

    void appendGuiLog(const std::string& text) override
    {
        logText += text;
    }

private:
    UsdStageModel& stageModel;
    QItemSelectionModel selection;
    std::string logText;
};

// Exposes the paste entry point, which the widget keeps protected.
class TestConsole : public PythonConsoleWidget
{
public:
    using PythonConsoleWidget::insertFromMimeData;
};

// Lines the test handed to the prompt that emit lineExecuted (blank ones do not).
int expectedExecutions = 0;

// The Return key's path. The text is not echoed into the view first, so what
// follows the last prompt is exactly what the interpreter produced.
struct LineResult
{
    bool ok = false;
    bool more = false;
    QString text;
};

LineResult typeLine(TestConsole& console, const QString& line)
{
    if (!line.trimmed().isEmpty())
        ++expectedExecutions;
    LineResult result;
    result.ok = console.executeLine(line, &result.more);
    result.text = console.toPlainText();
    return result;
}

void sendKey(TestConsole& console, Qt::Key key, Qt::KeyboardModifiers modifiers = {})
{
    QKeyEvent event(QEvent::KeyPress, key, modifiers);
    QApplication::sendEvent(&console, &event);
}

// Text behind the last prompt: what is currently being typed.
QString inputText(const TestConsole& console)
{
    const QString text = console.toPlainText();
    const int prompt = qMax(text.lastIndexOf(QStringLiteral(">>> ")),
                            text.lastIndexOf(QStringLiteral("... ")));
    return prompt < 0 ? QString() : text.mid(prompt + 4);
}

bool hasMatch(const QStringList& matches, const QString& part)
{
    return std::any_of(matches.begin(), matches.end(),
                       [&part](const QString& m) { return m.contains(part); });
}

} // namespace

int main(int argc, char* argv[])
{
    QApplication app(argc, argv);

    Document document;
    CommandHistory history;
    AppContext context{ document, history };

    CommandRegistry commands;
    QueryRegistry queries;
    registerAppCommands(commands, queries, context); // registers 'usdstudio.app'

    UsdStageModel stageModel;
    ModelSelectionContext selectionContext(stageModel);
    registerGuiPythonModule(selectionContext); // registers 'usdstudio.gui'

    TestConsole console;
    int executed = 0;
    QObject::connect(&console, &PythonConsoleWidget::lineExecuted,
                     [&executed]() { ++executed; });

    check(console.toPlainText().endsWith(QStringLiteral(">>> ")),
          "the widget opens with a prompt");

    // --- the interpreter starts with the app modules seeded -----------------
    LineResult result = typeLine(console, QStringLiteral("x = 1"));
    check(result.ok && !result.more, "the first line starts the interpreter");
    check(console.toPlainText().contains(QStringLiteral("Python 3.")),
          "the console announces the interpreter");
    check(!console.completions(QStringLiteral("app.")).isEmpty()
              && !console.completions(QStringLiteral("gui.")).isEmpty(),
          "usdstudio.app and usdstudio.gui are imported up front");
    check(hasMatch(console.completions(QStringLiteral("Usd")), QStringLiteral("UsdGeom")),
          "the pxr modules are imported up front");

    // --- state, output and the prompt ---------------------------------------
    result = typeLine(console, QStringLiteral("answer = 6 * 7"));
    check(result.ok && !result.more && inputText(console).isEmpty(),
          "an assignment prints nothing and re-prompts");
    result = typeLine(console, QStringLiteral("print(answer)"));
    check(result.text.contains(QStringLiteral("42")), "state survives between lines");
    result = typeLine(console, QStringLiteral("answer"));
    check(result.text.contains(QStringLiteral("42")), "a bare expression shows its value");
    check(inputText(console).isEmpty(), "the prompt returns after the output");

    // --- multi-line blocks --------------------------------------------------
    result = typeLine(console, QStringLiteral("for i in range(3):"));
    check(result.ok && result.more, "a block header asks for more input");
    check(console.toPlainText().endsWith(QStringLiteral("... ")),
          "an open block prompts with '...'");
    result = typeLine(console, QStringLiteral("    print(i)"));
    check(result.ok && result.more, "an indented line keeps the block open");
    result = typeLine(console, QStringLiteral(""));
    check(!result.more && result.text.contains(QStringLiteral("0"))
              && result.text.contains(QStringLiteral("2")),
          "the blank line runs the block");

    typeLine(console, QStringLiteral("if True:"));
    sendKey(console, Qt::Key_Escape);
    check(inputText(console).isEmpty(), "Escape drops the half-written line");
    result = typeLine(console, QStringLiteral("print('back')"));
    check(!result.more && result.text.contains(QStringLiteral("back")),
          "python is not waiting for a body after Escape");

    // --- errors and exit() stay inside the console --------------------------
    result = typeLine(console, QStringLiteral("1/0"));
    check(!result.more && result.text.contains(QStringLiteral("ZeroDivisionError")),
          "a traceback is printed in the console");
    result = typeLine(console, QStringLiteral("exit()"));
    check(result.text.contains(QStringLiteral("SystemExit")),
          "exit() is reported instead of closing the app");
    result = typeLine(console, QStringLiteral("1 + 1"));
    check(result.text.contains(QStringLiteral("2")), "the prompt survives exit()");

    // --- the prompt works on the live document ------------------------------
    typeLine(console, QStringLiteral("app.new_document()"));
    typeLine(console, QStringLiteral("app.define_prim('/World')"));
    typeLine(console, QStringLiteral("app.define_prim('/World/Alpha')"));
    result = typeLine(console, QStringLiteral("app.define_prim('/World/Beta')"));
    check(result.ok, "the prompt can run document commands");
    stageModel.setStage(document.getStage());
    check(document.getStage() && document.getStage()->GetPrimAtPath(SdfPath("/World/Beta")),
          "prims authored at the prompt are in the document");
    check(stageModel.rowCount() == 1, "the scene graph shadows the prompt's document");

    // --- the prompt reads and writes the selection --------------------------
    result = typeLine(console, QStringLiteral("import usdstudio.gui as gui"));
    check(result.ok, "usdstudio.gui imports in the prompt");
    typeLine(console, QStringLiteral("gui.select('/World/Alpha')"));
    check(selectionContext.selectedPrimPaths() == std::vector<SdfPath>{ SdfPath("/World/Alpha") },
          "the prompt drives the model's selection");
    result = typeLine(console, QStringLiteral("gui.get_selection()[0].GetPath().pathString"));
    check(result.text.contains(QStringLiteral("/World/Alpha")),
          "the selection comes back as a real pxr.Usd.Prim");

    // --- completion ---------------------------------------------------------
    check(hasMatch(console.completions(QStringLiteral("gui.")), QStringLiteral("get_selection")),
          "attributes of the gui module complete");
    check(hasMatch(console.completions(QStringLiteral("app.")), QStringLiteral("define_prim")),
          "attributes of the app module complete");
    check(hasMatch(console.completions(QStringLiteral("UsdGeom.Xform")), QStringLiteral("XformOp")),
          "pxr types complete");
    check(console.completions(QStringLiteral("no_such_name_xyz")).isEmpty(),
          "an unknown word offers nothing");

    typeLine(console, QStringLiteral("usdstudioTestValue = 1"));
    console.insertPlainText(QStringLiteral("usdst"));
    sendKey(console, Qt::Key_Tab);
    check(inputText(console) == QStringLiteral("usdstudioTestValue"),
          "Tab completes an unambiguous name");
    sendKey(console, Qt::Key_Escape);

    // --- history ------------------------------------------------------------
    typeLine(console, QStringLiteral("histA = 1"));
    typeLine(console, QStringLiteral("histB = 2"));
    check(console.history().contains(QStringLiteral("histA = 1"))
              && console.history().contains(QStringLiteral("histB = 2")),
          "typed lines are kept");

    sendKey(console, Qt::Key_Up);
    check(inputText(console) == QStringLiteral("histB = 2"),
          "Up walks back through the history");
    sendKey(console, Qt::Key_Up);
    check(inputText(console) == QStringLiteral("histA = 1"),
          "Up again reaches the older line");
    sendKey(console, Qt::Key_Down);
    check(inputText(console) == QStringLiteral("histB = 2"), "Down walks forward again");
    sendKey(console, Qt::Key_Escape);

    // --- pasting a snippet runs it instead of dumping it into one line -------
    QMimeData paste;
    paste.setText(QStringLiteral("pastedList = []\nfor c in 'abc':\n    pastedList.append(c)\n"));
    console.insertFromMimeData(&paste);
    expectedExecutions += 3; // the paste ran three non-blank lines
    result = typeLine(console, QStringLiteral("len(pastedList)"));
    check(result.text.contains(QStringLiteral("3")), "a pasted block ran as input");

    check(executed == expectedExecutions, "every executed line emits lineExecuted");

    std::cout << (failures ? "FAILED " : "OK ") << failures << " failure(s)" << std::endl;
    return failures;
}
