# Show Builder — Writing `show` Command Output

A `show` command is declared once, as a list of entries, and rendered into lines.
`DEFINE_SHOW` turns that list into a struct with a `render()` function; the
action that implements the CLI command calls it and prints the result.

Output is a list of `Line`s. Colour, where it is used at all, comes back as
`(text, Style)` runs — the builder never emits escape codes, so the same command
serves a terminal, a file, or the web API. The same entry list also renders to
JSON through `renderJson()` (see [JSON Output](#json-output)).

**Include:** `registry/action/ShowBuilder.hpp` — that one header pulls in the
whole builder.

**Live example:** `VirtualRouterExec -S` (`--show-demo`) renders a demo command
from `main.cpp` that uses every feature on this page, in four label/width
combinations. Every output sample below is copied from that run.

---

## Table of Contents

- [Files](#files)
- [A First Command](#a-first-command)
- [Rendering and Printing](#rendering-and-printing)
- [The Entry List](#the-entry-list)
- [Conditions](#conditions)
- [Labels](#labels)
- [Pieces](#pieces)
- [Value Helpers](#value-helpers)
- [Lines and Blocks](#lines-and-blocks)
- [Sections and Indentation](#sections-and-indentation)
- [Key/Value Lines](#keyvalue-lines)
- [Control Flow](#control-flow)
- [Tables](#tables)
- [Legends](#legends)
- [Composition](#composition)
- [Output](#output)
- [Colour](#colour)
- [JSON Output](#json-output)
- [Code Size](#code-size)
- [Adding a New Value Type](#adding-a-new-value-type)
- [Errors](#errors)

---

## Files

All in `VirtualRouter/src/registry/action/`, all in `namespace action::show`.

| File | Holds |
|---|---|
| `ShowBuilder.hpp` | the entry macros, `DEFINE_SHOW`, `DEFINE_SHOW_PLAIN` — **the header to include** |
| `ShowDsl.hpp` | `Dsl`, the helpers usable unqualified inside an entry list |
| `ShowCompose.hpp` | the fragment types behind `cat`, `pad`, `join`, …, the `Composer`, `normalize` and `compose` |
| `ShowValues.h/.cpp` | how a single value is spelled: leaves (`Hex`, `Duration`, …) and the router types |
| `ShowCond.hpp` | `LabelBits` and conditions: `_`, labels, `when()`, `!`, `&&`, `\|\|` |
| `ShowLabels.hpp` | `NoLabels`, `labels(...)`, label inheritance for `FRAGMENT` |
| `ShowSpecs.hpp` | `col()`, `table()`, `sect()`, `kvBlock()`, `legend()` option builders |
| `ShowText.hpp` | `StyledText`, `Composition`, the enums (`Align`, `Overflow`, …), `SHOW_ENGINE` / `SHOW_INLINE` |
| `ShowEngine.h/.cpp` | the text renderer: `Builder`, `Table`, `Legend`, `Line`, `Output` |
| `ShowJson.h/.cpp` | the JSON renderer: `JsonOut`, `JsonTable`, typed values, key naming |

`ShowBuilder3.*` and `ShowBuilder4.*` are the earlier single-file versions of
the same design. They still build, inside `inline namespace v3` / `v4` so their
symbols don't collide with the current builder's in the same library, but new
commands use `ShowBuilder.hpp`.

---

## A First Command

```cpp
#include "registry/action/ShowBuilder.hpp"
#include "types/IPAddress.h"   // a show command includes the types it names

#define SHOW_NBR_LABELS(X) X(DETAIL) X(BRIEF)

#define SHOW_NBR(X) \
    X(LINE, _, "OSPF neighbours on ", iface) \
    X(SECTION_BEGIN, _, sect(), "Summary") \
        X(KV, _, "Count", ": ", nbrs.size()) \
        X(KV, DETAIL, "Router ID", ": ", rid) \
    X(SECTION_END) \
    X(TABLE_BEGIN, _, table()) \
        X(COL, _, "Address", col()) \
        X(COL, !BRIEF, "Uptime", col().right()) \
        X(ROWS_BEGIN, _, n, nbrs) \
            X(CELL, _, n.addr) \
            X(CELL, !BRIEF, uptime(n.up)) \
        X(ROWS_END) \
    X(TABLE_END)

DEFINE_SHOW(ShowNbr, SHOW_NBR_LABELS, SHOW_NBR,
            const std::vector<Nbr>& nbrs, types::IPv4Address rid,
            interface::InterfaceKey iface)
```

The pieces:

- `SHOW_NBR_LABELS` names the command's [labels](#labels).
- `SHOW_NBR` is the [entry list](#the-entry-list): one `X(KIND, COND, args...)`
  per entry, joined with `\`.
- `DEFINE_SHOW(Name, Labels, List, params...)` declares `action::ShowNbr`. The
  trailing parameters become the parameters of `render()`, and the entries use
  them by name.

Rules for `DEFINE_SHOW`:

- **File scope only.** It opens `namespace action` itself, so it cannot sit
  inside another namespace or a function.
- **No trailing semicolon.**
- Every type named in the parameters must be declared before it.

### Without labels

A command with nothing to switch on uses `DEFINE_SHOW_PLAIN`, and every entry's
condition is `_` (or a runtime `when()`):

```cpp
#define SHOW_VER(X) X(KV, _, "Version", ": ", version)
DEFINE_SHOW_PLAIN(ShowVersion, SHOW_VER, std::string_view version)
```

Its `Labels` type is `NoLabels`; pass `{}` when rendering.

---

## Rendering and Printing

`DEFINE_SHOW` gives the struct two `render` overloads:

```cpp
static Output render(const Labels& labels, Args&&... args);                        // 80 columns
static Output render(const Options& options, const Labels& labels, Args&&... args);
```

`Options` has one field, `width` (default 80; `0` means unlimited):

```cpp
const action::show::Output out = action::ShowNbr::render(
    action::show::Options{.width = controller.getTerminalWidth()},
    action::ShowNbr::labels(action::ShowNbrLabel::DETAIL),
    nbrs, rid, iface);
```

Printing it to a CLI session, with colour. The terminal is in raw mode, so lines
end in `\r\n`, as in `PrivilegedActions.cpp`:

```cpp
for (const action::show::Line& line : out.lines)
{
    for (const action::show::Segment& segment : line.segments())
        ctx.terminal.controller.print(std::string(segment.text), segment.style);
    ctx.terminal.controller.print("\r\n");
}
```

Without colour, `out.str()` is the plain text with `\n` after every line.

---

## The Entry List

The list is an X-macro: a `#define` taking one parameter `X`, applied to each
entry. Every entry is

```
X(KIND, COND, args...)
```

`KIND` is one of the keywords below, `COND` is a [condition](#conditions), and
the rest depends on the kind. `*_END`, `ELSE` and the `*_EMPTY` entries take no
arguments at all.

| Kind | Shape | Section |
|---|---|---|
| `LINE` | `X(LINE, c, pieces...)` | [Lines](#lines-and-blocks) |
| `PROSE` | `X(PROSE, c, pieces...)` | [Lines](#lines-and-blocks) |
| `BLANK` | `X(BLANK, c)` | [Lines](#lines-and-blocks) |
| `SEPARATOR` | `X(SEPARATOR, c, "pattern", width)` | [Lines](#lines-and-blocks) |
| `RAW` / `RAW_INDENTED` | `X(RAW, c, text)` | [Lines](#lines-and-blocks) |
| `KV` | `X(KV, c, "key", "sep", pieces...)` | [Key/Value](#keyvalue-lines) |
| `KV_BLOCK_BEGIN` / `KV_BLOCK_END` | `X(KV_BLOCK_BEGIN, c, kvBlock()…)` | [Key/Value](#keyvalue-lines) |
| `SECTION_BEGIN` / `SECTION_END` | `X(SECTION_BEGIN, c, sect()…, heading pieces...)` | [Sections](#sections-and-indentation) |
| `INDENT_BEGIN` / `INDENT_ABS_BEGIN` / `INDENT_END` | `X(INDENT_BEGIN, c, n)` | [Sections](#sections-and-indentation) |
| `LINENO_BEGIN` / `LINENO_END` | `X(LINENO_BEGIN, c, width)` | [Sections](#sections-and-indentation) |
| `IF_BEGIN` / `ELSE_IF` / `ELSE` / `IF_END` | `X(IF_BEGIN, c)`, `X(ELSE_IF, c)` | [Control flow](#control-flow) |
| `REPEAT_BEGIN` / `REPEAT_WHERE` / `REPEAT_EMPTY` / `REPEAT_END` | `X(REPEAT_BEGIN, c, var, range)`, `X(REPEAT_WHERE, c)` | [Control flow](#control-flow) |
| `LIST` | `X(LIST, c, var, range, pieces...)` | [Control flow](#control-flow) |
| `CALL` | `X(CALL, c, statement)` | [Control flow](#control-flow) |
| `TABLE_BEGIN` / `TABLE_EMPTY` / `TABLE_END` | `X(TABLE_BEGIN, c, table()…)` | [Tables](#tables) |
| `TGROUP_BEGIN` / `TGROUP_END` | `X(TGROUP_BEGIN, c, "label"[, Align])` | [Tables](#tables) |
| `COL` | `X(COL, c, "Header", col()…)` | [Tables](#tables) |
| `THEAD_RAW` | `X(THEAD_RAW, c, pieces...)` | [Tables](#tables) |
| `ROWS_BEGIN` / `ROWS_END` | `X(ROWS_BEGIN, c, var, range)` | [Tables](#tables) |
| `ROW_BEGIN` / `ROW_END` | `X(ROW_BEGIN, c)` | [Tables](#tables) |
| `CELL` / `CELL_EMPTY` | `X(CELL, c, pieces...)`, `X(CELL_EMPTY, c)` | [Tables](#tables) |
| `ROW_PREFIX` / `ROW_SUFFIX` | `X(ROW_PREFIX, c, pieces...)` | [Tables](#tables) |
| `ROW_DETAIL` | `X(ROW_DETAIL, c, indent, pieces...)` | [Tables](#tables) |
| `LEGEND_BEGIN` / `LEGEND_ENTRY` / `LEGEND_BREAK` / `LEGEND_END` | `X(LEGEND_BEGIN, c, "Heading", legend()…)`, `X(LEGEND_ENTRY, c, "code", pieces...)` | [Legends](#legends) |
| `FRAGMENT` | `X(FRAGMENT, c, OtherShow, args...)` | [Composition](#composition) |
| `EXT` | `X(EXT, json, c, "key", pieces...)` — a JSON-only field; nothing in text | [JSON](#json-output) |

The condition on a `*_BEGIN` gates the **whole block**: when it is false,
nothing up to the matching `*_END` renders.

Every `*_BEGIN` opens a typed scope, so a mismatched or misnested `*_END`,
`ELSE` or `*_EMPTY` is a **compile** error.

### Macro commas

The preprocessor splits arguments on top-level commas. Commas inside `(...)` are
safe, so function calls and lambdas passed *to* a helper are fine:

```cpp
X(KV, _, "Features", " = ", join(r.features, ", ", [](const Feature& f) { return f.name; }))
```

Commas inside `<...>` or a bare `{...}` at the top level of an argument are not
— wrap the expression in parentheses.

---

## Conditions

`COND` decides whether the entry renders. It is one of:

| Form | Meaning |
|---|---|
| `_` | always |
| `DETAIL` | that label is set |
| `!BRIEF` | that label is not set |
| `DETAIL && !BRIEF` | both |
| `DETAIL \|\| WIDE` | either |
| `when(expr)` | any runtime `bool` |
| a bare `bool` expression | the same as `when()`, e.g. `rt.code != 'C' && rt.code != 'L'` |
| `BRIEF \|\| when(n.up)` | labels and runtime values mix freely |

Inside the entry list, these resolve unqualified:

- the label constants `DEFINE_SHOW` declares;
- the `render()` parameters;
- everything in `action::show::Dsl` (the struct every show inherits from):
  `_`, `when`, `exists`, `nonEmpty`, and all the [value helpers](#value-helpers);
- `isOn(LABEL)`, which returns the label test as a plain `bool` for use inside
  a value, e.g. `sel(isOn(DETAIL), "detail", "normal")`.

Anything else needs qualifying. Because the struct sits in `namespace action`,
`show::` is enough for the builder's own enums: `show::Align::CENTER`,
`show::Case::UPPER`, `show::DurationStyle::UPTIME`. Colours are
`cli::Color::RED`.

Two helpers read collections:

```cpp
X(LINE, nonEmpty(r.alarms), "Alarms:")
X(ELSE_IF, exists(r.neighbors, [](const Neighbor& n) { return n.state != NbrState::FULL; }))
```

A condition that names another command's label is a compile error.

---

## Labels

A label is a switch for one rendering — `show ip ospf neighbor detail` sets
`DETAIL`. `DEFINE_SHOW` declares the enum from the label list:

```cpp
#define SHOW_NBR_LABELS(X) X(DETAIL) X(BRIEF)
```

That produces:

- `action::ShowNbrLabel { DETAIL, BRIEF, COUNT }`;
- `ShowNbr::Labels`, which is `types::EnumBitMap<ShowNbrLabel>`;
- one constant per label inside `ShowNbr`, which is what makes `DETAIL` usable
  in a condition.

Building a label set in code:

```cpp
auto none = action::ShowNbr::Labels{};
auto some = action::ShowNbr::labels(action::ShowNbrLabel::DETAIL, action::ShowNbrLabel::BRIEF);

action::ShowNbr::Labels l;
l.set(action::ShowNbrLabel::DETAIL);
```

A command can declare at most 64 labels.

---

## Pieces

Anything named as a value in a `LINE`, `PROSE`, `KV`, `CELL`, `LIST`, heading or
legend entry is a *piece*. These spell themselves:

| Type | Renders as |
|---|---|
| `const char*`, `std::string_view`, `std::string`, anything convertible to `string_view` | the text |
| `char` | the character |
| any other integer (`uint8_t` included) | decimal |
| `float`, `double` | shortest round-trip form (`0.75`) — use `fixed()` to control digits |
| `types::IPv4Address`, `IPv6Address`, `IPAddress` | `10.255.0.1`, `2001:db8:12::1` |
| `types::IPv4Prefix`, `IPv6Prefix`, `IPPrefix` | `192.0.2.0/24` |
| `types::Mac` | `0050.569a.1b2c` |
| `interface::InterfaceKey` | `GigabitEthernet 1` |
| `std::optional<T>` | the value, or **nothing at all** |
| a type with an ADL `void showFormat(std::string&, const T&)` | whatever that appends |

A piece is formatted while the entry runs, so temporaries are fine:

```cpp
X(KV, _, "Network", ": ", route.prefix())     // returns by value -- fine
X(LINE, _, addr.toString())                   // also fine
```

Two types are deliberately rejected at compile time:

- **`bool`**: pick a spelling — `yesNo(b)`, `upDown(b)`, `enabled(b)`,
  `setNotSet(b)`, or `boolStr(b, "on", "off")`.
- **an enum with no `showFormat`**: its member name is a C++ identifier, not
  the keyword the grammar matched. Pass the text you want, or give it a
  `showFormat` in its own namespace:

```cpp
namespace demo
{
enum class NbrState : uint8_t { FULL, TWO_WAY, INIT, DOWN };

void showFormat(std::string& out, NbrState state)
{
    switch (state)
    {
        case NbrState::FULL: out.append("FULL"); return;
        case NbrState::TWO_WAY: out.append("2WAY"); return;
        case NbrState::INIT: out.append("INIT"); return;
        case NbrState::DOWN: out.append("DOWN"); return;
    }
}
}

X(CELL, _, n.state, "/", orElse(n.role, "-"))     // FULL/DR, 2WAY/-
```

---

## Value Helpers

All are members of `action::show::Dsl`, so they resolve unqualified inside an
entry list.

### Numbers

| Helper | Example | Output |
|---|---|---|
| `hex(v)`, `hex(v, digits)` | `hex(0x2102, 4)` | `0x2102` |
| `hex(v, digits, show::Case::UPPER)` | `hex(255, 4, show::Case::UPPER)` | `0x00FF` |
| `hexBare(v, digits[, case])` | `hexBare(0x2bad1dea, 8, show::Case::UPPER)` | `2BAD1DEA` |
| `zpad(v, width)` | `zpad(7314, 10)` | `0000007314` |
| `fixed(v, precision)` | `fixed(1843.7265, 2)` | `1843.73` |
| `pct(v)`, `pct(v, precision)` | `pct(7.0)`, `pct(12.5, 1)` | `7%`, `12.5%` — `v` is already a percentage |
| `asn(v)` / `asn(v, true)` | `asn(4200000123, true)` | `4200000123` / `64086.60027` (asdot, only above 65535) |

### Durations

Each takes integer seconds or any `std::chrono::duration`, and formats through
`utils::time`, so a duration reads the same here as anywhere else in the router.

| Helper | at 3661 s | at 274869 s |
|---|---|---|
| `hms(s)` | `01:01:01` | `76:21:09` |
| `hmsShort(s)` | `1:01:01` | `76:21:09` |
| `uptime(s)` | `01:01:01` | `3d04h` |
| `longUptime(s)` | `1 hour, 1 minute` | `3 days, 4 hours, 21 minutes` |

- `uptime()` is the adaptive router form: `hh:mm:ss` under a day, then `3d04h`,
  `3w4d`, `1y2w`.
- `longUptime()` never prints seconds, and drops leading zero units.
  `longUptime(s)` keeps interior zero units (`3 weeks, 4 days, 0 hours, 17
  minutes`); `longUptime(s, false)` drops them too (`3 weeks, 4 days, 17
  minutes`).
- `hmsShort()` is `hms()` without a leading zero on the hour.
- `duration(s, style)` is the call underneath, taking an
  `show::DurationStyle`: `HMS`, `HMS_SHORT`, `UPTIME`, `LONG`, `LONG_SPARSE`.

### Booleans

| Helper | true / false |
|---|---|
| `yesNo(b)` | `YES` / `NO` |
| `upDown(b)` | `up` / `down` |
| `enabled(b)` | `enabled` / `disabled` |
| `setNotSet(b)` | `set` / `not set` |
| `boolStr(b, "t", "f")` | your own pair |

### Combining pieces

| Helper | Effect |
|---|---|
| `cat(a, b, …)` | concatenates; useful where one argument is expected, e.g. a `sel()` branch |
| `group(sep, a, b, …)` | joins the given pieces with `sep`, dropping any that render empty |
| `join(range, sep)` | joins a collection's elements, dropping any that render empty |
| `join(range, sep, fn)` | the same, mapping each element through `fn` first; `fn` may return any piece, including `cat(...)` or `color(...)` |
| `joinWrap(range, sep, n[, fn])` | `n` elements per line |
| `lines(range[, fn])` | one element per line |
| `iff(cond, pieces…)` | the pieces only if `cond` holds; `cond` is any [condition](#conditions) |
| `sel(cond, a, b)` | `a` if `cond` holds, else `b` |
| `ifHas(optional, pieces…)` | the pieces only if the optional is engaged |
| `orElse(optional, fallback)` | the value, or the fallback piece |

From the demo:

```cpp
X(KV, _, "Flags", ":", group(" | ", iff(r.ipv6Enabled, "ipv6"), iff(r.mplsEnabled, "mpls"),
    iff(r.natEnabled, "nat")))
X(KV, _, "Features", " = ", join(r.features, ", ", [](const Feature& f) {
    return sel(f.on, color(cli::Color::GREEN, f.name), color(cli::Color::BRIGHT_BLACK, f.name, "(off)"));
}))
X(LINE, !BRIEF, "Gateway of last resort is ", orElse(r.gateway, "not set"),
    ifHas(r.gateway, " to network 0.0.0.0"))
```

```
Flags:                ipv6 | nat
Features             = ospf, bgp, eigrp(off), rip(off), nat, mpls(off)
Gateway of last resort is 203.0.113.1 to network 0.0.0.0
```

### Layout within a line

| Helper | Effect |
|---|---|
| `pad(w, pieces…)` | left-aligned in `w` columns |
| `rjust(w, …)`, `center(w, …)` | the other alignments |
| `quoted(…)`, `paren(…)`, `bracket(…)` | wraps in `"…"`, `(…)`, `[…]` |
| `toCol(n)` | pads out to column `n` of the line's own text (the indent is not counted) |
| `hang` | marks where continuation lines of this `LINE`/`PROSE` start |
| `upper(…)` | upper-cases what the pieces render |
| `color(…)`, `bold(…)` | see [Colour](#colour) |

```cpp
X(LINE, _, pad(12, "Slot"), rjust(8, "Temp"), toCol(24), center(10, "Status"))
X(LIST, _, m, r.modules, pad(12, m.slot), rjust(8, fixed(m.temp, 1)), toCol(24), center(10, m.status))
```

```
Slot            Temp      Status
slot 0          38.2        ok
psu B            0.0      absent
```

---

## Lines and Blocks

```cpp
X(LINE, _, "Router ID ", r.routerId, ", local AS ", asn(r.localAs),
    sel(r.localAs > 65535, cat(" (asdot ", asn(r.localAs, true), ")"), ""))
```

```
Router ID 10.255.0.1, local AS 4200000123 (asdot 64086.60027)
```

A `'\n'` produced inside a `LINE` (from `lines()`, `joinWrap()`, or the text
itself) starts a new output line at the current indent, or under `hang` if one
was placed:

```cpp
X(LINE, DETAIL, "Communities: ", hang, joinWrap(r.communities, "  ", 3, [](uint32_t c) {
    return cat(c >> 16, ':', c & 0xFFFF);
}))
```

```
Communities: 65000:100  65000:200  65000:666
             64512:1  64512:2  64512:3
             4242:4242  65535:65281  65535:65282
```

`PROSE` word-wraps to the width from `Options`, hanging continuation lines the
same way:

```cpp
X(PROSE, !BRIEF, bold("Note: "), hang, "this report is a demonstration of the show builder. PROSE paragraphs ",
    "are word-wrapped to the terminal width, and every continuation line hangs under the column marked by ",
    "hang, which here is just after the word Note.")
```

At width 60:

```
Note: this report is a demonstration of the show builder.
      PROSE paragraphs are word-wrapped to the terminal
      width, and every continuation line hangs under the
      column marked by hang, which here is just after the
      word Note.
```

`SEPARATOR` repeats a pattern to a width: a number, `termWidth` (the `Options`
width minus the current indent), or `tableWidth` (the width of the last table
rendered):

```cpp
X(SEPARATOR, _, "-", 48)
X(SEPARATOR, _, "=-", termWidth)
X(SEPARATOR, _, "=", tableWidth)
```

`BLANK` emits one empty line.

`RAW` writes text verbatim at column 0 and `RAW_INDENTED` at the current
indent. A multi-line string becomes one line per `'\n'`. Raw text is never
wrapped, and its trailing spaces are kept.

Every line is right-trimmed except raw ones.

---

## Sections and Indentation

```cpp
X(SECTION_BEGIN, !BRIEF, sect().blankBefore(), color(cli::Color::CYAN, "System resources"))
    ...
X(SECTION_END)
```

The heading pieces are written at the enclosing indent, and the body is
indented by `sect().indent(n)` (default 2). The heading is optional:
`X(SECTION_BEGIN, _, sect())` just indents.

`sect()` options:

| Method | Effect |
|---|---|
| `.indent(n)` | body indent, default 2 |
| `.blankBefore()`, `.blankAfter()` | an empty line before the heading / after the body |
| `.onEmptyKeep()` | (default) an empty body still prints its heading |
| `.onEmptyDrop()` | an empty body removes the whole section, heading and blank lines included |
| `.onEmpty("msg")` | an empty body prints `msg`, indented like the body |
| `.key("name")` | in JSON, the section becomes an object under `"name"`; ignored by the text render |

```cpp
X(SECTION_BEGIN, _, sect().onEmptyDrop().blankBefore(), "Pending reloads:")
    X(LIST, _, reload, r.pendingReloads, "reload at ", reload)
X(SECTION_END)
X(SECTION_BEGIN, !BRIEF, sect().onEmpty("(no static routes configured)").blankBefore(), "Static routes:")
    X(LIST, _, st, r.staticRoutes, st)
X(SECTION_END)
```

With both lists empty, the first section vanishes and the second prints:

```

Static routes:
  (no static routes configured)
```

Indentation without a heading:

```cpp
X(INDENT_BEGIN, _, 4)        // relative to the current indent
X(INDENT_ABS_BEGIN, _, 2)    // absolute column
X(INDENT_END)                // either one closes with INDENT_END
```

`LINENO_BEGIN(width)` numbers every line emitted inside it, right-aligned in
`width` columns and placed before the indent. Width `0` turns numbering off
for the region. Since a false condition would also skip everything inside, make
numbering optional through the width, not the condition:

```cpp
X(LINENO_BEGIN, _, isOn(NUMBERED) ? 3 : 0)
    X(RAW_INDENTED, _, r.configExcerpt)
X(LINENO_END)
```

```
  1   hostname edge-rtr-01
  2   router ospf 1
  3    router-id 10.255.0.1
```

`LINENO_BEGIN` may not sit inside a `KV_BLOCK`.

---

## Key/Value Lines

```cpp
X(KV, _, "Internet address", ": ", orElse(i.ipv4, "unassigned"))
```

`X(KV, c, key, sep, pieces...)`. Outside a `KV_BLOCK` it prints
`key` + `sep` + value.

- **Empty value:** the key and the trimmed separator print alone. That gives
  `Location:` or `IPv6 addresses:`, which is how a heading-only row is spelled.
- **Multi-line value:** continuation lines align under the value column
  (`hang` has no effect in a `KV`):

```
  IPv6 addresses   : 2001:db8:12::1
                     fe80::1
```

`KV_BLOCK_BEGIN`/`KV_BLOCK_END` collects the `KV`s inside it and aligns their
values into one column. Only the `KV`s that actually rendered, with non-empty
values, are measured. A `LINE` inside a block is kept in order but takes no part
in the alignment.

`kvBlock()` options:

| Method | Effect |
|---|---|
| (default) | key padded to the widest key at the same indent, + `gap` (1), then the separator: `Hardware         : …` |
| `.gap(n)` | spaces between the widest key and the separator |
| `.keyWidth(n)` | minimum key column width |
| `.valueCol(n)` | fixed value column instead of the widest key |
| `.sepFirst()` | separator straight after the key, then padding: `CPU 5s/1m/5m:         12.5% …` |

```cpp
X(KV_BLOCK_BEGIN, _, kvBlock().sepFirst().valueCol(22))
    X(KV, _, "CPU 5s/1m/5m", ":", pct(r.cpu5s, 1), " / ", pct(r.cpu1m, 1), " / ", pct(r.cpu5m))
    X(KV, _, "Location", ":", r.location)
    X(LINE, DETAIL, "(sampled every ", r.sampleSecs, "s)")
    X(KV, _, "Load average", ":", r.loadAvg)
X(KV_BLOCK_END)
```

```
CPU 5s/1m/5m:         12.5% / 9.2% / 7%
Location:
(sampled every 5s)
Load average:         0.75
```

---

## Control Flow

### IF / ELSE_IF / ELSE

```cpp
X(IF_BEGIN, BRIEF)
    X(LINE, _, "(brief: ", r.interfaces.size(), " interfaces)")
X(ELSE_IF, DETAIL && WIDE)
    X(LINE, _, "(detail + wide: everything is shown)")
X(ELSE_IF, exists(r.neighbors, [](const Neighbor& n) { return n.state != NbrState::FULL; }))
    X(LINE, _, "warning: some OSPF adjacencies are not FULL")
X(ELSE)
    X(LINE, _, "all OSPF adjacencies are FULL")
X(IF_END)
```

An `IF` may also sit inside a table row to choose between cells.

### REPEAT

```cpp
X(REPEAT_BEGIN, _, ifc, r.interfaces)
    X(REPEAT_WHERE, DETAIL || when(ifc.adminUp))   // optional filter, must come first
    X(BLANK, !ifcFirst)
    X(FRAGMENT, _, ShowDemoInterface, ifc)
X(REPEAT_EMPTY)                                    // optional
    X(LINE, _, "no interfaces")
X(REPEAT_END)
```

- `var` is bound to each element. `varIdx` is its position in the collection,
  `varFirst` is true for the first element that **passed** `REPEAT_WHERE`, and
  `varLast` is true for the last element of the collection.
- The `REPEAT_BEGIN` condition is tested once, before the loop, so it cannot
  name `var`. Filter per element with `REPEAT_WHERE`, which must be the first
  entry inside.
- The `REPEAT_EMPTY` branch renders when no element passed the filter.

### LIST

The one-line form: one `LINE` per element, no filter.

```cpp
X(LIST, _, m, r.modules, pad(12, m.slot), rjust(8, fixed(m.temp, 1)))
```

### CALL

`X(CALL, c, statement)` runs any statement, with `shOut` bound to the
`action::show::Builder`:

```cpp
X(CALL, DETAIL, shOut.blank(2))
```

It is an escape hatch, so reach for it last. Inside a table or legend, `shOut`
is deliberately shadowed and unusable.

---

## Tables

```cpp
X(TABLE_BEGIN, _, table().sepDash().prefix(2).headerOverPrefix())
    X(TGROUP_BEGIN, _, "Neighbor", show::Align::CENTER)
        X(COL, _, "Router ID", col().min(12).hbottom())
        X(COL, _, "Pri", col().right().hbottom())
    X(TGROUP_END)
    X(COL, _, "State", col().hbottom())
    X(COL, _, "Dead\nTime", col().right())
    X(TGROUP_BEGIN, DETAIL, "Adjacency", show::Align::CENTER)
        X(COL, _, "Up", col().right().hbottom())
        X(COL, _, "Retx", col().right().w(5).hbottom())
    X(TGROUP_END)
    X(COL, _, "Address", col().hbottom())
    X(COL, _, "Interface", col().ellipsis().max(14).hbottom())
    X(ROWS_BEGIN, !BRIEF || when(n.state == NbrState::FULL), n, r.neighbors)
        X(ROW_PREFIX, _, sel(n.isDr, color(cli::Color::YELLOW, '*'), ' '))
        X(CELL, _, n.routerId)
        X(CELL, _, n.priority)
        X(CELL, _, color(stateColor(n.state), n.state, "/", orElse(n.role, "-")))
        X(CELL, _, hmsShort(n.deadIn))
        X(CELL, _, uptime(n.uptime))
        X(IF_BEGIN, when(n.retransmits > 0))
            X(CELL, _, n.retransmits)
        X(ELSE)
            X(CELL_EMPTY, _)
        X(IF_END)
        X(CELL, _, n.address)
        X(CELL, _, n.iface)
        X(ROW_SUFFIX, DETAIL && when(nLast), "<- newest")
        X(ROW_DETAIL, DETAIL, 4, "#", nIdx, ": DR ", orElse(n.dr, "none"), ", options ", hex(n.options, 2))
    X(ROWS_END)
X(TABLE_EMPTY)
    X(LINE, _, "  no OSPF neighbors")
X(TABLE_END)
```

With `DETAIL`:

```
     Neighbor                         Adjacency
                               Dead
Router ID      Pri State       Time       Up  Retx Address   Interface
-------------- --- -------- ------- -------- ----- --------- --------------
* 10.255.0.2     1 FULL/DR  0:00:34    3d02h       10.0.12.2 GigabitEthe...
    #0: DR 10.0.12.2, options 0x42
  10.255.0.3     0 2WAY/-   0:00:31 01:00:05     2 10.0.12.3 GigabitEthe...
    #1: DR 10.0.12.2, options 0x02
  10.255.0.4   128 INIT/BDR 0:00:09 00:00:12    17 10.0.13.2 GigabitEthe... <- newest
    #2: DR none, options 0x52
```

Without `DETAIL`, the `Adjacency` group's columns are hidden, the rest re-flow,
and the detail lines and suffix are gone.

### Columns and cells

- The Nth `CELL` (or `CELL_EMPTY`) in a row fills the Nth `COL` declared.
  **Every row must emit its cells in column order, one per column** — including
  hidden columns, and including cells whose condition is false.
- A false condition on a `COL` hides the column. The cells still have to be
  emitted for it, and they are dropped, and the remaining columns re-flow.
- A false condition on a `CELL` leaves that cell blank, keeping the slot.
- `CELL_EMPTY` is an explicitly blank cell.
- A header with `'\n'` is a multi-line header (`"Dead\nTime"`). `.hbottom()`
  aligns a shorter header with the bottom line instead of the top.

### Rows

| Entry | Effect |
|---|---|
| `X(ROWS_BEGIN, c, var, range)` … `X(ROWS_END)` | one row per element; `c` is tested **per element** and may name `var`; `varIdx`, `varFirst`, `varLast` are available |
| `X(ROW_BEGIN, c)` … `X(ROW_END)` | one row, e.g. a totals line after the `ROWS` |
| `X(ROW_PREFIX, c, pieces...)` | text before the first cell, in the `table().prefix(n)` column |
| `X(ROW_SUFFIX, c, pieces...)` | text after the last cell, `table().suffixGap(n)` spaces out, not measured |
| `X(ROW_DETAIL, c, indent, pieces...)` | a full-width line under the row, `indent` columns in; repeatable |

### Headers

| Entry | Effect |
|---|---|
| `X(TGROUP_BEGIN, c, "label"[, show::Align])` … `X(TGROUP_END)` | a label spanning the columns declared inside it. Groups may nest, giving one header row per depth. A false condition hides the group and every column in it |
| `X(THEAD_RAW, c, pieces...)` | a literal line above the generated header; it prints even with `.noHeader()` |

### Empty tables

`TABLE_EMPTY` renders when no row did. The header is still written unless
`table().headerWhenEmpty(false)`:

```cpp
X(TABLE_BEGIN, _, table().headerWhenEmpty(false))
    X(COL, _, "System Id", col())
    X(ROWS_BEGIN, _, adj, r.isisAdjacencies)
        X(CELL, _, adj)
    X(ROWS_END)
X(TABLE_EMPTY)
    X(LINE, _, "IS-IS is not running")
X(TABLE_END)
```

Only table entries (plus `IF`) may sit between `TABLE_BEGIN` and
`TABLE_EMPTY`/`TABLE_END`. Anything else is a compile error naming the rule.

### `col()` options

| Group | Methods |
|---|---|
| Cell alignment | `.left()` (default), `.right()`, `.center()` |
| Header alignment | `.hleft()`, `.hright()`, `.hcenter()` (default: follow the cell), `.hbottom()` |
| Width | `.w(n)` fixed, `.min(n)`, `.max(n)` |
| Spacing | `.gap(n)` after this column, `.cont(n)` indent of wrapped continuation lines |
| Overflow past the width | `.spill()` (default: never cut), `.wrap()`, `.truncate()`, `.ellipsis()` |
| Other | `.headerCounts(false)` header not counted in the width; `.key("name")` the JSON field name |

### `table()` options

| Method | Effect |
|---|---|
| `.gap(n)` | spaces between columns, default 1 |
| `.prefix(n)` | width of the `ROW_PREFIX` column |
| `.headerOverPrefix()` | the first header starts in the prefix column |
| `.noHeader()` | no generated header (raw header lines still print) |
| `.headerWhenEmpty(bool)` | header on an empty table, default `true` |
| `.sepDash(fill = '-')` | a rule under the header, gaps left blank: `---- ----` |
| `.sepPlus(fill = '-', joint = "+")` | a rule with joints: `====+====` |
| `.sepCustom(fill, joint, gapFill)` | any rule |
| `.fit(bool)` | shrink `wrap`/`truncate`/`ellipsis` columns to fit `Options.width`; **on by default**. `spill` and fixed-width columns never shrink |
| `.suffixGap(n)` | spaces before `ROW_SUFFIX`, default 1 |
| `.key("name")` | the JSON array key (default `"table"`) |

---

## Legends

```cpp
X(LEGEND_BEGIN, !BRIEF, "Codes: ", legend().inlined().trailingJoiner())
    X(LEGEND_ENTRY, _, "L", "local")
    X(LEGEND_ENTRY, _, "C", "connected")
    X(LEGEND_ENTRY, _, "S", "static")
    X(LEGEND_ENTRY, _, "R", "RIP")
    X(LEGEND_ENTRY, _, "B", "BGP")
    X(LEGEND_BREAK, _)
    X(LEGEND_ENTRY, _, "O", "OSPF")
    X(LEGEND_ENTRY, _, "IA", "OSPF inter area")
    X(LEGEND_ENTRY, DETAIL, "N1", "OSPF NSSA external type 1")
    X(LEGEND_ENTRY, _, "*", color(cli::Color::YELLOW, "candidate default"))
X(LEGEND_END)
```

```
Codes: L - local, C - connected, S - static, R - RIP, B - BGP,
       O - OSPF, IA - OSPF inter area, N1 - OSPF NSSA external type 1,
       * - candidate default
```

A legend is **vertical by default**: one entry per line, each continuation
indented to the end of the heading.

```cpp
X(LEGEND_BEGIN, DETAIL, "Neighbor flags:",
    legend().vertical().headingAlone().wrapCode("[", "]").alignCodes().sep(" = ").cont(4))
```

```
Neighbor flags:
    [*]    = designated router (row prefix)
    [Retx] = retransmission queue length, blank when zero
```

`legend()` options:

| Method | Effect |
|---|---|
| `.inlined(joiner = ", ")` | entries on one line, wrapped at the width |
| `.vertical()` | one per line (default) |
| `.perLine(n)` | at most `n` entries per line (inlined only) |
| `.sep(s)` | between code and description, default `" - "` |
| `.wrapCode(open, close)` | `[*]` |
| `.alignCodes()` | pad codes to the widest |
| `.cont(n)` | continuation indent (default: the heading's width, or 2 with `headingAlone`) |
| `.headingAlone()` | heading on its own line |
| `.trailingJoiner()` | end a wrapped inline line with the joiner (`B - BGP,`) |
| `.keepHeadingIfEmpty()` | print the heading even when no entry rendered |

`LEGEND_BREAK` forces the next entry onto a new line. Only `LEGEND_ENTRY` and
`LEGEND_BREAK` may sit inside a legend.

---

## Composition

`FRAGMENT` renders another show inline, at the current indent:

```cpp
X(FRAGMENT, _, ShowDemoInterface, ifc)
```

The arguments after the type are passed to its `render` parameters. The
fragment must be declared earlier in the file.

The two commands have unrelated label enums, so labels carry across **by
name**. If the outer command has `DETAIL` set and the fragment also declares
`DETAIL`, the fragment sees it set. Labels the fragment does not declare are
dropped. A `DEFINE_SHOW_PLAIN` fragment receives no labels.

The consequence worth knowing: **renaming a label silently changes what a
`FRAGMENT` inherits.** Two labels that should travel together must be spelled
the same in both commands.

Labels and arguments carry into the fragment's JSON the same way: its fields land
in the current JSON object.

---

## Output

```cpp
struct Line
{
    std::string text;              // plain text: what `| include` would match
    uint32_t record = 0;           // lines with equal record are one logical record
    bool raw = false;              // from RAW / RAW_INDENTED
    std::vector<StyleRun> styles;  // colour over byte ranges of text

    std::vector<Segment> segments() const;
};

struct Output
{
    std::vector<Line> lines;

    std::string str() const;                 // plain text, '\n' after every line
    std::vector<Segment> segments() const;   // styled runs, with a "\n" segment per line
};
```

`record` groups the lines that one logical entry produced: a wrapped table row
with its detail lines, a wrapped `PROSE` paragraph, a multi-line `KV`, a
legend. A pager or a `| include` filter uses it so as not to split an entry.

`Options.width` is read by `PROSE` wrapping, inline legend wrapping,
`SEPARATOR` with `termWidth`, and table fitting. Width `0` means unlimited.

---

## Colour

Declaring colour in a command:

```cpp
X(LINE, _, "plain ", bold("BOLD"), " ", color(cli::Color::RED, "RED"))
X(LINE, _, color(cli::Style{.color = cli::Color::WHITE, .fg = cli::Color::RED,
                            .modifiers = cli::Modifier::UNDERLINE}, "alarm"))
```

- `color(cli::Color, pieces…)` sets the text colour.
- `color(cli::Style, pieces…)` sets a full style. In `cli::Style`, `.color` is
  the text colour, `.fg` is the **background**, and `.modifiers` holds bold,
  underline and the like.
- `bold(pieces…)` adds `Modifier::BOLD`.
- An inner `color()` wins over the region it sits in.

The builder never writes escape codes. `Line::segments()` hands back runs of
constant style:

```cpp
struct Segment
{
    std::string_view text;   // points into the Line's own text
    cli::Style style;
};
```

Adjacent runs with the same style are merged, and a line with no colour is one
segment with a default `Style`. `ConsoleController::print(text, style)` turns a
segment into ANSI codes (see [Rendering and Printing](#rendering-and-printing)).
A caller that does not care about colour ignores the segments and uses `str()`.

---

## JSON Output

Every show also gets a JSON renderer, generated from the same entry list:

```cpp
static utils::json::JsonNode renderJson(const Labels& labels, Args&&... args);
```

```cpp
const utils::json::JsonNode node = action::ShowDemo::renderJson(
    action::ShowDemo::labels(action::ShowDemoLabel::DETAIL), router, "json");
ctx.terminal.controller.print(node.dump(2));     // utils::json writer; dump() is one line
```

Conditions, labels, loops and fragments behave exactly as in the text render.
What differs is what each entry contributes. Text layout is dropped, and the
data is kept with a structure.

### What each entry becomes

| Entry | JSON |
|---|---|
| `KV` | a field in the current object; the key is the KV key through [key naming](#key-naming) |
| `EXT(json, c, "key", pieces...)` | a field with exactly that key — JSON-only, renders nothing in text |
| `SECTION` with `sect().key("name")` | a nested object under `"name"` |
| `SECTION` without a key | transparent: its fields land in the enclosing object |
| `TABLE` | an array of row objects, under `table().key("name")`, or `"table"` |
| `COL` | the field name for its cells: `col().key("name")`, or the header through key naming, or `"col-N"` for an empty header |
| `CELL` | a field in the row object; hidden columns and false `CELL` conditions are left out |
| `CELL_EMPTY` | `null` |
| `ROW_BEGIN`…`ROW_END` | one more row object (e.g. a totals row) |
| `REPEAT` | an array under the loop variable's name; one object per element that passed `REPEAT_WHERE`; elements that produced no fields are left out |
| `LIST` | an array of values under the loop variable's name |
| `FRAGMENT` | the fragment's fields, in the current object |
| `IF`, `INDENT`, `KV_BLOCK`, `LINENO` | transparent |
| `LINE`, `PROSE`, `BLANK`, `SEPARATOR`, `RAW*`, `LEGEND*`, `THEAD_RAW`, `TGROUP`, `ROW_PREFIX`/`SUFFIX`/`DETAIL`, `CALL` | nothing |

`LINE`s are presentation, so data that only appears in a `LINE` needs an `EXT`
next to it:

```cpp
X(LINE, _, bold(i.key), " is ", upDown(i.adminUp), ", line protocol is ", upDown(i.lineUp))
X(EXT, json, _, "name", i.key)
X(EXT, json, _, "admin-up", upDown(i.adminUp))
X(EXT, json, _, "line-up", upDown(i.lineUp))
```

When two fields in the same object have the same key, the later one wins. Two
tables or sections with the same key get `-2`, `-3`, … appended to the later
ones' keys.

### Values

A value that is a **single piece** keeps its type:

| Piece | JSON |
|---|---|
| any integer, `float`, `double` | number |
| `hex()`, `hexBare()`, `zpad()`, `asn()` | the number (`asn(x, true)` is still the plain number) |
| `fixed(v, p)`, `pct(v, p)` | `v` rounded to `p` decimals (`pct(12.5, 1)` → `12.5`) |
| `hms()`, `hmsShort()`, `uptime()`, `longUptime()`, `duration()` | seconds |
| `yesNo()`, `upDown()`, `enabled()`, `setNotSet()`, `boolStr()` | `true` / `false` |
| `std::optional<T>` | the value, or `null` |
| `orElse(opt, fallback)` | the value, or `null` — the fallback is text-only |
| `sel(c, a, b)`, `iff(c, x)` | the chosen branch's value; a false `iff` is `null` |
| `join()`, `joinWrap()`, `lines()` | an array of the elements' values, empties dropped |
| `color()`, `bold()`, `pad()`, `rjust()`, `center()`, `cat()` around one piece | that piece's value |
| text, router types, `showFormat` types, anything else | a string, trimmed |

A value made of **several pieces** is the rendered text as one string, trimmed:
`X(KV, _, "MTU", ": ", i.mtu, " bytes")` gives `"mtu": "1500 bytes"`. To get a
number as well, add an `EXT` with the bare value.

Because `sel()` follows the branch actually taken, a field can change type
between rows (`sel(up, upDown(lineUp), "admin down")` is a bool or a string).
Keep both branches the same kind when consumers care.

### Key naming

`KV` keys, column headers and loop variable names go through `jsonName()`.
Letters are lower-cased, a camelCase boundary becomes a dash, any run of other
characters becomes one dash, and leading and trailing dashes are dropped:

| Source | Key |
|---|---|
| `"Internet address"` | `internet-address` |
| `"CPU 5s/1m/5m"` | `cpu-5s-1m-5m` |
| `"Dead\nTime"` | `dead-time` |
| `"IP-Address"`, `"OK?"` | `ip-address`, `ok` |
| loop variable `staticRoute` | `static-route` |

`.key("name")` and `EXT` keys are used as written.

### Example

From the demo, rendered with `DETAIL` and `WIDE` (abridged):

```json
{
  "hostname": "edge-rtr-01",
  "uptime": 2161025,
  "local-as": 4200000123,
  "system": {
    "cpu-5s-1m-5m": "12.5% / 9.2% / 7%",
    "location": null,
    "ip-routing": true,
    "communities": ["65000:100", "65000:200", "65000:666"]
  },
  "neighbors": [
    {
      "router-id": "10.255.0.2",
      "pri": 1,
      "state": "FULL/DR",
      "dead-time": 34,
      "up": 266400,
      "retx": null,
      "address": "10.0.12.2",
      "interface": "GigabitEthernet 1"
    }
  ],
  "interfaces": [
    {
      "name": "GigabitEthernet 1",
      "admin-up": true,
      "ipv6-addresses": ["2001:db8:12::1", "fe80::1"],
      "utilization": 43.2
    }
  ],
  "static-route": []
}
```

`renderJson()` is generated into every show struct, like `render()`, but as an
inline member it is only compiled into the binary for commands that call it.

---

## Code Size

Every show command is expanded from macros into its own `renderInto()` and
`renderJsonInto()`, so the builder is arranged to keep what each entry adds to
those bodies small, and to share everything else between commands:

- **Labels are erased.** A command's `EnumBitMap` becomes a plain `LabelBits`
  word once, at the top of the body (`labelBits()`). The `Composer`, every
  fragment type and every condition's `holds()` work on `LabelBits`, so none of
  them is compiled again per command. The "label of another command" check still
  happens at compile time, through `belongsTo<Label>` on each condition and
  `labelsMatch<Label, Piece>()` walking each fragment's `Guard` / `Nested` types.
- **Pieces are normalised** before they reach a template (`normalize`, and
  `Stored` inside the `Dsl` helpers): string literals and `char*` become
  `const char*`, every integer becomes `int64_t` or `uint64_t`. Two entries with
  the same shape therefore share one instantiation, whatever the literal lengths
  or integer widths.
- **One out-of-line function per piece signature.** Every text entry calls
  `compose(bits, pieces...)` (marked `SHOW_ENGINE`: `noinline, cold`) and passes
  the resulting `Composition` straight to the engine (`line`, `kv`, `cell`,
  `entry`, …). Every JSON entry calls `jsonValue(bits, pieces...)` the same way,
  and the JSON text fallback reuses `compose`.
- **Only trivial helpers are inlined** (`SHOW_INLINE`): conditions, `Cursor`,
  `labelBits`, `normalize`, and the `composeFor` / `headingFor` / `jsonFor` front
  ends that run the compile-time checks. The `Dsl` helpers and spec builders stay
  real functions on purpose: inlining them was measured to grow every command's
  body.
- **No `std::tuple`, `std::apply` or `std::invoke`** in the composition path:
  `PartList` is a two-member recursive type, and projections are called directly.
  Each of those standard helpers leaves several symbols per use in a debug build.
- **Engine classes have out-of-line destructors** (`Builder`, `Table`, `Legend`,
  `JsonOut`, `JsonTable`), so the vectors they own are destroyed in one place
  rather than instantiated in every file that renders a show.

On the demo, at the project's Debug `-O0`, this took `main.cpp.o` from 556 KB of
code and 2779 `action::show` symbols to 404 KB and 1436, with identical output.

When adding to the builder: route new entry kinds through `composeFor` /
`jsonFor`, give new fragments `Guard` / `Nested` types and a non-template
`composeInto(Composer&)`, and normalise their parts through `Stored`.

---

## Adding a New Value Type

There is no type-erased fallback. A type either has a spelling or using it as a
piece is a compile error, which names both ways to add one:

**1. A router value type**, which should print the same everywhere through its
own `toString()`:

- add it to the `RouterValue` concept in `ShowValues.h`;
- add a forward declaration of it at the top of that header;
- add an explicit instantiation of `AppendValue::appendRouterValue` for it in
  `ShowValues.cpp`.

This is how the IP, prefix, MAC and interface-key types work. Their headers
stay out of every show command's include graph.

**2. An ADL `showFormat`**, for anything else, enums included, declared in the
type's own namespace:

```cpp
namespace mine
{
void showFormat(std::string& out, const Thing& t) { out.append(t.describe()); }
}
```

---

## Errors

Most mistakes are caught at compile time, with a `static_assert` that names the
fix:

| Message (starts with `show:`) | Cause |
|---|---|
| `a condition was used as an inline piece` | a condition where a value belongs — use `iff(cond, …)` or `sel(cond, a, b)` |
| `format bool explicitly` | a `bool` piece — use `yesNo()`, `upDown()`, … |
| `an enum cannot spell itself` | an enum piece with no `showFormat` |
| `no spelling for this type` | neither a router value type nor a `showFormat` |
| `COND references a label that belongs to a different command` | another command's label in a condition |
| `a COND slot must be _, a label, when(bool), …` | something that is not a condition in the `COND` position |
| `this *_END / ELSE / *_EMPTY entry does not match the innermost open *_BEGIN` | a missing or misnested `*_END` |
| `ERROR_only_table_entries_are_allowed_between_TABLE_BEGIN_and_TABLE_EMPTY_or_TABLE_END` | a non-table entry inside a table |
| `ERROR_only_LEGEND_ENTRY_and_LEGEND_BREAK_are_allowed_inside_LEGEND_BEGIN_END` | the same, for a legend |
| `a command cannot declare more than 64 labels` | too many labels |

Runtime behaviour worth knowing:

- A disengaged `std::optional` renders **nothing**, not `"none"`. Use
  `orElse(opt, "n/a")` if you want a placeholder.
- `join()` and `group()` drop elements that render empty, so a list of
  optionals collapses cleanly.
- `varFirst` in a `REPEAT` means the first element that passed `REPEAT_WHERE`,
  which differs from the first in the collection when the filter drops it.
- The condition on any `*_BEGIN` gates its whole block. For `LINENO`, use width
  `0` to switch numbering off instead.
- An empty table still writes its header unless `.headerWhenEmpty(false)`.
