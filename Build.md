# Build UsdStudio

[VfxPlatform](https://vfxplatform.com/)

## Windows build

Install Visual Studio 2026 Community or Professional with C++ build tools,
CMake 4.2 or newer,
Python with development headers, and vcpkg. Make sure `python`, `cmake`, and
the desired `vcpkg.exe` are on `PATH`.
Setup uses a usable SDK selected by `VULKAN_SDK` or the Windows environment
registry; otherwise, it attempts to install the Vulkan SDK through WinGet.

From a Command Prompt in the repository root, configure the project:

```bat
Setup.bat
```

Setup builds OpenUSD if its installation directory is absent, then configures
CMake in `WinBuild\VS2026`, leaving an existing VS 2022 `WinBuild` cache
untouched. The Windows OpenUSD build includes USD imaging but omits the
standalone `usdview` application, so PySide is not required. Setup also builds
HgiVulkan when its installed library or plugin is missing, including on a retry
after an interrupted HgiVulkan build. Alternatively, if OpenUSD is already
built, configure CMake directly (adjust the vcpkg path):

```bat
set "VCPKG_ROOT=C:\Tools\vcpkg"
cmake -S . -B WinBuild\VS2026 -G "Visual Studio 18 2026" -A x64 "-DCMAKE_TOOLCHAIN_FILE=%VCPKG_ROOT%\scripts\buildsystems\vcpkg.cmake" -DVCPKG_TARGET_TRIPLET=x64-windows
```

Multi-configuration generators offer only `Release` and `RelWithDebInfo`,
matching the OpenUSD release build. Reconfigure an existing build to update its
configuration list.

Build the Release configuration:

```bat
cmake --build WinBuild\VS2026 --config Release --parallel
```

```bat
cmake --build WinBuild\VS2026 --config RelWithDebInfo --parallel
```

The Release executables are placed in `WinBuild\VS2026\bin\Release`. To build a single
target, add `--target UsdStudio` or `--target UsdStudioCmd`.

### Hydra viewer prerequisites (HgiVulkan)

The Hydra viewport (`View > Hydra Viewer`) renders Storm through
`HgiVulkan`, which the OpenUSD build script does not package on Windows.
`ThirdParty\BuildUsd.bat` uses `--usd-imaging` so the `usdImaging` /
`usdImagingGL` bridge libraries are installed. Then build and install the
HgiVulkan shared library into the same OpenUSD tree with

```bat
ThirdParty\BuildHgiVulkan.bat
```

It needs the Vulkan SDK (default `C:\VulkanSDK`, override with `VULKAN_SDK`)
and vendors VulkanMemoryAllocator in `ThirdParty\vma`. CMake picks the
installed `usd_hgiVulkan` import up automatically when present. The Qt6
vcpkg manifest enables the `qtbase` `vulkan` feature for QRhi.

Building `UsdStudio` also deploys its Qt runtime and linked OpenUSD DLLs and
plugin metadata next to the executable. Renderer plugins are loaded at runtime
with `dlopen`, so their own third-party dependencies are not covered by
`TARGET_RUNTIME_DLLS`; the `Gui/Main/CMakeLists.txt` post-build step copies
them explicitly (currently `embree*.dll` and `tbbmalloc*.dll` for `hdEmbree`).
If a plugin DLL cannot resolve an import, the plug system reports
`Failed to load plugin '<name>'` and the renderer silently disappears from the
viewer's renderer list.

### Running the tests

The headless test executables are registered with CTest:

```bat
ctest --test-dir WinBuild\VS2026 -C Release --output-on-failure
```

`UsdStudioAppTests` covers the Qt-free command framework (command registry,
argument parsing, undo/redo) against `Data\Kitchen_set`; `UsdStudioCliTests`
covers the JSON CLI contract (envelope, flags, exit codes, batch mode) against
the same data; `UsdStudioGuiTests`
covers the Qt `QUndoStack` bridge; `UsdStageModelTests` covers the lazy
`UsdStageModel` behind the Scene Graph dock (chunked `fetchMore`, path/index
lookups, filtering and `UsdNotice` refresh) and also uses `Data\Kitchen_set`;
`CameraNavigationTests` covers the Unreal-style camera model in
`HydraCameraController` (upright Z-up camera, rotate/dolly, pan, fly, wheel
dolly); `HydraDefaultLightTests` renders an offscreen stage through both
`hdStorm` and `hdEmbree` and reads back the color AOV to prove the viewer's
default light reaches both delegates (it skips with exit code 0 when no
renderer plugin tree or no Vulkan device is available);
`SelectionManagerTests` covers the shared selection truth (`SelectionManager`
pick/rebind rules, the tree<->manager bridge MainWindow uses, the selection
commands (`SelectionCommand`) replayed through the shared undo stack, and the
click-to-pick-frustum math in `HydraCameraController`); `ViewportPickTests`
renders a quad stage offscreen through `hdStorm` and proves the whole click
path end to end - `pickMatrices` + `TestIntersection` hit the right prim and
`SetSelected` (with `UsdImagingGLRenderParams::highlight = true`) visibly
changes the rendered image (skips with exit code 0 without a Vulkan device or
plugin tree); `PropertyPanelTests` covers the Qt-free prim property model
(`PrimProperties`: sections, schema/custom attribute rows, value round-trips
for every editable value type); `PropertyDockTests` drives the *Properties*
dock widget itself (section rebuilds, editors, the authored checkbox emitting
`attr.clear`, combo commits emitting `attr.set`, the "+ Add" menu entries and
the full-width section header bars). All of these need the
Release configuration built first.

The OpenUSD build installed by `ThirdParty\BuildUsd.bat` includes OpenSubdiv.
CMake uses its OpenSubdiv and TBB package configurations from that installation
by default when available. To use different compatible installations, set
`OpenSubdiv_DIR` or `TBB_DIR` when configuring.

### Troubleshooting: a vcpkg port fails in `applocal.ps1`

If configuring fails with a port such as `pkgconf:x64-windows` reported as
`BUILD_FAILED` and the failing command is `pwsh.exe ... scripts/buildsystems/msbuild/applocal.ps1`
with `Error code: 70`, the port itself built fine. What failed is vcpkg's
post-build step, which runs `applocal.ps1` in PowerShell. Look for
`copy-tool-dependencies-*-err.log` in the port's build tree
(`--x-buildtrees-root`, here `C:\temp\pkgconf`) and you will find instead of a
compiler error:

```
The type initializer for 'System.Management.Automation.ModuleIntrinsics' threw an exception.
```

That is a startup crash of the Microsoft Store (MSIX) preview of PowerShell 7.7,
which is reached through the `%LOCALAPPDATA%\Microsoft\WindowsApps\pwsh.exe`
app-execution alias. It happens when the Documents folder is redirected, e.g. to
OneDrive, while `PSModulePath` in the registry is empty; see
[PowerShell#26536](https://github.com/PowerShell/PowerShell/issues/26536).
PowerShell 7.6.x does not have the bug.

`Setup.bat` avoids it by running `vcpkg fetch powershell-core`, which installs a
portable PowerShell into `<vcpkg>\downloads\tools\` and makes vcpkg use that copy
instead of any `pwsh.exe` on `PATH`. To fix the machine itself instead, remove or
update the Store PowerShell preview, install the PowerShell 7.6.x MSI from
<https://github.com/PowerShell/PowerShell/releases>, or set a non-empty
`PSModulePath` value under `HKCU\Environment`.

## Command line interface (`UsdStudioCmd`)

`UsdStudioCmd.exe` (built from `App\Main`) is a headless, non-interactive
front-end designed for scripts and AI agents. It speaks the same command
registry as the GUI; the GUI itself never parses text.

```bat
WinBuild\VS2026\bin\Release\UsdStudioCmd.exe prim.define /Foo --type Xform
WinBuild\VS2026\bin\Release\UsdStudioCmd.exe --command "prim.define /Foo" --command "attr.set /Foo width 1.5"
WinBuild\VS2026\bin\Release\UsdStudioCmd.exe --agent-help
```

Each process starts with an empty document, so multi-step work runs as one
batch of `--command "..."` lines (or piped stdin lines). Every operation
answers with one deterministic JSON object on stdout; logs and notes never
touch stdout and can be discarded with `2>nul`. Self-documentation:
`--help`, `--schema` (machine-readable flags, commands, queries, actions,
value types and exit codes), `--agent-help` (short token-cheap guide),
`--types`. Useful flags: `--limit`, `--fields`, `--dry-run`, `--text`,
`--pretty`/`--compact`, `--yes`. Errors carry a machine `code`, a resource in
`context` and a human `hint`; unknown operation names include nearest-name
suggestions. Exit codes equal the error codes: `0` ok, `2` usage, `3`
invalidValue, `4` notFound, `5` failed/precondition, `6` internal error.
The CLI executable does not deploy the OpenUSD DLLs next to itself; put the
OpenUSD `bin` directory (e.g. `ThirdParty\OpenUsd_Build_Release\bin`) on
`PATH` when running it.

### Remote control of the running GUI

`--remote` sends the operations to the running UsdStudio GUI instead of a
local process: live document, shared undo history, identical envelopes (each
answer gains an `"exit":<code>` member which the CLI mirrors as its process
exit code). The GUI listens on the named pipe `usdstudio-remote` by default
(toggle in the File menu, active pipe name in the status bar); a second GUI
instance falls back to `usdstudio-remote-<pid>`, selectable with
`--pipe <name>`. No listener: exit `5` with a hint.

```bat
WinBuild\VS2026\bin\Release\UsdStudioCmd.exe --remote stage.info
WinBuild\VS2026\bin\Release\UsdStudioCmd.exe --remote stage.find Stove --limit 5
WinBuild\VS2026\bin\Release\UsdStudioCmd.exe --remote attr.set /Foo width 1.5
WinBuild\VS2026\bin\Release\UsdStudioCmd.exe --remote history.undo
```

For agents driving a live session, see `Doc\Agent-CLI-Skill.md`.

## Embedded Python

USDStudio embeds a CPython interpreter so that python scripts can run inside
the app, the GUI and the CLI. Everything interpreter related lives in
`Base\src\*\Python\PythonEngine.*` (start/stop, `sys.path`, DLL search path,
script execution, module registration, `pip install`), and the script-facing
APIs are the two in-process modules `usdstudio.app` (document work,
`App\src\*\Python\AppPython.*`) and `usdstudio.gui` (selection access,
`Gui\Src\*\Python\GuiPython.*`).

Which interpreter: the one OpenUSD was built against. `pxrConfig.cmake`
requires `Python3 3.13 EXACT`, and the prebuilt `_usd.pyd` imports
`python313.dll`, so a second interpreter (vcpkg's `python3` port is 3.12 at the
pinned baseline) would hijack `find_package(Python3)` and break the pxr
bindings. `Base\cmake\UsdStudioPython.cmake` therefore resolves the
interpreter that belongs to the OpenUSD build and mirrors it into the app.

Deployment (`usdstudio_deploy_python(<target>)`, copies are incremental):

```
bin\<config>\python\              python home (sys.prefix)
bin\<config>\python\python.exe    interpreter and pip
bin\<config>\python\Lib\          stdlib + Lib\site-packages (pxr, pip, and
                                  everything 'pip install' adds)
bin\<config>\python\DLLs\         extension modules
bin\<config>\<target>.exe         python313.dll lands next to the executable
bin\<config>\scripts\             copied from Data\Scripts (GUI target)
```

`USDSTUDIO_PYTHON_HOME` points the engine at a different python home.

Additional libraries install into the app, because the deployed python home is
writable and owns its `site-packages`:

```bat
WinBuild\VS2026\bin\Release\python\python.exe -m pip install numpy
```

The same route is available in-process through `PythonEngine::pipInstall()`;
`PythonEngine::packageDirectory()` is the folder they land in.

Running scripts:

```bat
WinBuild\VS2026\bin\Release\UsdStudio.exe            :: File > Run Python Script...
WinBuild\VS2026\bin\Release\UsdStudioCmd.exe --command "python.run Data\Scripts\demo_load_add_save.py"
WinBuild\VS2026\bin\Release\UsdStudioCmd.exe --remote --command "python.run Data\Scripts\demo_move_selection.py"
```

`python.exec` runs a code string. The GUI routes the interpreter's stdout,
stderr and tracebacks into the *Script Output* dock. `usdstudio.gui` only
exists in the GUI process, hence `--remote` for selection scripts. Scripts run
with `__file__` set and the script's own directory importable, so they can find
their helpers.

### Interactive console

The *Python Console* dock (View > Python Console, tabified with *Script Output*
in the bottom area) is a real `>>>` prompt on the live document:
`Base\src\*\Python\PythonRepl.*` drives python's own `code.InteractiveConsole`
and `rlcompleter` modules, and `Gui\Src\*\Python\PythonConsoleWidget.*` is the
`QPlainTextEdit` in front of it. The first line starts the interpreter and
imports `usdstudio.app as app`, `usdstudio.gui as gui` and
`Usd, UsdGeom, Gf, Sdf` from `pxr`, so typing
`[p.GetPath() for p in app.stage().Traverse()]` is a complete answer.

* `Tab` completes (one candidate inserts, several insert the common prefix and
  list the rest), `Up`/`Down` walk the typed history, `Escape` or `Ctrl+C` drops
  a half-written block, and pasting several lines runs them one by one - an
  indented block stays open until a blank line, exactly like a terminal.
* The prompt executes in the interpreter's `__main__` namespace, so what a
  script put there is visible at the prompt and the other way round.
* What a line printed is captured for that line only, so console text never ends
  up in the *Script Output* dock; `exit()` is reported as `SystemExit` instead
  of closing the application.
* The *Python Console* and *Script Output* docks start tabbed together in the
  bottom area (Python Console in front; bottom > Python Console for the menu);
  every dock can also be dragged to the left, right or top.
* Prompt lines get Python syntax highlighting
  (`Gui\Src\*\Python\PythonSyntaxHighlighter.*`): keywords, builtins, numbers,
  decorators, comments and strings - including triple-quoted strings that
  continue across `...` lines. Interpreter output blocks stay unstyled; on
  Qt 6.8 the highlighter's formats live in the block's `QTextLayout` (not in
  the document fragments), which is what the tests read back.
* `Gui\Tests\PythonConsoleTests.cpp` covers the prompt, multi-line blocks,
  completion, history, pasting, highlighting, and that the prompt edits the
  real document and selection.

The interesting part is that the bridge hands out *genuine* `pxr` python
objects: `App` links OpenUSD's own Boost.Python, whose single global type
registry already knows `UsdPrim`/`UsdStageRefPtr`, so `app.stage()`,
`app.root_prim()` and `gui.get_selection()` return exactly what
`import pxr.Usd` would produce - `stage.Traverse()`, `UsdGeom.Mesh.Define()`,
`Xformable` &c. all work on the live document, with no conversion layer.

Edits made directly through the pxr bindings are not tracked by the command
history (same as an imported file). Use `app.define_prim()`, `app.translate()`
and `app.load()`/`app.save()` when a script step should be undoable and refresh
the Scene Graph dock.

The two examples in `Data\Scripts` are the end-to-end demos:
`demo_load_add_save.py` loads the Kitchen set, takes the root prim, adds a prim
with a `UsdGeom.Mesh` and saves; `demo_move_selection.py` moves what the Scene
Graph dock has selected. `USDSTUDIO_DEMO_SCENE` and `USDSTUDIO_DEMO_OUTPUT`
select the input file and the output file; python snapshots `os.environ` when
the interpreter starts, so set them before launching. `Gui\Tests\GuiPythonTests.cpp`
runs both scripts, so a broken example fails the test suite.

## Prim Properties dock

The *Properties* dock (View > Properties, right dock area) shows the first
selected prim like the Isaac Sim property panel: a sticky header with the
prim's name, type and path, then collapsible sections grouping the prim's
attributes by schema (Imageable, Xform, Mesh, custom attributes ...). The
data layer is Qt-free (`Gui\Src\*\Properties\PrimProperties.*`); the dock
(`Gui\Src\*\Properties\PropertyDock.*`) only keeps a stage handle and the
selected `SdfPath`, so it never caches prim or attribute handles across
`ObjectsChanged` refreshes.

* Every authored value gets an editor matched to its type: bool checkbox,
  int/double spin boxes, tuple editors (per-component spin boxes for
  `GfVec`/`GfQuat`/`GfMatrix` style types), line edits for string/token, and
  combo boxes where the schema declares `allowedTokens` (e.g. `purpose`,
  `visibility`). Unschema'd schema attributes stay editable - writing authors
  the opinion on demand.
* The check box at the right of a row marks an *authored* value; unchecking
  it clears the opinion (for custom attributes it removes the property).
* Edits commit on focus-out / Enter and go through the regular command
  history as `attr.set` (existing command) or `attr.clear` (new command:
  clears the value opinion of schema attributes, removes custom attributes,
  undo restores the exact previous value). Ctrl+Z restores values; the dock
  rebuilds itself from `UsdNotice::ObjectsChanged`, preserving collapsed
  sections and in-progress editor text.
* The "+ Add" button in the sticky header mirrors the Omniverse property
  panel's Add menu: *Attribute* (name/type/value dialog), *Reference* and
  *Payload* (file dialog, runs `reference.add`/`payload.add`), *Stage*
  (set the stage up-axis Y/Z on the default prim) and *TransformOp*
  (translate/rotate*/orient/scale/transform via `xform.add`, which also
  maintains `xformOpOrder`). *Visual Scripting*, *Physics* and *Rendering*
  are disabled placeholders; prim-dependent entries grey out when nothing
  is selected.
* Section titles render as full-width collapsible header bars, following
  the reference screenshot. They toggle on *press* and never take focus:
  a focus-out commit triggered by clicking a header would otherwise rebuild
  the dock mid-click and eat the first click.
* Mesh-style array attributes (points, indices, norms, ...) show just a
  read-only element count ("4096 values") - their contents are never
  stringified and cannot be edited in the dock (use Python or the CLI).
  Oversized text values, relationships and `xformOpOrder` stay read-only.
* Selection changes themselves are undoable: each change is pushed onto the
  shared command history as a `SelectionCommand`, so Ctrl+Z (and remote
  `history.undo`) steps back through selections as well as stage edits.


Install a C++ compiler, CMake 3.30 or newer, Python 3 with development
headers, and vcpkg. Install the system development libraries required by
OpenUSD and the vcpkg Qt ports; on macOS, install the Xcode command-line tools.
On Debian/Ubuntu, vcpkg's dependency builds also require `bison`, `flex`,
`autoconf`, `autoconf-archive`, `automake`, and `libtool`. For Qt's X11
backend, install `^libxcb.*-dev`, `libx11-xcb-dev`, `libglu1-mesa-dev`,
`libxrender-dev`, `libxi-dev`, `libxkbcommon-dev`, `libxkbcommon-x11-dev`,
and `libegl1-mesa-dev`.
The Hydra viewer requires a Vulkan-capable driver and the Vulkan SDK,
including shaderc and the Vulkan utility headers. On Linux x86-64, `Setup.sh`
downloads the pinned LunarG SDK into `ThirdParty/VulkanSDK`, checks its SHA-256
checksum, and reuses it on subsequent runs. It does not install GPU drivers.
An existing SDK can be selected with `VULKAN_SDK` instead; on other platforms,
install and select a suitable SDK manually. Qt must include Vulkan support, Qt Quick,
ShaderTools, and the matching Qt Gui private development headers. The
repository supplies the Vulkan Memory Allocator headers used by OpenUSD.
Follow the SDK's environment setup instructions so its runtime libraries
are discoverable when running the application.
The OpenUSD build downloads and compiles its dependencies and may take a long
time. Set `VCPKG_ROOT` to a writable vcpkg checkout, or put its executable on
`PATH`.

From any directory, run:

```sh
/path/to/UsdStudio/Setup.sh
cmake --build /path/to/UsdStudio/UnixBuild --parallel
```

Setup builds OpenUSD when its `pxrConfig.cmake` is missing, then configures a
Release build in `UnixBuild`. Additional arguments to `Setup.sh` are passed to
CMake, for example `./Setup.sh -DBUILD_GUI=OFF`. To build or update OpenUSD
separately, run `./ThirdParty/BuildUsd.sh`; it reuses its build directories
rather than deleting them. Arguments are passed to OpenUSD's build script, for
example `./ThirdParty/BuildUsd.sh --jobs 4`. Python bindings are installed
inside the OpenUSD installation directory.

The GUI needs OpenUSD with USD Imaging and HgiVulkan. `BuildUsd.sh` enables
both. To add or rebuild HgiVulkan against an existing OpenUSD installation
with USD Imaging, run `./ThirdParty/BuildHgiVulkan.sh`; it rebuilds and
replaces Hgi and HgiInterop as well as HgiVulkan. Stop applications using
that installation first, and use matching OpenUSD sources. If USD Imaging is
missing, rebuild OpenUSD with `./ThirdParty/BuildUsd.sh` and rerun Setup.
Likewise, rebuild OpenUSD if its CMake package exports a native HgiVulkan
target but the corresponding library is missing.
Both scripts automatically find the SDK installed by Setup.

Two fixes make Hydra's renderer-plugin discovery reliable on Linux. OpenUSD's
`HdRendererPlugin::_CreateRendererFromRenderDelegate` probes `IsSupported()`
with *null* create args, which fails whenever the platform-default Hgi cannot
be created (on Linux that is HgiGL, whose GarchGLApi needs a live GL context)
even though the caller already supplied a working Hgi through
`rendererCreateArgs` - every plugin is then skipped and the viewer reports
"No renderer plugins found!". The tracked `ThirdParty/OpenUsd_Src` copy adds
a non-virtual `HdRendererPlugin::_CreateDelegate(rendererCreateArgs)` that
probes with the caller's args instead, so only `libusd_hd.so` needs rebuilding
and plugins built against the base class keep working. Separately,
`HydraViewportRenderer::initialize` touches `PlugRegistry` once before the
first engine construction: the renderer-plugin registry answers from TfType
lookups, which stay empty until the plug system has registered every
plugInfo.json plugin. The OpenUSD installation must keep its top-level
`plugin/usd/plugInfo.json` - restore it with `cmake --install .` in the
OpenUSD build tree if a deployment lost it.

OpenUSD links HgiVulkan against the Vulkan SDK's static
`libshaderc_combined.a`, and CMake leaks that private link into the exported
`hgiVulkan` target's `INTERFACE_LINK_LIBRARIES`. Every executable linking
USD Imaging then bakes the SDK's glslang (~880 `T` symbols) into its own
symbol table, which interposes `libshaderc.so.1`'s PLT calls with an
ODR-mismatched glslang and crashes the first shader compile inside
`glslang::TBuiltIns::addQueryFunctions`. The top-level CMakeLists strips
`Vulkan::shaderc_combined` from both copies of OpenUSD's `pxrTargets.cmake`
(the installed one and the build-tree copy `find_package(pxr)` actually
reads) before the package loads it - idempotently, since the stripped line
is what a clean config leaves behind. HgiVulkan resolves shaderc at runtime
through the deployed `libshaderc.so.1`, which the executables' RUNPATH
already carries.

The executables are in `UnixBuild/bin`. Unlike the Windows build, Qt and
OpenUSD runtimes are not deployed alongside the GUI executable.
Launch the GUI with `./RunUsdStudio.sh` (or pass a different build directory
as its first argument). OpenUSD reads `HGI_ENABLE_VULKAN` during library
initialization, so the launcher sets it to `1` before starting the executable.
Alternatively, export `HGI_ENABLE_VULKAN=1` before running the GUI directly.
Run `ctest --test-dir UnixBuild --output-on-failure` after building; GUI
tests require a usable Qt platform plugin. Remote control uses Unix-domain
sockets in `TMPDIR` (or `/tmp` when `TMPDIR` is unset).

