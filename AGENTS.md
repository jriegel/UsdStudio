# AGENTS.md: guide for AI agents and contributors

USDStudio is a Qt C++ app which utilize the OpenUSD library to load, view and change USD Stages. It uses Hydra 2 render delegates to view the scenes. It is build with AI as first class citizen. 

## Layout

* `/App` - Qt-free application core (`UsdStudioAppLib`). All data work lives
  here, including the command framework in `App/src/Public/Commands`:
  `ICommand` (execute/undo), `CommandRegistry` (name -> factory with typed
  argument parsing from string tokens), `CommandHistory` (headless undo stack)
  and the document commands. Keep these files free of Qt includes so the same
  commands can run from the GUI, tests and the CLI/AI frontend.
* `/Gui` - Qt widgets/QML shell (`UsdStudioGuiLib`). `MainWindow` owns the
  Qt-free `CommandHistory` (undo/redo actions call it directly;
  `UndoCommandAdapter`/`QUndoStack` is an alternative adapter kept for
  reference in `UndoAdapterTests`). It also runs `CliServer`
  (`Gui/Src/{Public,Private}/CliServer.*`): a named-pipe server
  (`usdstudio-remote`, pid-suffixed for a second instance) that lets
  `UsdStudioCmd --remote` drive the live document through the *same*
  `CliSession` evaluator and undo history the user sees. The pipe name is
  shown in the status bar; "Remote Control" in the File menu toggles it.
  The Scene Graph dock shows the stage through
  `UsdStageModel`, a lazy `QAbstractItemModel` shadow tree (chunked
  `fetchMore`, `SdfPath` -> node map, filtering inside the model, refresh via
  `UsdNotice::ObjectsChanged`); `SceneTreeView` and `BreadcrumbBar` are the
  view-side widgets. Never store raw pointers into a stage - the model drops
  its nodes on every `ObjectsChanged` for the touched subtree.
  Selection has one owner: `Selection/SelectionManager` (an `SdfPath` set
  with a `selectionChanged` signal). The tree rows, the Hydra viewports
  (LMB pick via `UsdImagingGLEngine::TestIntersection` on the render thread,
  highlight via `SetSelected`) and the `usdstudio.gui` python module all
  read/write it; `MainWindow` glues the directions with a re-entrancy guard
  (`SelectionManagerTests` covers the semantics and mirrors the bridge).
* `/App/Main` builds `UsdStudioCmd`, the AI-oriented CLI (`App/src/Public/Cli`
  + `App/src/Private/Cli`). Contract: never interactive; exactly one
  deterministic JSON result per operation on stdout
  (`{ok, cmd, data | error{code,message,context,hint}, notes}`); logs and
  notes go to stderr only. Exit codes mirror the error codes (0 ok, 2 usage,
  3 invalidValue, 4 notFound, 5 failed/precondition, 6 internal). Batch mode:
  repeatable `--command "op args"` or stdin lines; a process holds one
  document, so scripts open it first. Self-documentation via `--help`,
  `--schema`, `--agent-help`, `--types`; agent-friendly trimming via
  `--limit`/`--fields`, previews via `--dry-run`. When you change operations,
  flags or exit codes, update `--schema`/`--agent-help` and keep
  `App/Tests/CliTests.cpp` in sync - that test encodes the contract.
  Preferred mode for agents: `--remote` (optionally `--pipe <name>`) sends the
  operations to the running GUI - live document, shared undo history; answers
  carry an extra `"exit":<code>` member. Start with `Doc/Agent-CLI-Skill.md`,
  the agent skill document for driving a running instance.
* Python: `Base/src/{Public,Private}/Python/PythonEngine.*` owns the single
  embedded interpreter - it starts the CPython that OpenUSD was built against
  (deployed to `<exe>/python` by `usdstudio_deploy_python()`, see
  `Base/cmake/UsdStudioPython.cmake`; deliberately no vcpkg `python3`, pxr needs
  3.13 EXACT), sets up `sys.path`/DLL search, runs files and strings with real
  tracebacks, routes stdout/stderr to a host handler (the CLI keeps stdout free
  for its JSON contract), registers in-process modules under the synthetic
  `usdstudio` package and runs `pip install` into `<exe>/python/Lib/site-packages`
  so extra libraries become part of the app. After startup the GIL is released
  and every entry point re-acquires it (`GilGuard`), so scripts can run on the
  GUI thread, a worker thread or the CLI.
  Script-facing modules: `usdstudio.app`
  (`App/src/{Public,Private}/Python/AppPython.*`: `new_document`, `load`, `save`,
  `is_modified`, `file_name`, `stage`, `root_prim`, `prim_at`, `define_prim`,
  `translate`, `undo`, `redo`, `can_undo`, `can_redo`, `log`) and
  `usdstudio.gui` (`Gui/Src/{Public,Private}/Python/GuiPython.*`: `get_selection`,
  `get_selection_paths`, `select(path|paths|prim, extend=False)`,
  `clear_selection`, `log`), which talks to a `GuiSelectionContext` interface
  implemented by `MainWindow` (and by a `UsdStageModel`-backed stand-in in
  `Gui/Tests/GuiPythonTests.cpp`, so it is testable headless). CLI commands
  `python.exec <code>` / `python.run <script>`; examples live in
  `Data/Scripts`.
  Interactive prompt: `Base/src/{Public,Private}/Python/PythonRepl.*` wraps
  python's own `code.InteractiveConsole` and `rlcompleter` through the raw
  CPython C-API (Base links only `Python3::Python`, never Boost.Python) and
  `Gui/Src/{Public,Private}/Python/PythonConsoleWidget.*` is the
  `QPlainTextEdit`-based *Python Console* dock in front of it - append-only view,
  `>>> `/`... ` prompts, Tab completion, Up/Down history, multi-line paste,
  syntax-highlighted input lines
  (`Gui/Src/{Public,Private}/Python/PythonSyntaxHighlighter.*` - colors only
  prompt blocks, output stays plain; on Qt 6.8 highlighter formats live in the
  block's `QTextLayout`, not in document fragments, so tests must read them via
  `ensureBlockLayout` + `QTextLayout::formats()`), seeded with `usdstudio.app`,
  `usdstudio.gui` and the main `pxr` modules. It
  executes in the interpreter's `__main__` dict and captures each line's output
  by swapping `sys.stdout`/`sys.stderr`, so console text never reaches the
  engine's output handler (nor the CLI's stdout contract) and `exit()` cannot
  close the app. `Gui/Tests/PythonConsoleTests.cpp` covers it.
  Pxr interop: those modules are built with *OpenUSD's own* Boost.Python
  (`pxr/external/boost/python.hpp`, the name-mangled `pxr_boost` namespace), so
  `bp::object(prim)` returns a genuine `pxr.Usd.Prim` and the whole USD python
  API works on the live document. Because they live in a library, the
  `BOOST_PYTHON_MODULE` macro is unusable - build the `PyModuleDef` by hand and
  call `bp::detail::init_module`. Edits made through the bindings bypass
  `CommandHistory`; only the command-backed calls (`define_prim`, `translate`,
  `load`, `save`) are undoable.
* New commands: implement `ICommand`, register it in `CommandRegistry`
  (`registerCommand<Cmd, Ctx, Args...>(name, help, context)`; the CLI-facing
  registrations live in `AppCommands.cpp`) and run it through the undo stack.
  Read-only queries go through `QueryRegistry` instead of `ICommand`. Reference prims by `SdfPath` only and batch prims
  edits in an `SdfChangeBlock`.
* Known OpenUSD quirk (prebuilt 26.11): defining a *new* prim while an
  `SdfChangeBlock` is already active can log
  `Failed to define UsdPrim <path>` even though the prim spec is written and
  the prim exists afterwards. Re-verify with a newer OpenUSD before relying on
  it; `Gui/Tests/UsdStageModelTests.cpp` currently authors prims without a
  surrounding change block because of it.
* Tests run via CTest, see `Build.md`.
