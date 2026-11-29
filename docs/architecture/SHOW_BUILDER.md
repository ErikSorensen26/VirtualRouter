# Show Formats — Writing `show` Command Output

A `show` command prints what an XML format says, filled with values a prop tree supplies. There is no per-command rendering code: adding output is adding a file under `VirtualRouter/show/formats/` (or a bundle under `show/formatbatch/`) and, for new data, a prop tree.

## The path of one command

```
grammar node ("action": "PrivExec::SHOW_VERSION")        commands/*.json
   │  SHOW_ACTION(X, T, NAME, "format"): gets ShowHashes = every keyword typed after the show word
   ▼
action::runShow                                           registry/action/global/ShowRun.cpp
   │  every SHOW_ACTION runs it: show::viewOf(format) → values;  Global::getShowFormats() → the format
   ▼
show::Interpreter                                         registry/show/ShowInterpreter.cpp
   │  walks the format's elements, evaluates ${...}, prunes by cmd / if-cmd
   ▼
formatter::Builder (ShowEngine)                           registry/show/show/ShowEngine.cpp
      lines, key/value blocks, tables, legends → console
```

The formats are compiled at boot (`command/show/ShowCompiler.cpp`) into the same `Commands.bin` image as the grammar. The compiler validates every file against `show/show.xsd` and throws on the first error, so a bad format never reaches a running router. Editing a format changes the show source hash, which rebuilds the image.

### A second path onto the same destination: the `show` grammar key

The pipeline above is reached through `"action": "PrivExec::SHOW_<NAME>"` plus a `SHOW_ACTION` row. A grammar node can instead carry `"show": "<format name>"` directly (see `GRAMMAR_SYNTAX.md`'s `show` section) — no action binding, no `SHOW_ACTION` row. It renders the named format against whatever scope the line's own `config`/`traverse` bindings already resolved by the time the node is reached, rather than a `ShowHashes` word list the action handler re-parses. `CommandNode::hasShow()`/`showFormatHash()` carry the binding; execution (the `Executor.hpp` dispatch that would call into `action::runShow` for it) is not yet wired up. The two forms coexist — adding `show` does not require migrating a `SHOW_ACTION`-bound command.

## Files

| Path | Role |
|---|---|
| `show/show.xsd` | The schema; authoritative. `nodes.txt` is its flat lookup view. |
| `show/formats/*.xml` | One format per file; the stem is the format name. |
| `show/formatbatch/*.xml` | One bundle per show root word; commands inside are chosen by `if-cmd`/`unless-cmd`. `_shared.xml` holds shared `<define>`s. |
| `command/show/ShowCompiler.cpp` | XML → image; expands `<define>`/`<use>`. |
| `command/show/nodes/ElementSchema*.hpp` | Node and attribute tables generated from the xsd (`gen_element_schema.py`). |
| `command/show/nodes/CmdCondition.hpp` | The `if-cmd` language. |
| `registry/show/ShowContext.hpp` | `${}` values, scope chain, memoised lookups. |
| `registry/show/ShowExpression.*` | `Expression` (parsed once) and `TextTemplate`. |
| `registry/show/ShowBuilder.hpp` | Prop-tree macros. |
| `registry/show/ShowViews.*` | Format name → prop tree (`SHOW_VIEW_LIST`). |
| `registry/action/global/ShowRun.*` | `runShow`, the handler every `SHOW_ACTION` shares. |
| `registry/show/show/ShowEngine.*` | Text layout: lines, kv, tables, legends. |

## Values: prop trees

A prop tree declares the variables a format may use:

```cpp
#define VERSION_PROPS(X) \
    PROP(X, hostname), \
    PROP(X, hardware, ::hardware::HardwareManager, \
        PROP(X, port_total), \
        PROP_LIST(X, port_type, show::version::PortGroup, \
            PROP(X, port_count), \
            PROP_LIST(X, ifindex)))

namespace show { DEFINE_PROP_TREE(version, VERSION_PROPS, core::Global) }
```

- `PROP` is a scalar, `PROP_LIST` a list. With a type and children, the prop is a parent whose children read from it (one per item for a list).
- A prop's own value is read from its parent's context. The fetcher is `DEFINE_PROP_FETCHER(NAME, PROP, CTX)`.
- Under a list parent, values come back one per item. `repeat`, `rows`, `list` and `join` iterate them, and `${ITEM}` is the current item.
- Lookups are memoised per render, so a fetcher runs once however often a format reads it.

### Props that take a value

A stat function may take one parameter, and a format hands it a typed value with `@N`: `${networks(@1)}` calls
`networks` with the first value typed after the show word. Only pattern tokens count, so keywords never shift the
numbering, and `@1` is the first value, `@2` the second.

- A **pointer** parameter that was not typed is passed null, so the function still answers (all routes, say).
- Any **other** parameter (a value, a reference, an `std::optional`) needs the value: when `@N` was not typed, or the text
  is not that type, the function is not called and shows nothing.
- The text is parsed as the parameter's type: a type with `tryParse`, an `std::string`, or an integer.
- The rows of a list prop are found under the prop's name, called or not, so `networks(@1)` and `networks` are one list.
- A call is made for the whole render: if a format reads a prop plain and later with `@N`, what was read first is read
  again with the argument.

## Elements

The full table is in `show/nodes.txt`. In short:

- **Blocks:** `line`, `prose`, `blank`, `sep`, `raw`, `kv` (with `e`), `section` (with `title`), `indent`, `table`, `legend`, `repeat`, `list`, `define`, `use`.
- **Table:** `thead`, `col`, `tgroup`, `rows`/`row`, with `prefix`, `cell`, `suffix`, `detail`, `empty`.
- **Inline:** `span`, `b`, `bt`, `group`, `join`, `lines`, `pad`, `rjust`, `center`, `tab`, `paren`, `bracket`, `quoted`.
- **Leaf formatters:** `duration`, `x`, `zpad`, `fixed`, `pct`, `asn`, `community`, … — the text content is the value, usually one `${...}`.
- **Expressions** inside `${...}`, `if=`, `unless=`: `+ - * / %`, comparisons, `&& || !`, `?:`, `.size`, string and number literals.

Rules:

- No `<line>` of dashes — use `<sep>` or `table sep="dash"`.
- Nothing hard-coded: names, VRFs and ACLs are variables.
- Collections are `repeat`/`list`/`join`/`rows`, never numbered scalars.
- Times are `<duration>`, not formatted by hand.
- Newlines and indentation in the XML text are removed by the compiler; use literal leading spaces or `<indent>` for output indentation.

## Choosing output by command words

`cmd` consumes words; `if-cmd`/`unless-cmd` test them without consuming.

- **`cmd="a b"`** on a block or kv/legend entry: the block shows when those words were typed next; nested `cmd`s narrow further. A word no `cmd` matches is skipped as a modifier. The compiler rejects a `cmd` path that can't be typed after an action rendering the format.
- **`if-cmd` / `unless-cmd`**: boolean over the typed words. `||`, `&&`, `!`, `( )`; a path (`all summary`) holds when its words appear in order; `^` pins the first word, `$` the last: `^all$` is `all` and nothing else, `^$` is nothing typed.
- **`<define name="x">` / `<use name="x"/>`**: repeat a block run without copying it. A `use` takes its own file's define first, otherwise the single other file that declares it (several is an error). Conditions on a `use` apply to all of its blocks.

## Adding a command

1. Add the grammar node with `"action": "PrivExec::SHOW_<NAME>"` and a `SHOW_ACTION(X, T, SHOW_<NAME>, "format")` entry in the actions list. The entry needs no handler of its own; `action::runShow` renders its format.
2. Add a prop tree if the data isn't already exposed, and list it in `SHOW_VIEW_LIST` (`registry/show/ShowViews.h`) under the format's name. `Internal_ShowViewsTest` fails for a `SHOW_ACTION` whose format has no view.
3. Write the format. Start from a similar one, or add the command to the bundle for its first show word.
4. Run `VirtualRouterFormats dump <dir>` to render every format with placeholder values; the compiler error names the file and element.
5. Add a case to `Internal_ShowInterpreterTest` / `Internal_ShowFormatTest` if the format uses a new construct.

## JSON

The interpreter can build a JSON document while it renders (`Interpreter::emitJson(&JsonBuilder)`), from the same format and the same values as the text:

| Format element | JSON |
|---|---|
| `section` (with a `label` or a `title`) | an object named by the label, else the title |
| `kv` / `e` | a field named by `label`, else the entry's `key` |
| `table` | an array of row objects, one field per cell named by the column's `label`, else its `title` |
| `repeat` | an array with one object per item |
| `list` | an array of the item texts |
| `line`, `prose` | an entry in the enclosing object's `"lines"` |
| `sep`, `blank`, `legend`, `raw` | nothing |

A key is made from text by lowercasing, and joining runs of letters and digits with `-`. A key used twice in one object becomes an array. A value reads as a number or `true`/`false` when its text does (no leading zeros or `+`, at most 15 characters); anything else is a string. The same `label` attribute still overrides the derived key. `VirtualRouterFormats dump <dir> --json` writes `<name>.json` beside each `<name>.txt`.

## Tooling

- `VirtualRouterFormats dump <dir> [--json]` renders all formats (3 s limit each); `watch <file>` re-renders one on every save; `compile <file>` compiles a formats directory (`-d <dir>`); `list-show <file>` writes every `show` command the grammar accepts; `check-bundles <cases> -d <bundles> --members <dir>` proves a bundle renders each command as its own file does.
- `show/tools/show_lint.py` flags dash lines, manual spacing, hard-coded IPs, numbered collections, variables in kv keys, stray text after `</show>`, and unused or unknown `define`s. `--summary` counts by rule.
- `show/tools/show_fmt.py [--write]` drops a `label` the interpreter would derive anyway; it changes nothing else, since trailing spaces and `<raw>` text are content.
- `show/tools/show_golden.py check|update` renders everything and compares the md5 of every text and JSON output with `show/golden.md5`. Run `update` after an intended change, and review what `check` reports before doing so.
- `Internal_ShowInterpreterTest`, `Internal_ShowFormatTest` cover the interpreter and the compiler. `ShowBenchmarkTest` times a 500–4000 row table.
