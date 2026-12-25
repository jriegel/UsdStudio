// (c)2024 Juergen Riegel, mail@juergen-riegel.net

#include "../Public/mainwindow.h"




#include <QtWidgets>
#include <QQmlEngine>
#include <QQmlError>
#include <QQuickView>
#include "../Private/ViewerVulkanInstance.h"
#include <assert.h>
#include <iostream>
#include <chrono>
#include <thread>
#include <filesystem>
#include <array>
#include <span>
#include <string>
#include <string_view>

#include <Document.h>
#include <Commands/AppCommands.h>
#include <Commands/CommandHistory.h>
#include <Commands/CommandRegistry.h>
#include <Commands/QueryRegistry.h>
#include <Cli/Cli.h>
#include <Python/AppPython.h>
#include <Python/PythonEngine.h>
#include "../Public/CliServer.h"
#include "../Public/UsdStageModel.h"
#include "../Public/SceneTreeView.h"
#include "../Public/HydraViewerWindow.h"
#include "../Public/HydraViewportItem.h"
#include "../Public/Selection/SelectionManager.h"
#include "../Public/Selection/SelectionCommand.h"
#include "../Public/Python/GuiPython.h"
#include "../Public/Python/PythonConsoleWidget.h"
#include "../Public/Properties/PropertyDock.h"

using namespace std;
using namespace chrono_literals;


MainWindow::MainWindow(QString versionString)
{

 
    //setCentralWidget();

    document = new Document();

    // The Qt-free CommandHistory is the single undo truth: menu actions,
    // Ctrl+Z and remote agents (CLI '--remote') all share this one stack.
    commandHistory = std::make_unique<CommandHistory>();
    commandRegistry = std::make_unique<CommandRegistry>();
    queryRegistry = std::make_unique<QueryRegistry>();
    appContext = std::make_unique<AppContext>(*document, *commandHistory);
    registerCommands();

    // Selection lives here, not in the views: tree rows, Hydra viewport
    // picks, and python scripts all read/write this one manager.
    selectionManager = std::make_unique<SelectionManager>(this);
    connect(selectionManager.get(), &SelectionManager::selectionChanged,
            this, &MainWindow::syncViewsFromSelection);
    // The Properties dock inspects the first selected prim (v1 of the dock
    // edits one prim at a time; the header shows how many are selected).
    connect(selectionManager.get(), &SelectionManager::selectionChanged, this, [this]() {
        if (!propertyDock)
            return;
        const pxr::SdfPathVector& sel = selectionManager->selected();
        propertyDock->setPrimPath(sel.empty() ? pxr::SdfPath() : sel.front());
        propertyDock->setSelectionCount(static_cast<int>(sel.size()));
    });
    // Selection changes join the application undo/redo chain: each real
    // change pushes a SelectionCommand (before -> after) onto the same
    // CommandHistory the stage edits use, so Ctrl+Z steps back through
    // selections too. Changes made by the command itself are guarded.
    connect(selectionManager.get(), &SelectionManager::selectionChanged, this, [this]() {
        if (selectionUndoGuard || !commandHistory)
            return;
        const pxr::SdfPathVector& current = selectionManager->selected();
        if (lastCommittedSelection == current)
            return;
        commandHistory->executeAndPush(std::make_unique<SelectionCommand>(
            *selectionManager, selectionUndoGuard, lastCommittedSelection, current));
        lastCommittedSelection = current;
    });

    // Register the 'usdstudio.gui' python module before the interpreter is
    // initialized (first use: runPythonScript, python.exec/python.run).
    registerGuiPythonModule(*this);

    // Remote control reuses the exact CLI evaluator on this live document.
    cliSession = std::make_unique<UsdStudio::Cli::CliSession>(*appContext, *commandRegistry, *queryRegistry);
    cliServer = std::make_unique<CliServer>(*cliSession, this);
    connect(cliServer.get(), &CliServer::operationDone, this, [this]() {
        refreshHistoryView();
        updateDocumentUi();
    });

    createActions();
    createStatusBar();
    createDockWindows();

    baseTitle = tr("UsdStudio ") + versionString + tr( " with USD 22");
    setWindowTitle(baseTitle);

    // Title/tree follow the document after every execute/undo/redo step.
    updateDocumentUi();

    setWindowIcon(QIcon(":/Resources/images/Icon128.png"));

    setUnifiedTitleAndToolBarOnMac(true);

    readSettings();

    setAcceptDrops(true);

    // Agents drive this instance through 'UsdStudioCmd --remote' by default.
    startRemoteControl();

    // Central 3D viewer: a Vulkan-backed QQuickView embedded into the widget
    // hierarchy via QWindowContainer. QQuickWidget can only render through the
    // OpenGL-based RHI backend; a real window uses the shared QVulkanInstance
    // so the whole app's scene graph runs on Vulkan (matching Hydra's
    // HgiVulkan). Default.qml fills the window; the Hydra viewport plus Qt
    // Quick overlay UI live inside it.
    HydraViewportItem::registerQmlType();
    // Must run before the first QQuickWindow/QQuickView is constructed: the
    // window latches its surface type at construction from the global graphics
    // API, and we need it to pick VulkanSurface, not the Direct3D default.
    auto* vk = ViewerVulkanInstance::ensure();
    QQmlEngine* engine = new QQmlEngine(this);
    // vcpkg's Qt keeps QLibraryInfo paths pointing into the vcpkg tree, which
    // does not hold the deployed QML modules; windeployqt copies them next to
    // the executable, so add that location explicitly.
    engine->addImportPath(QCoreApplication::applicationDirPath() + QStringLiteral("/qml"));
    QQuickView* quickView = new QQuickView(engine, nullptr);
    if (vk)
        quickView->setVulkanInstance(vk);
    quickView->setColor(Qt::black);
    quickView->setResizeMode(QQuickView::SizeRootObjectToView);

    quickView->setSource(QUrl("qrc:/Default.qml"));
    if (quickView->status() == QQuickView::Error) {
        QString msg;
        for (const auto& e : quickView->errors())
            msg += e.toString() + '\n';
        qWarning("MainWindow: Default.qml failed to load: %s",
                 qUtf8Printable(msg));
    }
    if (auto* viewport = quickView->findChild<HydraViewportItem*>())
    {
        viewport->setDocument(document);
        wireViewport(viewport);
    }

    this->setCentralWidget(createWindowContainer(quickView, this));
}

MainWindow::~MainWindow() 
{
    if (hydraViewer)
        hydraViewer->setDocument(nullptr);
    if (document) delete document;
}

void MainWindow::closeEvent(QCloseEvent *event)
{
  

    writeSettings();
    event->accept();
  
}


void  MainWindow::newDocument()
{
  runCommand(commandRegistry->create("document.new", std::span<const std::string_view>{}));
}





void MainWindow::open()
{
  QString fileName = QFileDialog::getOpenFileName(this,
    "Open USD file", nullptr,
    "USD files (*.usd *.usda *.usdc *.usdz);;All files (*.*)");

  if (fileName.isEmpty())
    return;

  try
  {
    std::string fileNameStd = fileName.toStdString();
    std::array<std::string_view, 1> args{ std::string_view(fileNameStd) };
    if (runCommand(commandRegistry->create("document.open", std::span(args))))
      statusBar()->showMessage(tr("Opened document: '%1'").arg(fileName), 3000);
  }
  catch (const std::exception& e)
  {
    statusBar()->showMessage(tr("Could not open '%1': %2").arg(fileName, e.what()), 5000);
  }
}



void MainWindow::registerCommands()
{
  // One registration point for every frontend (AppCommands.cpp): document.*,
  // prim.* and attr.* commands plus all queries, bound to this live
  // document/history pair - the GUI, the CLI and remote agents stay aligned.
  registerAppCommands(*commandRegistry, *queryRegistry, *appContext);
}



bool MainWindow::runCommand(std::unique_ptr<ICommand> command)
{
  if (!command)
    return false;

  try
  {
    // Execute + record atomically: if execute() throws, the command is
    // dropped and the history stays unchanged.
    commandHistory->executeAndPush(std::move(command));
  }
  catch (const std::exception& e)
  {
    statusBar()->showMessage(tr("Command failed: %1").arg(e.what()), 5000);
    return false;
  }

  refreshHistoryView();
  updateDocumentUi();
  return true;
}



void MainWindow::updateDocumentUi()
{
  const std::string file = document ? document->getFileName() : std::string();
  if (file.empty())
    setWindowTitle(baseTitle);
  else
    setWindowTitle(baseTitle + " - " + QFileInfo(QString::fromStdString(file)).fileName());

  // The scene graph dock follows the document: execute, undo and redo all
  // end up here, so the tree never shows a stale stage.
  if (stageModel)
  {
    stageModel->setStage(document ? document->getStage() : pxr::UsdStageRefPtr());
    statusBar()->showMessage(tr("%1 top level prim(s)").arg(stageModel->rowCount()), 3000);
  }

  // The selection survives document switches only as far as the prims exist
  // on the new stage; setStage prunes the rest (emitting selectionChanged).
  if (selectionManager)
    selectionManager->setStage(document ? document->getStage() : pxr::UsdStageRefPtr());

  // The Properties dock rebuilds from the (possibly new) stage on every
  // document change: command, undo, python or remote edit all end here.
  if (propertyDock)
    propertyDock->setStage(document ? document->getStage() : pxr::UsdStageRefPtr());

  // The Hydra viewer re-syncs its stage (and auto-frames) on every document
  // change: open/undo/redo may swap the UsdStage behind the same Document.
  if (hydraViewer)
    hydraViewer->setDocument(document);
}

void MainWindow::refreshHistoryView()
{
  if (!historyView)
    return;

  historyView->clear();
  const std::vector<std::string> entries = commandHistory->descriptions();
  const std::size_t applied = commandHistory->undoDepth();
  for (std::size_t i = 0; i < entries.size(); ++i)
  {
    const QString suffix = (i < applied) ? tr("  (applied)") : tr("  (redoable)");
    historyView->addItem(QString::fromStdString(entries[i]) + suffix);
  }
  if (applied > 0 && applied <= static_cast<std::size_t>(historyView->count()))
    historyView->setCurrentRow(static_cast<int>(applied) - 1);

  if (undoAction)
    undoAction->setEnabled(commandHistory->canUndo());
  if (redoAction)
    redoAction->setEnabled(commandHistory->canRedo());
}

// =========================================================================================================
// ===== Python  ===========================================================================================
// =========================================================================================================

// GuiSelectionContext: what the 'usdstudio.gui' python module talks to. Scripts
// run on the GUI thread (menu, CLI and 'UsdStudioCmd --remote' are all
// event-driven), so touching the view here is safe. The SelectionManager is
// the truth; the tree and viewports follow its selectionChanged signal.

pxr::UsdStageRefPtr MainWindow::stage() const
{
  return document ? document->getStage() : pxr::UsdStageRefPtr();
}

std::vector<pxr::SdfPath> MainWindow::selectedPrimPaths() const
{
  std::vector<SdfPath> paths;
  if (!selectionManager)
    return paths;
  const SdfPathVector& selected = selectionManager->selected();
  paths.assign(selected.begin(), selected.end());
  return paths;
}

void MainWindow::selectPrimPaths(const std::vector<SdfPath> &paths, bool extend)
{
  if (!selectionManager)
    return;

  const SdfPathVector target(paths.begin(), paths.end());
  if (extend)
    selectionManager->addSelection(target);
  else
    selectionManager->setSelection(target);
}

// ---- selection views (tree rows / viewport highlight <-> manager) ---------

void MainWindow::onTreeSelectionChanged()
{
  if (applyingSelectionFromManager || !selectionManager || !stageModel ||
      !sceneTreeView || !sceneTreeView->selectionModel())
    return;

  // Rows, not cells: each selected row is one prim.
  SdfPathVector paths;
  const QModelIndexList rows =
      sceneTreeView->selectionModel()->selectedRows(UsdStageModel::NameColumn);
  paths.reserve(static_cast<std::size_t>(rows.size()));
  for (const QModelIndex &row : rows)
  {
    const SdfPath path = stageModel->pathForIndex(row);
    if (!path.IsEmpty())
      paths.push_back(path);
  }
  selectionManager->setSelection(paths);
}

void MainWindow::onViewportPick(const QString &path, bool append)
{
  // A miss is forwarded as an empty path; keep it as the invalid SdfPath
  // (constructing SdfPath("") would log an ill-formed path warning).
  const SdfPath prim = path.isEmpty() ? SdfPath() : SdfPath(path.toStdString());
  if (selectionManager)
    selectionManager->applyPick(prim, append);
}

void MainWindow::syncViewsFromSelection()
{
  if (!selectionManager)
    return;

  // Tree rows follow the manager. The guard keeps the resulting
  // selectionChanged signal from bouncing back into the manager.
  if (stageModel && sceneTreeView && sceneTreeView->selectionModel())
  {
    applyingSelectionFromManager = true;
    QItemSelectionModel *sel = sceneTreeView->selectionModel();
    sel->clear();
    const QItemSelectionModel::SelectionFlags flags =
        QItemSelectionModel::Select | QItemSelectionModel::Rows;
    QModelIndex firstSelected;
    for (const SdfPath &path : selectionManager->selected())
    {
      // Realizes the rows on the way down; prims hidden by the scene filter
      // or missing from the stage have no row and stay unhighlighted there.
      const QModelIndex index = stageModel->indexForPath(path);
      if (index.isValid())
      {
        sel->select(index, flags);
        if (!firstSelected.isValid())
          firstSelected = index;
      }
    }
    // A selection made elsewhere (3D pick, script) is only visible in the
    // tree if the row is scrolled into view.
    if (firstSelected.isValid())
      sceneTreeView->scrollTo(firstSelected);
    applyingSelectionFromManager = false;
  }

  // Viewports tint the prims through their engines.
  const SdfPathVector& selected = selectionManager->selected();
  for (HydraViewportItem *viewport : viewports)
    if (viewport)
      viewport->setSelectedPaths(selected);
}

void MainWindow::wireViewport(HydraViewportItem *viewport)
{
  if (!viewport || !selectionManager)
    return;

  for (HydraViewportItem *existing : viewports)
    if (existing == viewport)
      return; // already connected (openHydraViewer re-open)

  viewports.push_back(viewport);
  connect(viewport, &HydraViewportItem::primPicked,
          this, &MainWindow::onViewportPick);
  viewport->setSelectedPaths(selectionManager->selected());
}

void MainWindow::appendGuiLog(const std::string &text)
{
  if (logList)
    logList->appendPlainText(QString::fromStdString(text));
}

void MainWindow::runPythonScript()
{
  const QString startDir = QString::fromStdWString(pythonScriptDirectory().wstring());
  const QString fileName = QFileDialog::getOpenFileName(this, tr("Run Python Script"),
      startDir, tr("Python Scripts (*.py)"));
  if (fileName.isEmpty())
    return;

  std::string error;
  if (!initializeGuiPython(&error))
  {
    statusBar()->showMessage(tr("Python error: %1").arg(QString::fromStdString(error)), 8000);
    return;
  }

  std::string scriptError;
  if (!runPythonFile(fileName.toStdString(), &scriptError))
  {
    // The traceback already went into the Script Output dock.
    statusBar()->showMessage(tr("Script failed: %1").arg(QFileInfo(fileName).fileName()), 8000);
    return;
  }

  statusBar()->showMessage(tr("Ran %1").arg(QFileInfo(fileName).fileName()), 5000);
  refreshHistoryView();
  updateDocumentUi();
}

void MainWindow::startRemoteControl()
{
  if (!cliServer || cliServer->isListening())
    return;

  QString activeName;
  QString error;
  if (!cliServer->start(QString::fromUtf8(UsdStudio::Cli::kRemotePipeName), activeName, error))
  {
    statusBar()->showMessage(tr("Remote control unavailable: %1").arg(error), 5000);
    return;
  }

  if (!remoteStatusLabel)
  {
    remoteStatusLabel = new QLabel(this);
    statusBar()->addPermanentWidget(remoteStatusLabel);
  }
  remoteStatusLabel->setText(tr("Remote: %1").arg(activeName));
  remoteStatusLabel->setToolTip(
    tr("CLI agents attach with: UsdStudioCmd --remote <operation>. Several GUIs: use --pipe %1.").arg(activeName));
}

void MainWindow::stopRemoteControl()
{
  if (cliServer)
    cliServer->stop();
  if (remoteStatusLabel)
    remoteStatusLabel->setText(tr("Remote: off"));
}

void MainWindow::exportPrj()
{
    QMimeDatabase mimeDatabase;
    QString fileName = QFileDialog::getSaveFileName(this,
        "Save project", nullptr, "PLMXML (*.plmxml);;Monolythic JT (*.jt);;Uber NOV file (*.nov);;All formats (*.plmxml  *.nov *.jt)");

    if (fileName.isEmpty())
        return;

    //exportProject(fileName);

    statusBar()->showMessage(tr("Start saving project: '%1'").arg(fileName), 2000);
}





void  MainWindow::importFileToProject(QString &fileName, bool visibly, bool insertToSlide)
{
    
}

void MainWindow::about()
{
  QMessageBox::about(this, "About Mercedes Benz Tech Motion USD-Tool",
    "<b>USD-Tool</b> is a simple Plmxml/Jt Viewer application to export USD.<br/><br/>"
      "<br/>"
    " (c) 2022 Mercedes Benz Tech Motion <br/>"
    " Contact: juergen.riegel@mercedes-benz.com "
  );
}

void MainWindow::openHydraViewer()
{
  if (!hydraViewer)
      hydraViewer = std::make_unique<HydraViewerWindow>(document, this);
  else
      hydraViewer->setDocument(document);
  hydraViewer->show();
  wireViewport(hydraViewer->viewportItem());
}

void MainWindow::view_all()
{
  //if (actSelected == 0)
    //uberWidget->zoomToFit();
  //else
    //uberWidget->zoomToFit(actSelected);
}

void MainWindow::zoom_in()
{
  //uberWidget->zoomIn();
}

void MainWindow::zoom_out()
{
  //uberWidget->zoomOut();
}






void MainWindow::createActions()
{
// =========================================================================================================
// ===== File  ===========================================================================================
// =========================================================================================================

  QMenu *fileMenu = menuBar()->addMenu(tr("&File"));
  QToolBar *fileToolBar = addToolBar(tr("File"));

  const QIcon newIcon = QIcon::fromTheme("document-new", QIcon(":/Resources/images/new.png"));
  newAction = new QAction(newIcon, tr("&New"), this);
  newAction->setShortcuts(QKeySequence::New);
  newAction->setStatusTip(tr("Create a new project/scene"));
  newAction->setEnabled(true);
  connect(newAction, &QAction::triggered, this, &MainWindow::newDocument);
  fileMenu->addAction(newAction);
  fileToolBar->addAction(newAction);

  
  const QIcon openIcon = QIcon::fromTheme("document-open", QIcon(":/Resources/images/open.png"));
  openAction = new QAction(openIcon, tr("&Open..."), this);
  openAction->setShortcuts(QKeySequence::Open);
  openAction->setStatusTip(tr("Open a project file"));
  openAction->setEnabled(true);
  connect(openAction, &QAction::triggered, this, &MainWindow::open);
  fileMenu->addAction(openAction);
  fileToolBar->addAction(openAction);
  
  

  fileMenu->addSeparator();

  QAction *quitAct = fileMenu->addAction(tr("&Quit"), this, &QWidget::close);
  quitAct->setShortcuts(QKeySequence::Quit);
  quitAct->setStatusTip(tr("Quit the application"));
  quitAct->setEnabled(true);

  fileMenu->addSeparator();

  // Lets 'UsdStudioCmd --remote' (typically an AI agent) operate on this live
  // instance: same document, same undo history. On by default.
  remoteControlAction = new QAction(tr("&Remote Control"), this);
  remoteControlAction->setCheckable(true);
  remoteControlAction->setChecked(true);
  remoteControlAction->setStatusTip(tr("Let 'UsdStudioCmd --remote' drive this instance over a local pipe"));
  connect(remoteControlAction, &QAction::toggled, this, [this](bool on) {
    if (on)
      startRemoteControl();
    else
      stopRemoteControl();
  });
  fileMenu->addAction(remoteControlAction);

  // Run a python script (usdstudio.app + usdstudio.gui bridge) against the
  // current document. Scripts live next to the executable in <exe>/scripts.
  QAction *runScriptAction = new QAction(tr("&Run Python Script..."), this);
  runScriptAction->setStatusTip(tr("Pick and run a python script against the current document"));
  connect(runScriptAction, &QAction::triggered, this, &MainWindow::runPythonScript);
  fileMenu->addAction(runScriptAction);



// =========================================================================================================
// ===== Edit    ===========================================================================================
// =========================================================================================================

  QMenu *editMenu = menuBar()->addMenu(tr("&Edit"));
  QToolBar *editToolBar = addToolBar(tr("Edit"));

  undoAction = new QAction(tr("Undo"), this);
  undoAction->setShortcuts(QKeySequence::Undo);
  undoAction->setStatusTip(tr("Undo the last command"));
  undoAction->setEnabled(false);
  connect(undoAction, &QAction::triggered, this, [this]() {
    if (commandHistory->undo())
    {
      refreshHistoryView();
      updateDocumentUi();
    }
  });
  editMenu->addAction(undoAction);
  editToolBar->addAction(undoAction);

  redoAction = new QAction(tr("Redo"), this);
  redoAction->setShortcuts(QKeySequence::Redo);
  redoAction->setStatusTip(tr("Redo the last undone command"));
  redoAction->setEnabled(false);
  connect(redoAction, &QAction::triggered, this, [this]() {
    if (commandHistory->redo())
    {
      refreshHistoryView();
      updateDocumentUi();
    }
  });
  editMenu->addAction(redoAction);
  editToolBar->addAction(redoAction);



// =========================================================================================================
// ===== View    ===========================================================================================
// =========================================================================================================

/*
  QToolBar *viewToolBar = addToolBar(tr("View"));
  viewMenu = menuBar()->addMenu(tr("&View"));

  const QIcon viewAllIcon = QIcon::fromTheme("view-viewall", QIcon(":/Resources/images/resize.png"));
  QAction *viewAllAction = new QAction(viewAllIcon, tr("&View all"), this);
  viewAllAction->setStatusTip(tr("Fit the whole scene to the screen"));
  viewAllAction->setEnabled(true);
  connect(viewAllAction, &QAction::triggered, this, &MainWindow::view_all);
  viewMenu->addAction(viewAllAction);
  viewToolBar->addAction(viewAllAction);

  const QIcon zoomInIcon = QIcon::fromTheme("view-zoomin", QIcon(":/Resources/images/plus.png"));
  QAction *zoomInAction = new QAction(zoomInIcon, tr("&Zoom in"), this);
  zoomInAction->setStatusTip(tr("Zoom one step in"));
  zoomInAction->setEnabled(true);
  connect(zoomInAction, &QAction::triggered, this, &MainWindow::zoom_in);
  viewMenu->addAction(zoomInAction);
  viewToolBar->addAction(zoomInAction);

  const QIcon zoomOutIcon = QIcon::fromTheme("view-zoomin", QIcon(":/Resources/images/minus.png"));
  QAction *zoomOutAction = new QAction(zoomOutIcon, tr("&Zoom out"), this);
  zoomOutAction->setStatusTip(tr("Zoom one step out"));
  zoomOutAction->setEnabled(true);
  connect(zoomOutAction, &QAction::triggered, this, &MainWindow::zoom_out);
  viewMenu->addAction(zoomOutAction);
  viewToolBar->addAction(zoomOutAction);

  QAction *newAction = LayerIgnoreAction = new QAction("Reset all transform", this);
  connect(newAction, &QAction::triggered, this, [this]() {
      uberSceneCache->resetAllTransformation();
  });
  viewMenu->addAction(newAction);

  viewMenu->addSeparator();
  */


  // View menu (the legacy view-all/zoom block above belongs to the dead GL
  // view; the Hydra viewport gets its own fresh menu).
  viewMenu = menuBar()->addMenu(tr("&View"));
  QAction *hydraViewerAction = viewMenu->addAction(tr("&Hydra Viewer"), this, &MainWindow::openHydraViewer);
  hydraViewerAction->setStatusTip(tr("Open the OpenUSD Hydra render-delegate viewport window"));



  menuBar()->addSeparator();

  QMenu *helpMenu = menuBar()->addMenu(tr("&Help"));

  QAction *aboutAct = helpMenu->addAction(tr("&About"), this, &MainWindow::about);
  aboutAct->setStatusTip(tr("Show the application's About box"));
}



void MainWindow::createStatusBar()
{
  statusBar()->showMessage(tr("Ready"));
}

void MainWindow::createDockWindows()
{
  // Tree View ==============================================================================================
  // UsdStageModel feeds the view lazily (see its header): nothing is built
  // beyond the chunk the user actually sees.
  stageModel = new UsdStageModel(this);

  QWidget *wrapper = new QWidget();
  QDockWidget *dock = new QDockWidget(tr("Scene Graph"), this);
  // The placement calls below only decide where docks start; every dock may be
  // dragged to any side of the window (left, right or bottom).
  dock->setAllowedAreas(Qt::AllDockWidgetAreas);
  QVBoxLayout *mainLayout = new QVBoxLayout();
  QHBoxLayout *hLayout = new QHBoxLayout;
  searchInput = new QLineEdit();
  searchInput->setPlaceholderText(tr("Filter by name or type"));
  searchInput->setClearButtonEnabled(true);
  hLayout->addWidget(searchInput);
  mainLayout->addLayout(hLayout);

  breadcrumbBar = new BreadcrumbBar(wrapper);
  mainLayout->addWidget(breadcrumbBar);

  sceneTreeView = new SceneTreeView();
  sceneTreeView->setModel(stageModel);
  sceneTreeView->setContextMenuPolicy(Qt::CustomContextMenu);
  mainLayout->addWidget(sceneTreeView);

  breadcrumbBar->setTreeView(sceneTreeView);

  // Tree selection feeds the manager (which drives the viewport highlight
  // and python's usdstudio.gui.get_selection()).
  connect(sceneTreeView->selectionModel(), &QItemSelectionModel::selectionChanged,
          this, &MainWindow::onTreeSelectionChanged);

  wrapper->setLayout(mainLayout);
  dock->setWidget(wrapper);
  addDockWidget(Qt::LeftDockWidgetArea, dock);
  dock->setVisible(true);
  //viewMenu->addAction(dock->toggleViewAction());

  // Debounced filter: typing must not walk the stage on every keystroke.
  searchDebounce = new QTimer(this);
  searchDebounce->setSingleShot(true);
  searchDebounce->setInterval(150);
  connect(searchDebounce, &QTimer::timeout, this, [this]() {
    stageModel->setFilterText(searchInput->text());
    const int matches = stageModel->matchCount();
    if (!searchInput->text().isEmpty())
      statusBar()->showMessage(tr("%1 matching prim(s)").arg(matches), 3000);
  });
  connect(searchInput, &QLineEdit::textChanged, this, [this]() { searchDebounce->start(); });

  QObject::connect(sceneTreeView, &QWidget::customContextMenuRequested, this, &MainWindow::slotTreeContextMenu);

  
  // Command History ==============================================================================================
  // Fed from the Qt-free CommandHistory, the same stack remote agents drive.
  QDockWidget *historyDock = new QDockWidget(tr("Command History"), this);
  historyDock->setAllowedAreas(Qt::AllDockWidgetAreas);
  historyView = new QListWidget(historyDock);
  historyDock->setWidget(historyView);
  addDockWidget(Qt::LeftDockWidgetArea, historyDock);
  historyDock->setVisible(true);

  // Scene Graph and Command History share the left tab group; Script Output
  // and the Python Console live in the bottom area (see below). Nothing here
  // is fixed - all docks accept drops on any side.
  setTabPosition(Qt::AllDockWidgetAreas, QTabWidget::North);
  tabifyDockWidget(dock, historyDock);
  dock->raise();

  // Script Output ==================================================================================================
  // Shows what the python scripts print (stdout/stderr and usdstudio.gui.log).
  logList = new QPlainTextEdit(this);
  logList->setReadOnly(true);
  logList->setMaximumBlockCount(2000);
  logList->setLineWrapMode(QPlainTextEdit::NoWrap);
  QDockWidget *logDock = new QDockWidget(tr("Script Output"), this);
  logDock->setAllowedAreas(Qt::AllDockWidgetAreas);
  logDock->setWidget(logList);
  // First dock of its own in the bottom area, so it spans the window width
  // below the viewport (tabifying it onto the left group would not).
  addDockWidget(Qt::BottomDockWidgetArea, logDock);

  // Python Console ==================================================================================================
  // An interactive ">>>" prompt on the live document (see PythonConsoleWidget):
  // completion and block handling come from python's own code/rlcompleter
  // modules, so 'app.', 'gui.' and every pxr type complete like a real terminal.
  // Created eagerly, but the interpreter only starts on the first line typed.
  pythonConsole = new PythonConsoleWidget(this);
  QDockWidget *consoleDock = new QDockWidget(tr("Python Console"), this);
  consoleDock->setAllowedAreas(Qt::AllDockWidgetAreas);
  consoleDock->setWidget(pythonConsole);
  consoleDock->setStatusTip(tr("Interactive python prompt (usdstudio.app, usdstudio.gui and pxr)"));
  addDockWidget(Qt::BottomDockWidgetArea, consoleDock);
  tabifyDockWidget(logDock, consoleDock);
  consoleDock->raise();

  // A console line can author prims or move the selection, so the docks follow
  // it exactly like they follow a script run or a remote CLI operation.
  connect(pythonConsole, &PythonConsoleWidget::lineExecuted, this, [this]() {
    refreshHistoryView();
    updateDocumentUi();
  });

  QAction *consoleAction = consoleDock->toggleViewAction();
  consoleAction->setStatusTip(tr("Show or hide the interactive python prompt"));
  viewMenu->addAction( consoleAction );

  // Properties =================================================================================================
  // Isaac-Sim-style inspector for the selected prim (PropertyDock.h): the
  // Qt-free PrimProperties layer decides the sections, every edit is emitted
  // as a request and run here through the registered attr.set / attr.clear
  // commands, i.e. onto the same undo stack as everything else.
  propertyDock = new PropertyDock(this);
  QDockWidget *propsDock = new QDockWidget(tr("Properties"), this);
  propsDock->setAllowedAreas(Qt::AllDockWidgetAreas);
  propsDock->setWidget(propertyDock);
  propsDock->setStatusTip(tr("Properties of the selected prim"));
  addDockWidget(Qt::RightDockWidgetArea, propsDock);

  connect(propertyDock, &PropertyDock::attrSetRequested, this,
          [this](const QString& path, const QString& attr, const QString& value, const QString& type) {
    const std::array<std::string, 4> args{ path.toStdString(), attr.toStdString(),
                                           value.toStdString(), type.toStdString() };
    std::vector<std::string_view> views;
    for (const std::string& a : args)
      views.push_back(a);
    runCommand(commandRegistry->create("attr.set", std::span<const std::string_view>(views)));
  });
  connect(propertyDock, &PropertyDock::attrClearRequested, this,
          [this](const QString& path, const QString& attr) {
    const std::array<std::string, 2> args{ path.toStdString(), attr.toStdString() };
    std::vector<std::string_view> views;
    for (const std::string& a : args)
      views.push_back(a);
    runCommand(commandRegistry->create("attr.clear", std::span<const std::string_view>(views)));
  });

  // Add-menu commands: reference.add/payload.add/xform.add all take two
  // string arguments (path + asset path or op type).
  const auto runAdd = [this](const char* cmd, const QString& path, const QString& arg) {
    const std::array<std::string, 2> args{ path.toStdString(), arg.toStdString() };
    std::vector<std::string_view> views;
    for (const std::string& a : args)
      views.push_back(a);
    runCommand(commandRegistry->create(cmd, std::span<const std::string_view>(views)));
  };
  connect(propertyDock, &PropertyDock::referenceAddRequested, this,
          [runAdd](const QString& path, const QString& file) { runAdd("reference.add", path, file); });
  connect(propertyDock, &PropertyDock::payloadAddRequested, this,
          [runAdd](const QString& path, const QString& file) { runAdd("payload.add", path, file); });
  connect(propertyDock, &PropertyDock::xformAddRequested, this,
          [runAdd](const QString& path, const QString& op) { runAdd("xform.add", path, op); });

  QAction *propsAction = propsDock->toggleViewAction();
  propsAction->setStatusTip(tr("Show or hide the prim property editor"));
  viewMenu->addAction( propsAction );
}

void MainWindow::writeSettings()
{
  QSettings settings("UsdStudio", "UsdStudio");

  settings.beginGroup("MainWindow");
  settings.setValue("size", size());
  settings.setValue("pos", pos());
  settings.endGroup();
}

void MainWindow::readSettings()
{
  QSettings settings("UsdStudio", "UsdStudio");

  settings.beginGroup("MainWindow");
  resize(settings.value("size", QSize(400, 400)).toSize());
  move(settings.value("pos", QPoint(200, 200)).toPoint());
  settings.endGroup();
}

void MainWindow::slotTreeContextMenu(const QPoint &point)
{
  QModelIndex index = sceneTreeView->indexAt(point);
  
}

void MainWindow::dragEnterEvent(QDragEnterEvent *event)
{
  if (event->mimeData()->hasUrls() ) {
    event->acceptProposedAction();
  }
}

void MainWindow::dropEvent(QDropEvent *event)
{

    for (const QUrl& url : event->mimeData()->urls())
    {
        QString fileName = url.toLocalFile();
        QFileInfo file(fileName);
    }
  
}
