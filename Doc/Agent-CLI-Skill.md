# Agent Skill: Driving a running UsdStudio instance from the CLI

This document is written for AI agents and harnesses. It describes how to
inspect, search, edit and undo inside a **running UsdStudio GUI** without
touching mouse or keyboard, using `UsdStudioCmd --remote`.

## Mental model

* The UsdStudio GUI listens on a local named pipe (`usdstudio-remote` by
  default). Its status bar shows the active pipe name.
* `UsdStudioCmd --remote <operation>` connects to that pipe, sends the
  operation and prints one JSON answer line. The operation runs **inside the
  GUI process**: it sees the document the user has open and its edits land in
  the same undo history the user can step through with Ctrl+Z (selection
  changes are recorded in that history too, so `history.undo` also steps
  back through selections).
* One operation per process call is fine; a harness may also batch several
  lines with repeatable `--command`, or pipe lines to stdin.
* Without a running GUI (or with remote control switched off in the File
  menu) the CLI exits `5` and the error hint explains how to fix it. In that
  case you can still run everything *locally* (same commands, fresh empty
  document) by dropping `--remote`.

## Discovery first

Everything the CLI can do is machine-readable. Do not guess - ask:

```
UsdStudioCmd --agent-help            # compact human/agent briefing
UsdStudioCmd --schema                # full JSON: ops, args, flags, exit codes
UsdStudioCmd --types                 # value types accepted by attr.set
UsdStudioCmd --help <operation>      # one operation in detail
```

`--agent-help` and `--schema` always answer locally (no GUI needed) and stay
current because they are generated from the live registries.

## Session workflow

1. **Check the connection and state**

   ```
   UsdStudioCmd --remote stage.info
   ```

   `data.fileName` is the open file (`""` for an unsaved/new stage), plus
   default prim, time range and edit target.

2. **Explore before editing**

   ```
   UsdStudioCmd --remote stage.stats                    # what is in the scene
   UsdStudioCmd --remote stage.children /Some/Path      # one level only
   UsdStudioCmd --remote stage.find Stove --limit 20    # substring search
   UsdStudioCmd --remote prim.get /Some/Path            # one prim in detail
   UsdStudioCmd --remote attr.list /Some/Path           # attributes present
   UsdStudioCmd --remote attr.get /Some/Path local:width
   ```

   Use `--fields path,name` to shrink answers and `--limit N` to cap lists;
   a truncated answer sets `"truncated":true` and adds a note.

3. **Edit undoably**

   ```
   UsdStudioCmd --remote prim.define /New/Thing --type Xform
   UsdStudioCmd --remote attr.set /New/Thing width 1.5
   UsdStudioCmd --remote attr.set /Some/Path xformOp:translate "1,2,3"
   UsdStudioCmd --remote xform.add /New/Thing translate      # op attr + order in one step
   UsdStudioCmd --remote reference.add /New/Thing C:\assets\props.usd
   ```

   `xform.add <prim> <op> [suffix]` creates the `xformOp:<op>` attribute with
   its identity value and appends it to `xformOpOrder` (needs an Xformable
   prim); `reference.add`/`payload.add <prim> <assetPath>` add file
   references/payloads and refuse duplicates.

   Every edit reports `"undoable":true`. Use `--dry-run` to preview an edit
   without applying it.

4. **Verify, then checkpoint**

   Re-read with `prim.get`/`attr.get` after each edit. When the scene is in a
   good state, save it (`document.save` writes the current file; with no file
   yet, pass one: `document.save C:\out\scene.usd`).

5. **Undo freely**

   ```
   UsdStudioCmd --remote history.list     # see the stack (index, description)
   UsdStudioCmd --remote history.undo     # step back
   UsdStudioCmd --remote history.redo     # step forward
   ```

   Undo/redo affect the same stack the user sees in the "Command History"
   dock - never undo more than you own; check `history.list` first.

## Python for bigger edits

When a change needs real code (loops, traversals, geometry authoring), run it
in the embedded interpreter instead of issuing one CLI operation per prim:

```
UsdStudioCmd --remote --command "python.exec \"import usdstudio.app as app; print(app.root_prim().GetPath())\""
UsdStudioCmd --remote --command "python.run Data\Scripts\demo_move_selection.py"
```

`python.exec` takes the code as one quoted argument (`;`-separated statements;
`import usdstudio.app as app` is not implicit), so prefer `python.run` with a
file for anything longer than a line.

* With `--remote` the script runs **inside the GUI**: it edits the document the
  user sees, shares the user's undo stack, and both `usdstudio.app` and
  `usdstudio.gui` are importable. Without `--remote` it runs in the CLI process
  on a fresh document, where only `usdstudio.app` exists.
* The running GUI also has an interactive *Python Console* dock (View > Python
  Console) pre-importing `app`, `gui` and the main `pxr` modules - the same
  interpreter, document and undo history, but for a human typing at a `>>>`
  prompt. It is not reachable through the pipe; keep using `python.exec` /
  `python.run` for automation.
* `usdstudio.app`: `new_document`, `load`, `save`, `is_modified`, `file_name`,
  `stage`, `root_prim`, `prim_at`, `define_prim`, `translate`, `undo`, `redo`,
  `can_undo`, `can_redo`, `log`.
* `usdstudio.gui`: `get_selection`, `get_selection_paths`,
  `select(path|paths|prim, extend=False)`, `clear_selection`, `log`.
* `app.stage()`, `app.root_prim()` and `gui.get_selection()` return **real
  `pxr` objects** - `from pxr import Usd, UsdGeom` and use the full USD python
  API on the live document; there is no wrapper type to convert.
* Command-backed calls (`load`, `save`, `define_prim`, `translate`) are undoable
  through `history.undo` and update the Scene Graph dock. Writing attributes
  straight through pxr works but bypasses the history, so prefer the `app`
  calls for anything a user should be able to undo.
* Script output (`print`, `gui.log`, tracebacks) goes to stderr - stdout keeps
  the single JSON answer line. A failing script gives `"ok":false` with the
  traceback in `error.hint`; UsdStudio's error categories show up in the
  exception text (`notFound: ...`, `invalidValue: ...`).

Examples in `Data\Scripts`: `demo_load_add_save.py` (load a file, take the root
prim, add a prim with a mesh, save) and `demo_move_selection.py` (move what the
Scene Graph dock has selected). Both are executed by the `GuiPythonTests` test,
so treat them as maintained code.

## Reading answers

stdout is exactly one compact JSON line per operation:

```
{"ok":true,"cmd":"stage.find","data":{...},"exit":0}
{"ok":false,"cmd":"attr.set","error":{"code":"notFound","message":"...","hint":"..."},"exit":4}
```

* Always branch on `ok` first; then read `error.code` and `error.hint` - the
  hint names the command to run next (e.g. run `stage.find` to get the path).
* Exit codes equal the CLI contract: `0` ok, `2` usage, `3` invalidValue,
  `4` notFound, `5` failed/precondition, `6` internal. The remote transport
  mirrors the code the GUI operation produced.
* Logs, warnings and USD loader chatter go to stderr - never parse stdout
  for them.

## Failure handling

* `No running UsdStudio instance is listening for remote control on pipe
  '<name>'` (exit 5): start the GUI, or ask the user; several GUIs running:
  the status bar of the wanted one shows its pipe name, pass it via
  `--pipe <name>`.
* `The UsdStudio remote pipe ... is busy` (exit 5): another CLI is talking to
  that instance; retry shortly or target another instance.
* Unknown operation (exit 2): the answer carries `Did you mean: ...?`
  suggestions; `--schema` lists every valid name.

## Rules of thumb

1. Query before you write; write small; verify after each write.
2. Prefer `stage.find`/`stage.children` over dumping whole trees.
3. One logical change per operation so the user's undo steps stay meaningful.
4. Never `document.new` or `document.open` over unsaved user work without
   asking - the change is undoable, but the user might not notice.
5. Trust the envelopes, not the process exit code alone; `"ok":true` means
   the GUI applied the operation.
