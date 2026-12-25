// (c)2024 Juergen Riegel, mail@juergen-riegel.net

#pragma once
#include <QMainWindow>
#include <QTime>
#include <QPointer>
#include <QTemporaryDir>
#include <QVector>
#include <functional>
#include <memory>

#include "pxr/usd/sdf/path.h"

#include "Python/GuiPython.h"

class Document;
class CommandRegistry;
class ICommand;


QT_BEGIN_NAMESPACE
class QAction;
class QPlainTextEdit;
class QMenu;
class QTreeView;
class QTableView;
class QLineEdit;
class QTimer;
class QLabel;
class QSlider;
class QListWidget;
QT_END_NAMESPACE

class SceneTreeView;
class UsdStageModel;
class BreadcrumbBar;
class PythonConsoleWidget;
class PropertyDock;
class CliServer;
class HydraViewerWindow;
class HydraViewportItem;
class SelectionManager;
class CommandHistory;
class QueryRegistry;
struct AppContext;
namespace UsdStudio::Cli { class CliSession; }

// Also a GuiSelectionContext: that is what the 'usdstudio.gui' python module
// uses to read and change the Scene Graph selection (see Python/GuiPython.h).
class MainWindow : public QMainWindow, public GuiSelectionContext
{
  Q_OBJECT

public:
    MainWindow(QString versionString);

    ~MainWindow();

    // 'usdstudio.gui' python module (GuiSelectionContext): lets a script read
    // and change the Scene Graph selection and write into the Script Output dock.
    pxr::UsdStageRefPtr stage() const override;
    std::vector<pxr::SdfPath> selectedPrimPaths() const override;
    void selectPrimPaths(const std::vector<pxr::SdfPath>& paths, bool extend) override;
    void appendGuiLog(const std::string& text) override;

   

public Q_SLOTS:
  void slotTreeContextMenu(const QPoint&);

Q_SIGNALS:

protected:
  void dragEnterEvent(QDragEnterEvent *event);
  void dropEvent(QDropEvent *event);

private Q_SLOTS:
  void newDocument();
  void open();
  void exportPrj();


  void about();

  void view_all();
  void zoom_in();
  void zoom_out();

  // Opens (or raises) the dedicated Hydra viewport window.
  void openHydraViewer();

  // File menu: pick and run a python script against the live document.
  void runPythonScript();

  // Tree rows -> SelectionManager (guarded against the manager's echo).
  void onTreeSelectionChanged();
  // A viewport pick resolved on the render thread (empty path = miss).
  void onViewportPick(const QString& path, bool append);

  

private:
  void createActions();

  void createStatusBar();
  void createDockWindows();

  // Pushes the SelectionManager's state into the tree rows and the viewport
  // highlight; connected to selectionChanged.
  void syncViewsFromSelection();

  // Connects one viewport (central or Hydra window) to the selection
  // manager: picks in, highlight out. Idempotent per item.
  void wireViewport(HydraViewportItem* viewport);

  // Registers every app operation (commands + queries) against the shared
  // registries/context (see AppCommands.cpp in /App - same entry point the
  // CLI and the tests use).
  void registerCommands();

  // Runs the command through the shared CommandHistory; false if it failed.
  bool runCommand(std::unique_ptr<ICommand> command);

  // Syncs window title from the document's current file.
  void updateDocumentUi();

  // Rebuilds the Command History dock from the CommandHistory and updates
  // the Undo/Redo actions.
  void refreshHistoryView();

  // Toggles the '--remote' named-pipe server (live CLI control for agents).
  void startRemoteControl();
  void stopRemoteControl();

  void writeSettings();
  void readSettings();

  void closeEvent(QCloseEvent *event);

  void importFileToProject(QString &fileName, bool visibly, bool insertToSlide);

  int actSelected = 0;
  QTemporaryDir tempDir;
  QString uberCash;
  QString infoDebug;

  SceneTreeView *sceneTreeView = nullptr;
  UsdStageModel *stageModel = nullptr;
  BreadcrumbBar *breadcrumbBar = nullptr;
  QTableView *slidesTableView = nullptr;
  QTableView *animationTableView = nullptr;
  QPlainTextEdit *logList = nullptr;
  PythonConsoleWidget *pythonConsole = nullptr;
  PropertyDock *propertyDock = nullptr;
  QLineEdit *searchInput = nullptr;
  QTimer *searchDebounce = nullptr;

  Document *document = nullptr;
  // The Qt-free CommandHistory is the single undo truth, so menu actions,
  // Ctrl+Z and remote agents (CLI '--remote') share one stack.
  std::unique_ptr<CommandHistory> commandHistory;
  std::unique_ptr<CommandRegistry> commandRegistry;
  std::unique_ptr<QueryRegistry> queryRegistry;
  std::unique_ptr<AppContext> appContext;
  std::unique_ptr<UsdStudio::Cli::CliSession> cliSession;
  std::unique_ptr<CliServer> cliServer;
  std::unique_ptr<HydraViewerWindow> hydraViewer;

  // Single source of truth for the selected prims: the scene graph tree and
  // every Hydra viewport (3D picking + highlight) sync through it, and the
  // 'usdstudio.gui' python module reads/writes it.
  std::unique_ptr<SelectionManager> selectionManager;
  // Live Hydra viewports (central QQuickView + optional viewer window).
  QVector<QPointer<HydraViewportItem>> viewports;
  // Re-entrancy guard: set while syncViewsFromSelection() writes the tree's
  // selection model, so the resulting tree signal does not echo back.
  bool applyingSelectionFromManager = false;
  // Selection undo/redo: every selection change is pushed onto the shared
  // CommandHistory as a SelectionCommand. 'lastCommittedSelection' is the
  // selection the history currently reflects, and 'selectionUndoGuard' is
  // raised by the command itself so the echo from execute()/undo() does not
  // push a second command (covers Ctrl+Z and remote CLI history.undo alike).
  pxr::SdfPathVector lastCommittedSelection;
  bool selectionUndoGuard = false;

  QString baseTitle;
  

  QMenu *viewMenu;
 
  bool newIsRunnig = false;
  QAction *importAction = nullptr;
  QAction *exportProjectAction = nullptr;
  QAction *newAction = nullptr;
  QAction *openAction = nullptr;
  QAction *undoAction = nullptr;
  QAction *redoAction = nullptr;
  QAction *remoteControlAction = nullptr;
  QListWidget *historyView = nullptr;
  QLabel *remoteStatusLabel = nullptr;

 
};
