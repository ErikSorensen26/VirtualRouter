# ShowBuilder3 — File Split Plan

Breaking `registry/action/ShowBuilder3.hpp` (1776 lines) and `.cpp` (1067) into
parts.

Placement is decided by **what each entity is and what it needs to compile**,
verified against the file — not by where it currently sits. Every dependency
claim below was checked by grepping the relevant line range; the counts are
quoted where they settled a question.

Line numbers refer to the current `ShowBuilder3.hpp` / `ShowBuilder3.cpp`, which
are already ordered in these groups, so each file is one contiguous range.

---

## Dependency Order

```
ShowText ─────┬──────────────── ShowSpecs ──┐
              │                             ├── ShowEngine ──┐
ShowCond ── ShowValues ── ShowCompose ──┐   │                │
              │                         ├── ShowDsl ─────────┼── ShowMacros
ShowLabels ───┴─────────────────────────┘                    │
                                                             │
                                                   ShowBuilder3.hpp
```

Three leaves (`ShowText`, `ShowCond`, `ShowLabels`), three that build on them,
and two that tie it together. The key split is down the middle: **`ShowEngine`
never sees a condition, a label or a fragment**, and **`ShowCompose` never sees
the engine**. They meet only in the macros.

---

## Existing Files With These Names

The directory already holds an abandoned split of the *old* design:
`ShowTypes.hpp`, `ShowText.hpp`, `ShowSpan.hpp`, `ShowCond.hpp`, `ShowRich.hpp`,
`ShowSpell.hpp`, `ShowDsl.hpp`, `ShowPiece.h/.cpp`, `ShowRender.h/.cpp`. None of
them is included by `ShowBuilder3`, and `ShowPiece.cpp` / `ShowRender.cpp` do not
compile (`Case` is undeclared in `ShowPiece.h`) — since `VirtualRouter/CMakeLists.txt`
globs every `.cpp`, they break the build today regardless of this plan.

They describe `Piece`, `Ext`, `Rich` and packed style bits, none of which exist
any more. **Delete all of them before starting**; three of the names
(`ShowText`, `ShowCond`, `ShowDsl`) are reused below for different content.

---

## ShowText.hpp

Styled text: the value every other layer produces or consumes.

| Entity | Line |
|---|---|
| `SHOW_ASSERT` | 39–41 |
| `Align`, `VAlign`, `Overflow`, `Case`, `OnEmpty`, `DurationStyle` | 53–58 |
| `StyleRun`, `Segment` | 60, 67 |
| `class StyledText` | 73 |
| `Composition` | 463 |
| `TextRange`, `trimRight`, `lineRanges` (from the `.cpp`) | cpp 16, 22, 41 |

```cpp
#include <cassert>       // SHOW_ASSERT in StyledText::write
#include <cstdint>
#include <optional>      // Composition::hang
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "cli/terminal/Style.hpp"   // StyleRun::style, by value
```

**`cli::Style` is stored by value.** Verified: 3 references in 60–113, all a real
`cli::Style` member or parameter, and zero references to labels or conditions.

**The six enums live here** because they are the vocabulary of text layout and
every later file names at least one in a signature: `Align` in `StyledText`,
`Case`/`DurationStyle` in the leaves, `VAlign`/`Overflow`/`OnEmpty` in the specs.
They cost one standard header and nothing else.

**`Composition` moves here from line 463.** It is `{StyledText, optional hang}` —
the finished product of composing a line, and exactly what `Builder::line` and
`Builder::prose` take. Verified: the engine range (1229–1408) references
`Composition` 3 times and `Composer`/`Fragment`/`Leaf`/`dsl` 0 times. Leaving it
in `ShowCompose` would make the engine include the whole template machinery for
one two-field struct.

**`trimRight` and `lineRanges` are declared in `detail`.** They are the only text
helpers used by both halves of the `.cpp`: `StyledText` uses each once, the
engine uses them 3 and 4 times. Every other helper is engine-only (see
[Source Files](#source-files)).

---

## ShowLabels.hpp

The label set a show command switches on, and moving it across `FRAGMENT`.

| Entity | Line |
|---|---|
| `NoLabel`, `NoLabels` | 115–116 |
| `LabelNames` | 119 |
| `labels(e, es...)` | 124 |
| `detail::labelTranslation` | 136 |
| `inheritLabels` | 148 |

```cpp
#include <array>
#include <concepts>
#include <cstddef>
#include <optional>      // the translation table
#include <string_view>

#include "types/EnumBitMap.hpp"
```

**`EnumBitMap` cannot be forward-declared** — `labels()` constructs one and
`inheritLabels` calls `test`/`set` on it (2 references in 115–168). It is the
type the CLI's bitmap-argument resolution fills, so it must be that exact type.

**`LabelNames` exists for one reader:** `labelTranslation`, which builds the
by-name mapping between two commands' enums at compile time. `DEFINE_SHOW`
specialises it; nothing else reads it.

---

## ShowCond.hpp

The conditions in an entry's `COND` slot, and in `iff`/`sel`.

| Entity | Line |
|---|---|
| `Condition`, `ConditionExpr`, `ConditionLike` | 170–176 |
| `Always`, `When`, `LabelIs<E>` | 178, 184, 195 |
| `Not`, `Both`, `Either` | 212, 223, 235 |
| `detail::asCondition`, `CombinableConditions`, `evaluate` | 248–266 |
| `operator!`, `operator&&`, `operator\|\|` | 269–287 |

```cpp
#include <concepts>

#include "types/EnumBitMap.hpp"   // LabelIs checks the set is EnumBitMap<E>
```

**Independent of `ShowLabels`.** Verified: zero references to `LabelNames` or
`inheritLabels` in 170–287, and one to `EnumBitMap` (the `LabelIs` type check).
A condition is evaluated against whatever label set the command was rendered
with; it never needs to know how that set was built or inherited.

**Independent of text.** Zero references to `StyledText`. This is what lets a
condition sit in a `COND` slot without dragging in anything that renders.

---

## ShowValues.hpp

How a single value becomes text.

| Entity | Line |
|---|---|
| router type forward declarations | 23–37 |
| `Leaf` | 289 |
| `Hex`, `ZeroPadded`, `FixedPoint` | 291, 305, 315 |
| `Elapsed`, `Duration` | 328, 342 |
| `Asn`, `BoolText` | 352, 362 |
| `OneOf`, `RouterValue`, `AdlFormattable`, `isOptional` | 377–391 |
| `appendRouterValue`, `appendSigned`/`Unsigned`/`Floating` | 393–399 |
| `appendValue` | 402 |

```cpp
#include <chrono>        // Elapsed, Duration
#include <concepts>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>

#include "ShowCond.hpp"  // ConditionExpr, to refuse a condition as a value
#include "ShowText.hpp"  // Case, DurationStyle
```

**Writes to `std::string`, not `StyledText`.** Verified: zero references to
`StyledText` in 289–459. Spelling a value knows nothing about colour or layout,
which is why this file does not need the text class at all — only its enums.

**The router types stay forward-declared.** `RouterValue` compares types with
`std::same_as`, which works on incomplete types, and `appendRouterValue` is
explicitly instantiated in the `.cpp` for each of the eight. A show command's own
TU includes the full types anyway — it names the values it prints.

**The one `ShowCond` dependency is a refusal.** `appendValue` checks
`ConditionExpr<T>` so that a condition written where a value belongs fails with
"use iff(cond, ...) or sel(cond, a, b)" instead of "no spelling for this type".
That message is worth the include.

**Leaves and spelling are one file** because they are one mechanism:
`appendValue`'s first branch is `std::derived_from<T, Leaf>`, and a leaf is
nothing but a value with its own `appendTo`.

---

## ShowCompose.hpp

Composing values and fragments into a line.

| Entity | Line |
|---|---|
| `Fragment` | 461 |
| `detail::Composer` | 472 |
| `compose`, `composeText`, `composeHeading` | 516, 526, 532 |
| `PartList` | 540 |
| `Sequence`, `Grouped`, `Conditional`, `Choice`, `Fallback` | 568, 579, 604, 619, 638 |
| `Aligned`, `Enclosed`, `Styled`, `UpperCased` | 656, 674, 694, 711 |
| `ToColumn`, `HangMarker` | 726, 736 |
| `Joined` | 743 |

```cpp
#include <functional>    // std::invoke in Joined
#include <optional>
#include <tuple>         // PartList
#include <utility>

#include "ShowCond.hpp"    // Composer::holds, the fragments' ConditionExpr params
#include "ShowText.hpp"
#include "ShowValues.hpp"  // Composer::put falls through to appendValue
```

**Header-only.** Every entity is a template: the fragments are parameterised on
their parts, and `Composer` on the command's label type.

**Zero references to `Leaf`** in 539–772. A fragment composes other pieces; it
never spells one itself, so leaves reach it only through `Composer::put` →
`appendValue`.

**Zero references to the specs** (`ColSpec`, `TableSpec`, …). Composition is
entirely within one line; tables and sections are the engine's concern.

---

## ShowSpecs.hpp

The option structs entries are configured with.

| Entity | Line |
|---|---|
| `Width` | 774 |
| `ColSpec` | 788 |
| `TableSpec` | 831 |
| `SectSpec` | 877 |
| `KvSpec` | 910 |
| `LegendSpec` | 932 |

```cpp
#include <concepts>      // Width's integral constructor
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

#include "ShowText.hpp"  // Align, VAlign, Overflow, OnEmpty
```

**Header-only aggregates.** Each is a set of named fields plus `constexpr`
builders over a private `with()`. Verified: zero references to `StyledText`,
`Composer`, conditions or labels in 774–977 — only the enums.

**Separate from the engine** because a command *names* these (`col().right()`)
far more often than anything needs to see the engine's internals, and the engine
itself only reads their fields.

---

## ShowDsl.hpp

The vocabulary an entry list writes unqualified.

| Entity | Line |
|---|---|
| `struct dsl` | 979 |

```cpp
#include <iterator>      // std::begin/end in nonEmpty()
#include <functional>    // std::identity, std::invoke

#include "ShowCompose.hpp"
#include "ShowLabels.hpp"  // dsl::labels forwards to show::labels
#include "ShowSpecs.hpp"
```

**A struct, not a namespace, on purpose.** Every `DEFINE_SHOW` struct inherits
`dsl`, so inside `renderInto` the helpers resolve by ordinary member lookup —
`cat(...)`, `_`, `table()` — with no `using namespace` anywhere. Qualified use
from outside is unchanged: `action::show::dsl::labels(...)`.

Its own file because it is the one place that pulls every value-producing
layer together, and the one file a reader opens to see what an entry list can
say.

---

## ShowEngine.hpp

Laying composed lines out: indentation, sections, KV alignment, tables, legends.

| Entity | Line |
|---|---|
| `SHOW_ENGINE` | 43–45 |
| `Line`, `Options`, `Output` | 1190, 1200, 1205 |
| `SectionState`, `LinenoState` | 1213, 1222 |
| `class Builder` | 1229 |
| `class Legend` | 1305 |
| `class Table` | 1332 |

```cpp
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>       // Table::Row::details
#include <variant>       // Builder::Pending
#include <vector>

#include "ShowSpecs.hpp"
#include "ShowText.hpp"
```

**Never sees labels, conditions or fragments.** Verified: zero references to
`Label`, `Condition`, `evaluate` or `Composer` in 1229–1408, and zero to
`Fragment`, `Leaf` or `dsl`. Conditions are evaluated and pieces composed by the
macros before anything reaches the engine, which takes finished `StyledText` and
`Composition` values. This is what makes every engine member non-template and
out of line.

**Output goes with the engine** rather than with `ShowText`: `SectionState`
holds a `SectSpec` (1 reference in 1190–1227), and `Line`/`Output` are what
`Builder::finish` produces — nothing else constructs them.

**`Builder`, `Legend` and `Table` stay together.** `Legend` and `Table` are
written through `Builder::emit`/`emitRecord` and read its `indent()`/`avail()`;
they are not independent of it, and a command that uses one uses the builder.

---

## ShowMacros.hpp

The declarative entry list.

| Entity | Line |
|---|---|
| `SHOW_COLD` | 47–49 |
| scope tags, `Scope`, `expect` | 1412–1445 |
| `ERROR_only_…` marker structs | 1447–1448 |
| `detail::Cursor` | 1451 |
| `SHOW_COND_L`, `SHOW_LABEL_M`, `SHOW_LABEL_N` | 1470–1472 |
| `SHOW_DIAG_PUSH`, `SHOW_DIAG_POP` | 1474–1475 |
| `SHOW_TEST`, `SHOW_COMPOSE`, `SHOW_TEXT`, scope helpers | 1477–1483 |
| `SHOW_X_RENDER`, then all `SHOW_R_*` | 1485, 1487–1704 |
| `SHOW_EXTRA_PASSES` | 1706–1708 |
| `SHOW_BODY` | 1710 |
| `DEFINE_SHOW`, `DEFINE_SHOW_PLAIN` | 1740, 1765 |

```cpp
#include <array>         // LabelNames specialisation
#include <iterator>      // Cursor
#include <utility>       // std::forward in render()

#include "ShowDsl.hpp"
#include "ShowEngine.hpp"
```

**The scope machinery lives with the macros.** Verified: zero references to
`StyledText`, `Builder`, conditions or labels in 1410–1468. The tags, `Scope`,
`expect` and the two `ERROR_…` structs exist only so that a misnested `*_END`, or
a non-table entry inside a `TABLE`, fails at compile time with a readable name;
nothing but the macros uses them.

**This is the only file that sees both halves.** `SHOW_TEST` and `SHOW_COMPOSE`
reach into `ShowCond`/`ShowCompose` (via `ShowDsl`), and every entry then hands
the result to `ShowEngine`.

---

## ShowBuilder3.hpp

Becomes the umbrella, and stays the only file a show command includes:

```cpp
#ifndef SHOW_BUILDER3_HPP
#define SHOW_BUILDER3_HPP

#include "ShowText.hpp"
#include "ShowLabels.hpp"
#include "ShowCond.hpp"
#include "ShowValues.hpp"
#include "ShowCompose.hpp"
#include "ShowSpecs.hpp"
#include "ShowDsl.hpp"
#include "ShowEngine.hpp"
#include "ShowMacros.hpp"

#endif
```

---

## Source Files

`ShowBuilder3.cpp` splits into three:

| Source | Contents (current `.cpp` lines) | Project includes beyond its own header |
|---|---|---|
| `ShowText.cpp` | `trimRight`, `lineRanges` (22, 41); `StyledText` (133–204) | none |
| `ShowValues.cpp` | `appendNumber` (125); `appendRouterValue` + 8 instantiations, `append*` (208–226); the six leaves' `appendTo` (229–301) | `types/IPAddress.h`, `types/Mac.hpp`, `interface/configs/InterfaceType.hpp`, `utils/Time.h` |
| `ShowEngine.cpp` | `alignOffset`, `wrapBreak`, `wordWrap`, `repeatToWidth`, `advanceTo`, `withIndent` (28–122); `Line`/`Output` (303–352); `Builder` (354–609); `Legend` (611–692); `Table` (694–1066) | none |

Helper usage, counted per range, is what fixes the helpers' homes:

| Helper | `StyledText` | values | engine |
|---|---|---|---|
| `trimRight` | 1 | 0 | 3 |
| `lineRanges` | 1 | 0 | 4 |
| `alignOffset` | 1 | 0 | 0 |
| `wordWrap`, `repeatToWidth`, `advanceTo`, `withIndent`, `fitCell` | 0 | 0 | 2, 1, 3, 10, 2 |
| `appendNumber` | 0 | 8 | 1 |

- `trimRight` and `lineRanges` are the only helpers shared across sources, so
  they are the only ones promoted to a header (`ShowText.hpp`, `detail`).
- `alignOffset` is used only by `StyledText::appendAligned`, so it moves into
  `ShowText.cpp`'s anonymous namespace, not the engine's.
- `appendNumber`'s single engine use is the line number in `Builder::emit`.
  Replace it with `std::to_chars` in place (or `std::to_string`) rather than
  making the engine include `ShowValues.hpp` for one integer.

That table is the argument for splitting the sources: today one translation unit
pulls in `IPAddress.h`, `Mac.hpp`, `InterfaceType.hpp` and `Time.h`, and the whole
table layout recompiles whenever a duration spelling changes. After the split,
only `ShowValues.cpp` sees the router types.

`ShowLabels`, `ShowCond`, `ShowCompose`, `ShowSpecs`, `ShowDsl` and
`ShowMacros` are header-only — every entity in them is a template, a `constexpr`
builder, an aggregate, or a macro.

---

## What Changed Since the Previous Version of This Plan

The previous version mapped a design that was never the code in the tree
(`Styled`, `Document`, `spell()`, guard-object blocks, no scope tags) and assumed
`SHOW_BODY` used `using namespace`. Against the current rewrite:

- **There are scope tags.** The typed `Scope<Tag>`/`expect<>` check is kept,
  because it is what gives a misnested `*_END` a readable error instead of a
  brace mismatch several entries away. They go to `ShowMacros`.
- **No `using namespace`.** Vocabulary reaches entry lists through inheritance
  from `dsl`, which is why `ShowDsl` is its own file.
- **The engine is label-free.** No `Env`, no `Document`-with-labels coupling:
  that is what allows the clean `ShowCompose` / `ShowEngine` split.
- **`Composition` is the seam.** It is the one type both halves share, which is
  why it sits in the leaf `ShowText.hpp`.
