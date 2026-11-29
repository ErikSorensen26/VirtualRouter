# Structural audit: `VirtualRouter/src/registry/` and `utils/`

163 files, about 29,900 lines. This is a report only: no source was edited and nothing was built.

## Status: applied

The changes below were made after this audit was written. On 2026-11-28 all of `src` compiled and linked on the first try. On 2026-11-29 the tests were updated for the new paths and names: 1,516 C++ tests passed, 22 were skipped and none failed. The 42 tests that used removed or now-private code were disabled at first; all 42 are enabled or replaced now. Where that ended up:

- `ConfigSerializer` is private to `ConfigSerializer.cpp` again. `renderRunningConfig` is a function template over any registry in `CONFIG_ID_LIST`, and the router and the tests both call it.
- `CommandPathIndex::lookupTupleMember` stays removed. The tests name the typed command path with their own `nodeByPath` helper.
- `ConfigWriter::blank` stays removed, because `line("")` writes the same empty line at top level.
- The XML builder, writer and `load` are kept.
- `ShowContext::fallBackTo` stays removed, and so does the one test that only checked it. Its intended user, `PlaceholderScope`, has the feature switched off with a TODO.

These changes were built and tested on 2026-11-29: 1,579 C++ tests ran, 1,557 passed, 22 were skipped and none failed.

The rest of this file describes the tree **before** the changes, so its paths are the old ones.

**Not applied**

| Item | Why it was left |
|---|---|
| `utils/Logger` | Your decision |
| `utils/debug/FormatPlaceholders.hpp` (and `ShowContext::of`) | The audit said to check `Tests/` first |
| `RCU::drain` | Candidate only |
| JSON accessors (`asBool`, `isNumber`, `isBool`, `isNull`, `at`) | Optional |
| 2 and 3-argument `DEFINE_ACTION` forms | Depends on whether new actions will use them |
| `JsonBuilder` built on `JsonNode` | Only the string escaping is shared. `JsonNode` stores numbers as `double`, so rebuilding on it would rewrite number text in show JSON |
| `.h` / `.hpp` rule | No rule has been chosen |
| `rt`, `es`, `ts`, `tup` namespaces | Only the banned `namespace detail` was removed |
| `MOCK` being `virtual` in release builds | Changes behaviour |
| An LSA type enum | `src` has none; the switches now use the `OSPFV2_LSA_*` constants |
| Running config possibly dropping OSPF settings | A thing to check, not a change |

**Choices made while applying** (change any you would have made differently)

- The show folder was first moved to `src/show/`, then moved back to `registry/show/` at your request. The new `format`, `interpret`, `data`, `output` and `stats` subfolders are kept.
- New files: `registry/schema/RegistryIdList.hpp`, `registry/config/Placeholders.hpp`, `registry/config/global/GlobalTypes.hpp`, `utils/TypeTraits.hpp`, `cli/execution/ActionArgs.hpp`, `cli/session/OutputFilter.h`, `registry/show/data/ValueLength.hpp`.
- The annotations in `FormatAnnotations.hpp` are now in `namespace utils`.
- `Incomplete` and `EmptyRegistry` were in the global namespace, not `config` as section 4 says. They are in `config` now.
- The moved argument-binding functions have `Action` in their names, and `action::registrySlotsV` is now `actionSlotsV`.
- The crash log directory is back to `/var/VirtualRouter/log`, its value before a rename broke it.
- `PROCESS_CONFIGS` and its registry type were removed after checking that the grammar does not mention them.
- Comments in the new `.cpp` files are plain comments, not Doxygen.
- Show JSON now writes backspace and form feed as `\b` and `\f` instead of `\u0008` and `\u000c`.

**Found while applying, not fixed**

- `EigrpRegistry.cpp` and `OspfRegistry.cpp`: when an IPv4 or IPv6 instance is removed, `reg` is null and the callback still calls `reg->resolveParent`.
- `show::dhcp::Stat` is never constructed anywhere in `src`.

---

## Later changes: the formatter and `COUNT`

- `registry/schema/ValueFormat.hpp` and `registry/show/data/ValueLength.hpp` are now one file, `utils/text/ValueText.hpp`, in `namespace utils`. `FormatAnnotations.hpp` is now `utils/text/TextAnnotations.hpp`. This replaces the paths and the formatter choices listed above.
- The three files left in `registry/schema/` are in `namespace schema`.
- No enum has a `COUNT` sentinel. Arrays and bitsets use `utils::enumCount<E>()` from `utils/EnumMembers.hpp`, which is the highest value plus one. `InterfaceType` sizes from its label table. Any enum can be looked up by the grammar, and the route stats use `std::optional` for no value.
- The unused `operator|` in `EnumBitMap.hpp` was removed, and so was the unread `"COUNT"` entry in the config and action hash lists.
- A value that an enum doesn't declare now always formats as empty. `AddressFamily` and other labelled enums without `COUNT` used to print their zero member.
- Fixed a compile error from the first pass: a bare `SelfFormatted` in `show/data/RowReaders.hpp`.

`OspfInterfaceRegistry.{h,cpp}` was moved back to `registry/config/router/` at your request, so the audit's suggestion to put it in `interface/` is not applied.

## How to read this

- **I read every file** with comments stripped. Then I checked the delete and unused claims against include and identifier searches over all of `VirtualRouter/src`.
- **"Unused" means unused inside `src/`.** I did not check `Tests/` or CMake. Before each delete, or before turning a header into a `.cpp`, search `Tests/` for the symbol and check whether a CMake file names the source.
- **Not counted as dead:** show-stat members (format XML reaches them by name) and registry fields (the grammar reaches them by name). Having no C++ caller proves nothing for either.
- **Commit first.** `registry/show/engine/` and parts of `show/` are uncommitted, `Annotations.hpp` is deleted, and `Statistic.hpp` and `FormatAnnotations.hpp` are untracked. Moving files on top of that will make the history hard to follow.

## Do these first

| # | Change | Why |
|---|---|---|
| 1 | Delete the 6 disabled action files (574 lines) | All `#if 0`, and they use macros that no longer exist |
| 2 | Delete `TelnetClient.hpp`, `ConfigMeta.hpp`, `ConfigBuilder.hpp` | Unused, orphan-only, or empty |
| 3 | Cut `utils/Time` to what is called | 3 functions have outside callers |
| 4 | Decide on `Logger` | It starts up, but nothing ever logs |
| 5 | Move `show/` out of `registry/` and split `engine/` by role | It is its own subsystem, and single classes are split across two folders |

---

## 1. Delete whole files

| File | Evidence | Also do |
|---|---|---|
| `registry/action/global/ArpActions.h`, `BgpActions.h`, `EigrpActions.h`, `NdpActions.h`, `OspfActions.h`, `EigrpActions.cpp` | Entirely `#if 0`. They use `DEFINE_ACTION_REGISTRY`, `COMPLEX_ACTION` and `SIMPLE_ACTION`, which are defined nowhere in `src`, so they cannot simply be switched back on | `ActionIncludes.hpp` says it is generated: change its input, don't hand-edit it |
| `registry/config/ConfigMeta.hpp` | `Strip` and `DefType` are used only by `policy/maps/RouteMap.hpp`, which nothing includes | Remove the include in `ConfigTraits.hpp`. `RouteMap.hpp` (outside this scope) breaks, so remove it too |
| `registry/config/ConfigBuilder.hpp` | Now holds only includes: no declarations | Includers include what they use (mostly `FieldAccessor.hpp` and `ConfigReference.hpp`) |
| `utils/TelnetClient.hpp` | No includer. 335 lines | |
| `utils/debug/FormatPlaceholders.hpp` | No includer. It is also the only user of `ShowContext::of` | **Check `Tests/` first**, since it looks like tooling. If it is test-only, move it there. If it goes, `ShowContext::of` goes too |

**Needs your decision**

- **`utils/Logger.h` and `Logger.cpp` (586 lines).** The only use outside the logger is `main.cpp:210`, which calls `initialize()`. That connects to a log server and starts a sender thread. No code in `src` calls `info`, `debug`, `warn` or `error`, and `ILogger` has no other user. Either delete it (and the `Logger` block in the config JSON) or start using it. As it stands it costs a thread and a socket for nothing.

## 2. Delete dead code inside files

### utils
| Where | Remove |
|---|---|
| `Time.h`, `Time.cpp` | Only `durationClock`, `durationUptime` and `durationWords` are called from outside (all from `ShowInlineProgram.cpp`). The formatting, calendar, Julian/Excel, ISO-week and parsing functions and `Stopwatch` have no outside caller. Keep the three and their private helpers |
| `Time.h` | `dateMedium`, `dayOfYear`, `millisecond`, `second` are declared and **never defined** (the `.cpp` defines `milliseconds` and `seconds`). The declarations of `ctimeStyle` and `utcOffsetSeconds` don't match their definitions |
| `ByteUtils.hpp` | `htonll`, `ntohll`, `htondll`, `ntohdll`, `maskBits`. `htonll` is used only by `htondll` |
| `Xml.hpp` | `src` only calls `utils::xml::parse`. `XmlWriter`, `Element::dump`, `make`, `setAttr`, `setText`, `push` and `utils::xml::load` have no caller (`textNode` stays, the parser uses it) |
| `EventManager.hpp` | The `unregister(std::vector<Id>&)` overload. `InterfaceManager` only unregisters one id at a time |
| `RCU.hpp` | **Candidate:** `drain()` has no caller in `src`. It may exist for tests or shutdown |
| `Json.hpp` | Optional: `asBool`, `isNumber`, `isBool`, `isNull` and `at` have no caller I found among the JSON users. They are small, ordinary API |

`cli/session/CliEngine.h` includes `Time.h` without using it.

### registry/config
| Where | Remove |
|---|---|
| `ConfigFieldResolver.hpp` | `slotBase`, `slotSpan`, and with them `slotBaseTable`, `registrySlotBases`, `registrySlotTotal` and its `static_assert` |
| `ConfigRegistry.hpp` | `getInherited` (both overloads), `removeMask` |
| `config/Reflection.hpp` | `fieldHash`, `fieldStaticName` |
| `ConfigTraits.hpp` | `IsConfigRegistry` (`IsConfigRegistryWrapper` is used) |
| `global/GlobalRegistry.h` | `GlobalMultilinkBundleName`, `GlobalAddressPoolMode`, `GlobalGratuitousType`, `GlobalExtendedAclType`, `GlobalIPOption`, `GlobalIPExtendedAcl`, and `GlobalDscp` (used only by that struct). No field has any of these types, so the grammar cannot reach them |
| `router/EigrpRegistry.h` | `EigrpRerouteTieBreak` (no field of this type) |
| `router/EigrpRegistry.h` | `#undef EIGRP_ADMIN_DISTANCE_RANGE_FIELDS` |
| registry headers | `#undef IP_TCP`, `IP_RSVP`, `IP_PIM`: nothing in `src` or `/usr/include` defines them. **Keep** `IP_MTU`, `IPV6_MTU`, `IPV6_NEXTHOP`, which are real system macros |
| `router/OspfInterfaceRegistry.h` | **Candidate:** `OspfInterfaceAddressFamilyRegistry` and the `PROCESS_CONFIGS` field. The field has no C++ reader, and the type is a near-copy of `OspfInterfaceAfRegistry`. Check the grammar first |

### registry schema, action, serializer
| Where | Remove |
|---|---|
| `EnumSchema.hpp` | `enumMemberCount` |
| `TupleSchema.hpp` | `tupleMemberName`, `resolveTupleSchema`, `TupleResolution` |
| `action/ActionTypes.hpp` | `ComplexActionFn` |
| `action/ActionTraits.hpp` | `hasActionGroupV` |
| `action/ActionRegistry.hpp` | `IsActionRegistry` |
| `action/Reflection.hpp` | `handlerIdentifier`, `handlerHash` |
| `action/ActionBuilder.hpp` | Once the disabled files are gone, only the 1-argument `DEFINE_ACTION` form is used. Drop the 2 and 3-argument forms and the extra `FnTraits` cases, unless the new actions will need them |
| `serializer/CommandPath.hpp` | `lookupTupleMember` |
| `serializer/ConfigSerializer.hpp` | `appendWords` |
| `serializer/ConfigWriter.hpp` | `blank` |

### registry/show
| Where | Remove |
|---|---|
| `ShowContext.hpp` | `fallBackTo`: it is never called, so the `fallback` member and its branch in `resolve()` are dead. `owning` has no caller either |
| `ShowLineBuilder.h/.cpp` | `linenoPush` and `linenoPop` are never called, so all of line numbering is dead: `LinenoState`, `lineno`, `numbered()`, `SectionState::linenoNext` |
| `ShowText.hpp` | `formatter::Case`, `formatter::DurationStyle` (the live `DurationStyle` is in `ElementSchema.gen.hpp`), and the `SHOW_INLINE` macro |
| `ShowSpecs.hpp` | `ColSpec::left/right/center/spill`, `SectSpec::onEmptyKeep`, `LegendSpec::vertical` |
| `ShowTable.h/.cpp` | The `cell(Composition)` overload: both table callers pass `StyledText` |
| `ShowRenderer.cpp` | The `GlobalShow.h` include looks unused (none of its names appear) |
| `ShowBuilder.hpp` | The `lockfree/UnorderedMap.hpp` include is unused here. Check that no includer relies on getting it this way |

## 3. Move and rename

### 3.1 Move `show/` to `src/show/`
`registry/show` is a renderer, an expression language, a table layout engine, a pager and per-protocol statistics. None of that is a registry.

The current `show/` and `engine/` split is also not along any boundary:
- `Expression` is declared and half implemented in `show/`, with its parser and value helpers in `engine/`.
- `Interpreter` is declared in `show/`, with four of its five `.cpp` files in `engine/`.
- `ShowContext.hpp` includes `engine/ShowBinding.hpp` at its end to get its own template definitions.
- `ShowText.hpp` and `ShowSpecs.hpp` sit in the public folder, but nothing outside `show/` includes them.

Proposed layout, split by role. The `Show` filename prefix can go, since the folder already says it:

| Folder | Files |
|---|---|
| `show/format/` (`show::formatter`) | Text, Specs, Output, LineBuilder, Legend, Table, TableLayout, TableRender, Reserve |
| `show/interpret/` | Interpreter (`.h`, `.cpp`, Blocks, Inline, Tables, RowWriter), Expression (+ Parser, ExpressionValues), Plan, Attributes, ElementSpecs, InlineProgram, BoundRows, RowMeasure, RowMeasureProgram, Scratch, TypedWords, Structure |
| `show/data/` | Context, Binding, PropVisit, RowReaders, Sources, Value, Builder (renamed), Statistic |
| `show/output/` | Renderer, Pager, Fiber, PagePrinter, Json |
| `show/stats/<protocol>/` | everything now in `show/global/` |

Related:
- **`show/global/` is misnamed.** Only `GlobalShow` is global; the rest is ARP, BGP, EIGRP, OSPF, interfaces, routes and system.
- **`ShowBuilder.hpp` builds nothing.** It is the stat object model (`StatBase`, `StatRoot`, `StatTraverse`, `StatView`, `StatRefs`) plus prop reflection. Split it into `Stat.hpp` and `StatReflection.hpp`.
- **`ShowEngine.h` is left over** from the deleted `ShowEngine.cpp`. It is four includes. Delete it, or rename it `format/Format.hpp`.
- **`PagePrinter` includes all of `cli/session/CliSession.h`** only for `CliSession::OutputFilter`. Give `OutputFilter` its own header.

### 3.2 Other moves
| What | To | Why |
|---|---|---|
| `config/router/OspfInterfaceRegistry.{h,cpp}` | `config/interface/` | It configures interfaces (`InterfaceRegistry` mounts it as `IP_OSPF` and `OSPFV3`). `EigrpInterfaceRegistry` mounts under the EIGRP process, so it can stay in `router/` |
| `EnumSchema.hpp`, `TupleSchema.hpp` | `registry/schema/` | Config, action and serializer all use them. Loose files at the root hide that |
| `ValueFormat.hpp` | split, see section 4 | Its path says registry, its namespaces say `config::serializer` and `show` |
| `action/global/PrivilegedActions.{h,cpp}` | `action/` | After the deletes, `global/` holds one pair |
| Argument binding in `action/ActionRegistry.hpp` (`writeActionTupleMember`, `fillActionTuple`, `resolve*Arg`) | `cli/execution/`, beside `ActionExecutor.hpp` | It turns CLI tokens into arguments; it doesn't define a registry |
| `utils/FutexUtils.hpp` | `memory/` | Its only user is `ConcurrentArena.hpp`, which nothing in `src` includes. Move it with the arena |
| `utils/Json.hpp`, `Xml.hpp`, `TextCursor.hpp` | `utils/text/` | One parser family. `TextCursor` serves only the other two |

### 3.3 Names
| Now | Better | Why |
|---|---|---|
| `config/ConfigTable.hpp` | `RegistryIds.hpp` | It is the registry ID list |
| `config/ConfigReference.hpp` | `RegistryContainer.hpp` | It defines the two `*RegistryContainer` classes |
| `config/policy/PolicyHelpers.hpp` | `PolicyTypes.hpp` | One enum and two structs, no helpers |
| `action/ActionTable.hpp` | `ActionIds.hpp` | Same role as the config ID list |
| `config/Reflection.hpp`, `action/Reflection.hpp` | `ConfigReflection.hpp`, `ActionReflection.hpp` | Same filename twice |
| `utils/FormatAnnotations.hpp` | keep the location, change the namespace | It is in `utils/` but declares `namespace show`. The core types that use it shouldn't look as if they depend on the show system |

## 4. Classes and functions in the wrong file

| Now in | What | Belongs in |
|---|---|---|
| `global/VrfRegistry.h` | `Incomplete`, `EmptyRegistry` (also used by `GlobalRegistry`) | New `config/Placeholders.hpp` |
| `interface/InterfaceRegistry.h` | `IncompleteIf`, in the **global namespace**, a second copy of `Incomplete` | Merge into `config::Incomplete`. Check that nothing depends on them being different types |
| `ValueFormat.hpp` | `show::vrfLabel` (all callers are show stats) | A show stats header |
| `ValueFormat.hpp` | `TextSize`, `formatLength`, `decimalDigits`, `EnumLengthTable` (only `ShowRowReaders.hpp` calls them) | `show/data/` |
| `ValueFormat.hpp` | `formatValue`, `enumText`, `enumLabels` (serializer and show both use them) | Stays shared, in `registry/schema/` or `utils/` |
| `show/global/SystemShow.{h,cpp}` | Six unrelated namespaces: `vrf`, `dhcp`, `prefixlist`, `runningconfig`, `none`, and the clock part of `global` | `VrfShow`, `DhcpShow`, `PrefixListShow`, `RunningConfigShow`. Put `none::Stat` next to `StatBase` |
| `SystemShow.cpp`, `RouteShow.cpp` | 17 of the 24 `Global::` member bodies (class declared in `GlobalShow.h`) | `GlobalShow.cpp`. Leave the route and prefix-list logic in those namespaces as functions that `Global` calls |
| `show/global/EigrpShow.cpp` | The bodies for `EigrpNeighborShow.h` and `EigrpInterfaceShow.h` | Their own `.cpp` files |
| `show/global/OspfShow.{h,cpp}` | `ospf::Neighbor` bodies, plus the `ospf::Interface` struct | `OspfNeighborShow.cpp` and `OspfInterfaceShow.{h,cpp}`, matching EIGRP |
| `action/ActionTypes.hpp` | One live alias | Merge into `ActionTraits.hpp` |
| `show/global/OspfShow.cpp` | `stateNames`, a hand-kept string table indexed by the neighbor state value | Labels beside the OSPF neighbor state enum, so the two can't drift apart |
| `show/global/OspfDatabaseShow.cpp` | `typeName` and `typeHeading`, switches on raw LSA type numbers (the file's own TODOs say to use an enum) | An LSA type enum with the OSPF database types, with these labels on it |
| `utils/Mock.hpp` | `MOCK_TCP_ENGINE_SWAP_*` (only TCP), `MOCK_PROCESS_QUEUE_*` (only `ControlScheduler`) | The owning subsystems. Keep only `MOCK` and `INJECT_MOCK` here |
| `utils/CrashHandler.hpp` | A `static` signal handler defined in a header | `CrashHandler.cpp`, with a one-function header. It also has no include guard |
| `utils/Json.hpp` | Whole parser and writer in a header that `CliEngine.h` and `HardwareManager.h` include | `JsonNode` in the header, parser and writer in a `.cpp`. The same split suits `Xml.hpp` (lower priority) |
| `serializer/CommandPath.hpp` | `CommandPathIndex`, fully inline | `CommandPathIndex.h` and `.cpp` |
| `serializer/ConfigSerializer.hpp` | About 1,000 lines, included only by the 18-line `RunningConfig.cpp` | `ConfigSerializer.cpp`, taking in `renderRunningConfig` |
| `global/GlobalRegistry.h` | Enums and tuple structs ahead of a very long field list | `GlobalTypes.hpp`, after the section 2 deletes |

`utils/EventManager.hpp` has one user (`interface/InterfaceManager.h`). It is generic, so leaving it is fine.

## 5. Duplication to merge

| Duplicate | Copies |
|---|---|
| `RegistryIdEntry`, `RegistryIdList`, `listSize`, `indexOf`, `findRegistry` | `config/ConfigTable.hpp` and `action/ActionTable.hpp`. Put one template in a shared header. The `*_TAIL` and `*_STRIP_LEADING_COMMA` macros are doubled too |
| `isStdTupleV` | `TupleSchema.hpp` and `ConfigSerializer.hpp` |
| `registrySlotsV` | Same name with different meanings in `ConfigFieldResolver.hpp` and `ActionFieldResolver.hpp` |
| "is optional" trait | `ConfigSerializer.hpp` (`rt::IsOptional`), `ShowBuilder.hpp` (`IsOptionalT`), and `cli/execution/TokenTranslation.hpp` (`isOptional`) |
| JSON tree and writer, including string escaping | `show/ShowJson` and `utils/Json.hpp`. `JsonBuilder` could build a `JsonNode`, keeping its own rules for repeated keys and value types |
| `RouteSource` to display code | Two switches in `RouteShow.cpp` (`kindOf`, `codeOf`) |
| Uptime from `upSince` | `BgpShow.h` and `EigrpNeighborShow.h` |
| The same load formula | `if_txload` and `if_rxload` in `InterfaceShow.cpp` |
| String trimming | `ShowStructure.cpp`, `ShowText.hpp`, `FormatPlaceholders.hpp`, plus hand-written loops in `ShowPlan.cpp` and `ShowInterpreterInline.cpp` |
| Repeated callback lambdas | `BgpRegistry.cpp` (seven `ADDITIONAL_PATHS_*` pairs, four `SEND_COMMUNITY*` blocks); IPv4 and IPv6 instance callbacks and validators in `EigrpRegistry.cpp` and `OspfRegistry.cpp` |

## 6. Consistency

- **`namespace detail`** is still in `ActionRegistry.hpp` and `ConfigTypes.hpp`, against your own rule. `rt`, `es`, `ts` and `tup` are the same kind of helper namespace under other names.
- **`IGNOR`** (the macro in `ConfigTypes.hpp`) is a misspelled shorthand for `IgnoreCompare<T>`. Use the type name, or rename the macro.
- **File extensions:** `registry/` has 55 `.h` and 40 `.hpp` with no clear rule (several `.h` files are templates only). Pick one rule, for example `.h` when there is a matching `.cpp`.
- **Include style:** project headers are pulled in both as `<IPAddress.h>` and as `"registry/..."`. Use quoted paths from `src/`. Elsewhere in `src`, two files are both named `AddressFamily.hpp`, so short includes are risky.
- **Placeholder fields:** of about 990 registry field declarations, 69 are typed `Incomplete`, 34 `IncompleteIf`, 22 `EmptyRegistry` and 2 `std::nullptr_t`. I did **not** mark them dead, because the grammar may name them. They are a large part of why the registry headers look unfinished.
- **Redundant include:** `OspfInterfaceRegistry.h` includes `FieldAccessor.hpp` both directly and through `ConfigBuilder.hpp`.

## 7. Bugs seen while reading

You didn't ask for these. They come from reading the code; I ran none of it.

| Where | Problem |
|---|---|
| `Time.cpp` `yyyymmdd` | A stray `;` after the month term, so **the day is never added** (no outside caller) |
| `Time.cpp` `time12Short` | `h24 & 12 == 0` parses as `h24 & (12 == 0)` (no outside caller) |
| `ByteUtils.hpp` `htondll` | Swaps each half twice, so it only exchanges the halves. `ntohll` also swaps on big-endian. Both are unused: delete them |
| `FileSystem.hpp` `readFile` | Leaks the descriptor when `mmap` fails, which includes every empty file. `fstat` is unchecked |
| `Any.hpp` | `ptr` is not initialised by the default constructor, but `hasValue()` depends on it being null |
| `Mock.hpp` | `MOCK` becomes `virtual` when `NDEBUG` is defined, so release builds carry the test seams |
| `CrashHandler.hpp` | `LOG_DIR` is `"/var/core::VirtualRouter/log"`, which looks like a bad find-and-replace. `SIGFPE` is registered twice |
| `Json.hpp` | The high-surrogate limit is `0xD8FF`; it should be `0xDBFF` |
| `ConfigSerializer.hpp` with `OspfInterfaceRegistry.h` | The serializer skips child registries missing from `CONFIG_ID_LIST`. `OspfInterfaceBaseRegistry` (hello and dead intervals), `OspfGlobalInterfaceBaseRegistry`, `OspfInterfaceAfRegistry` and `OspfVirtualLinkRegistry` are all missing. **Check whether running-config drops those settings** |
| `EigrpActions.cpp` (disabled) | The `CLEAR_NEIGHBORS` body deletes the router config file. Don't bring it back as written |

---

## 8. Every file

**DELETE** remove the file · **DECIDE** your call · **TRIM** remove dead code · **SPLIT / MERGE** change what the file holds · **MOVE / RENAME** change the path or name · **FIX** cleanup or bug only · **KEEP** no structural change.

For `show/` files, "MOVE x/" means the folder in section 3.1.

163 files: 10 delete, 2 need your decision, 131 change, 20 keep.

### `registry/`

| File | Verdict | Note |
|---|---|---|
| `EnumSchema.hpp` | TRIM, MOVE | `enumMemberCount`; to `schema/` |
| `TupleSchema.hpp` | TRIM, MOVE | 3 dead items; to `schema/` |
| `ValueFormat.hpp` | SPLIT | show-only sizing and `vrfLabel` leave |

### `registry/action/`

| File | Verdict | Note |
|---|---|---|
| `ActionBuilder.hpp` | TRIM | 2 and 3-argument macro forms |
| `ActionFieldResolver.hpp` | KEEP |  |
| `ActionIncludes.hpp` | TRIM | generated; shrinks to one include |
| `ActionRegistry.hpp` | SPLIT, TRIM | argument binding to `cli/execution/`; `IsActionRegistry`; `detail` |
| `ActionTable.hpp` | RENAME, MERGE | `ActionIds.hpp`; share the ID-list template |
| `ActionTraits.hpp` | TRIM, MERGE | `hasActionGroupV`; take in ActionTypes |
| `ActionTypes.hpp` | MERGE | into ActionTraits |
| `Reflection.hpp` | TRIM, RENAME | `ActionReflection.hpp` |

### `registry/action/global/`

| File | Verdict | Note |
|---|---|---|
| `ArpActions.h` | DELETE | `#if 0` |
| `BgpActions.h` | DELETE | `#if 0` |
| `EigrpActions.cpp` | DELETE | `#if 0` |
| `EigrpActions.h` | DELETE | `#if 0` |
| `NdpActions.h` | DELETE | `#if 0` |
| `OspfActions.h` | DELETE | `#if 0` |
| `PrivilegedActions.cpp` | MOVE | up to `action/` |
| `PrivilegedActions.h` | MOVE | up to `action/` |

### `registry/config/`

| File | Verdict | Note |
|---|---|---|
| `ConfigBuilder.hpp` | DELETE | includes only |
| `ConfigFieldHash.cpp` | KEEP | isolates the compile cost on purpose |
| `ConfigFieldHash.h` | KEEP |  |
| `ConfigFieldResolver.hpp` | TRIM | slot-base chain |
| `ConfigIncludes.hpp` | KEEP | generated |
| `ConfigMeta.hpp` | DELETE | orphan-only |
| `ConfigReference.hpp` | RENAME | `RegistryContainer.hpp` |
| `ConfigRegistry.hpp` | TRIM | `getInherited`, `removeMask` |
| `ConfigTable.hpp` | RENAME, MERGE | `RegistryIds.hpp`; shared ID-list template |
| `ConfigTraits.hpp` | TRIM | `IsConfigRegistry`; ConfigMeta include |
| `ConfigTypes.hpp` | FIX | `namespace detail` |
| `FieldAccessor.hpp` | KEEP |  |
| `Reflection.hpp` | TRIM, RENAME | `ConfigReflection.hpp` |

### `registry/config/global/`

| File | Verdict | Note |
|---|---|---|
| `GlobalRegistry.cpp` | KEEP |  |
| `GlobalRegistry.h` | TRIM, SPLIT | dead types; `GlobalTypes.hpp` |
| `VrfRegistry.cpp` | KEEP |  |
| `VrfRegistry.h` | SPLIT | placeholders leave |

### `registry/config/interface/`

| File | Verdict | Note |
|---|---|---|
| `ArpRegistry.h` | KEEP |  |
| `InterfaceRegistry.cpp` | KEEP |  |
| `InterfaceRegistry.h` | FIX | `IncompleteIf` |
| `NdpRegistry.h` | KEEP |  |

### `registry/config/policy/`

| File | Verdict | Note |
|---|---|---|
| `AccessListRegistry.h` | KEEP |  |
| `PolicyHelpers.hpp` | RENAME | `PolicyTypes.hpp` |
| `PrefixListRegistry.h` | KEEP |  |
| `RouteMapRegistry.h` | KEEP |  |

### `registry/config/router/`

| File | Verdict | Note |
|---|---|---|
| `BgpRegistry.cpp` | FIX | repeated lambdas |
| `BgpRegistry.h` | KEEP |  |
| `EigrpInterfaceRegistry.cpp` | KEEP |  |
| `EigrpInterfaceRegistry.h` | KEEP |  |
| `EigrpRegistry.cpp` | FIX | repeated IPv4 and IPv6 lambdas |
| `EigrpRegistry.h` | TRIM | dead enum and `#undef` |
| `OspfInterfaceRegistry.cpp` | MOVE | to `interface/` |
| `OspfInterfaceRegistry.h` | MOVE, TRIM | to `interface/`; check unregistered types |
| `OspfRegistry.cpp` | FIX | repeated IPv4 and IPv6 lambdas |
| `OspfRegistry.h` | KEEP |  |

### `registry/serializer/`

| File | Verdict | Note |
|---|---|---|
| `CommandPath.hpp` | SPLIT, TRIM | `CommandPathIndex.h/.cpp`; `lookupTupleMember` |
| `ConfigSerializer.hpp` | MOVE, TRIM | becomes `.cpp`; `appendWords`, duplicate traits |
| `ConfigWriter.hpp` | TRIM | `blank` |
| `RunningConfig.cpp` | MERGE | into ConfigSerializer.cpp |
| `RunningConfig.h` | KEEP | public entry point |

### `registry/show/`

| File | Verdict | Note |
|---|---|---|
| `ShowBuilder.hpp` | SPLIT, MOVE data/ | `Stat.hpp` + `StatReflection.hpp` |
| `ShowContext.hpp` | TRIM, MOVE data/ | `fallback`, `owning` |
| `ShowEngine.h` | DELETE or RENAME | four includes |
| `ShowExpression.cpp` | MOVE interpret/ |  |
| `ShowExpression.h` | MOVE interpret/ |  |
| `ShowInterpreter.cpp` | MOVE interpret/ |  |
| `ShowInterpreter.h` | MOVE interpret/ |  |
| `ShowJson.cpp` | MOVE output/ | duplicates utils JSON |
| `ShowJson.h` | MOVE output/ |  |
| `ShowRenderer.cpp` | MOVE output/, FIX | unused include |
| `ShowRenderer.h` | MOVE output/ |  |
| `ShowSpecs.hpp` | TRIM, MOVE format/ | 6 unused methods |
| `ShowStructure.cpp` | MOVE interpret/ |  |
| `ShowStructure.h` | MOVE interpret/ |  |
| `ShowText.hpp` | TRIM, MOVE format/ | 2 enums, 1 macro |
| `Statistic.hpp` | MOVE data/ |  |

### `registry/show/engine/`

| File | Verdict | Note |
|---|---|---|
| `ShowAttributes.cpp` | MOVE interpret/ |  |
| `ShowAttributes.h` | MOVE interpret/ |  |
| `ShowBinding.hpp` | MOVE data/ |  |
| `ShowBoundRows.cpp` | MOVE interpret/ |  |
| `ShowBoundRows.h` | MOVE interpret/ |  |
| `ShowElementSpecs.cpp` | MOVE interpret/ |  |
| `ShowElementSpecs.h` | MOVE interpret/ |  |
| `ShowExpressionParser.cpp` | MOVE interpret/ |  |
| `ShowExpressionValues.hpp` | MOVE interpret/ |  |
| `ShowFiber.cpp` | MOVE output/ |  |
| `ShowFiber.h` | MOVE output/ |  |
| `ShowInlineProgram.cpp` | MOVE interpret/ |  |
| `ShowInlineProgram.h` | MOVE interpret/ |  |
| `ShowInterpreterBlocks.cpp` | MOVE interpret/ |  |
| `ShowInterpreterInline.cpp` | MOVE interpret/ |  |
| `ShowInterpreterTables.cpp` | MOVE interpret/ |  |
| `ShowLegend.cpp` | MOVE format/ |  |
| `ShowLegend.h` | MOVE format/ |  |
| `ShowLineBuilder.cpp` | TRIM, MOVE format/ | line numbering |
| `ShowLineBuilder.h` | TRIM, MOVE format/ | line numbering |
| `ShowOutput.cpp` | MOVE format/ |  |
| `ShowOutput.h` | MOVE format/ |  |
| `ShowPagePrinter.cpp` | MOVE output/ |  |
| `ShowPagePrinter.h` | MOVE output/, FIX | `OutputFilter` dependency |
| `ShowPager.cpp` | MOVE output/ |  |
| `ShowPager.h` | MOVE output/ |  |
| `ShowPlan.cpp` | MOVE interpret/ |  |
| `ShowPlan.h` | MOVE interpret/ |  |
| `ShowPropVisit.hpp` | MOVE data/ |  |
| `ShowReserve.hpp` | MOVE format/ |  |
| `ShowRowMeasure.cpp` | MOVE interpret/ |  |
| `ShowRowMeasure.h` | MOVE interpret/ |  |
| `ShowRowMeasureProgram.cpp` | MOVE interpret/ |  |
| `ShowRowMeasureProgram.h` | MOVE interpret/ |  |
| `ShowRowReaders.hpp` | MOVE data/ |  |
| `ShowRowWriter.cpp` | MOVE interpret/ |  |
| `ShowScratch.hpp` | MOVE interpret/ |  |
| `ShowSources.hpp` | MOVE data/ |  |
| `ShowTable.cpp` | TRIM, MOVE format/ | `cell(Composition)` |
| `ShowTable.h` | TRIM, MOVE format/ | `cell(Composition)` |
| `ShowTableLayout.cpp` | MOVE format/ |  |
| `ShowTableLayout.h` | MOVE format/ |  |
| `ShowTableRender.cpp` | MOVE format/ |  |
| `ShowTypedWords.hpp` | MOVE interpret/ |  |
| `ShowValue.cpp` | MOVE data/ |  |
| `ShowValue.hpp` | MOVE data/ |  |

### `registry/show/global/`

| File | Verdict | Note |
|---|---|---|
| `ArpShow.cpp` | MOVE stats/arp/ |  |
| `ArpShow.h` | MOVE stats/arp/ |  |
| `BgpShow.cpp` | MOVE stats/bgp/ |  |
| `BgpShow.h` | MOVE stats/bgp/ | shared uptime logic |
| `EigrpInterfaceShow.h` | MOVE stats/eigrp/ | needs its own `.cpp` |
| `EigrpNeighborShow.h` | MOVE stats/eigrp/ | needs its own `.cpp` |
| `EigrpShow.cpp` | SPLIT, MOVE stats/eigrp/ | neighbor and interface bodies leave |
| `EigrpShow.h` | MOVE stats/eigrp/ |  |
| `GlobalShow.cpp` | MERGE, MOVE stats/global/ | collect `Global::` bodies |
| `GlobalShow.h` | MOVE stats/global/ |  |
| `InterfaceShow.cpp` | MOVE stats/interface/, FIX | duplicate load formula |
| `InterfaceShow.h` | MOVE stats/interface/ |  |
| `OspfDatabaseShow.cpp` | MOVE stats/ospf/, FIX | LSA type switches |
| `OspfDatabaseShow.h` | MOVE stats/ospf/ |  |
| `OspfNeighborShow.h` | MOVE stats/ospf/ | needs its own `.cpp` |
| `OspfShow.cpp` | SPLIT, MOVE stats/ospf/ | neighbor and interface bodies leave; `stateNames` |
| `OspfShow.h` | SPLIT, MOVE stats/ospf/ | `ospf::Interface` leaves |
| `ProtocolsShow.h` | MOVE stats/global/ | shared `ProtocolStat` |
| `RouteShow.cpp` | SPLIT, MOVE stats/route/ | `Global::` bodies; two switches |
| `RouteShow.h` | MOVE stats/route/ |  |
| `SystemShow.cpp` | SPLIT, MOVE stats/ | six namespaces |
| `SystemShow.h` | SPLIT, MOVE stats/ | six namespaces |

### `utils/`

| File | Verdict | Note |
|---|---|---|
| `Any.hpp` | FIX | uninitialised `ptr` |
| `ByteUtils.hpp` | TRIM | 5 functions |
| `CrashHandler.hpp` | SPLIT, FIX | `.cpp`; guard; `LOG_DIR` |
| `EventManager.hpp` | TRIM | unused overload |
| `FileSystem.hpp` | FIX | descriptor leak |
| `FormatAnnotations.hpp` | FIX | namespace |
| `FutexUtils.hpp` | MOVE | to `memory/` |
| `Json.hpp` | SPLIT, MOVE, FIX | `text/`; surrogate limit |
| `Likely.hpp` | KEEP | `[[likely]]` could replace it where used on branches |
| `Logger.cpp` | DECIDE | nothing logs |
| `Logger.h` | DECIDE | nothing logs |
| `Mock.hpp` | SPLIT, FIX | subsystem macros leave; release `virtual` |
| `RCU.hpp` | TRIM | candidate: `drain` |
| `TelnetClient.hpp` | DELETE | no includer |
| `TextCursor.hpp` | MOVE | to `text/` |
| `Time.cpp` | TRIM, FIX | keep the duration functions |
| `Time.h` | TRIM, FIX | undefined declarations |
| `TokenHash.hpp` | KEEP |  |
| `Xml.hpp` | TRIM, MOVE | writer half unused; to `text/` |

### `utils/debug/`

| File | Verdict | Note |
|---|---|---|
| `FormatPlaceholders.hpp` | DELETE | check `Tests/` first |
