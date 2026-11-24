# VirtualRouter — Modular Process Model

Plan for splitting the router into loadable modules: each protocol (and each shared
service) is a shared object (`.so`) loaded into its own process, all supervised by a
single-threaded manager process, with per-module configuration published onto a shared
memory heap that the manager can navigate.

This is a companion to [`PROCESS_ISOLATION.md`](PROCESS_ISOLATION.md). That document
targets non-stop routing through whole-heap state segments, page-granular undo, and hot
standbys. **This document targets the trade below that**: no NSR, no replicated state, no
page protection. A module crash loses that module's runtime state and the manager
restarts it from the config journal. The two are compatible — the journal and the module
ABI defined here are the substrate the later NSR work would build on — but nothing in
this plan requires it.

Facts about the current tree were checked against the source on 2026-11-12. Cost figures
marked *estimate* are unmeasured.

---

## Table of Contents

- [Design Philosophy](#design-philosophy)
- [Decisions at a Glance](#decisions-at-a-glance)
- [Current Baseline](#current-baseline)
- [System Overview](#system-overview)
- [1. The Manager Process](#1-the-manager-process)
- [2. Module Processes and the Loader Stub](#2-module-processes-and-the-loader-stub)
- [3. The Module ABI](#3-the-module-abi)
- [4. Module Runtime — the Wrapper Library](#4-module-runtime--the-wrapper-library)
- [5. IPC — Control Channels and Rings](#5-ipc--control-channels-and-rings)
- [6. Shared Memory — Segments, Arena, Config Heap](#6-shared-memory--segments-arena-config-heap)
- [7. Configuration Ownership and Commit](#7-configuration-ownership-and-commit)
- [8. Command Execution](#8-command-execution)
- [9. Show and Formats](#9-show-and-formats)
- [10. Shared Services — Interfaces, Packets, RIB, TCP, Policy](#10-shared-services--interfaces-packets-rib-tcp-policy)
- [11. The Module Set](#11-the-module-set)
- [12. Fault Handling and Restart](#12-fault-handling-and-restart)
- [13. Build, Packaging, ABI Policy](#13-build-packaging-abi-policy)
- [14. Migration Path](#14-migration-path)
- [15. Validation](#15-validation)
- [16. Risks and Open Questions](#16-risks-and-open-questions)
- [Appendix A — ABI Header Sketch](#appendix-a--abi-header-sketch)
- [Appendix B — Module Manifest](#appendix-b--module-manifest)
- [Appendix C — Message Catalog](#appendix-c--message-catalog)
- [Appendix D — Worked Walkthrough](#appendix-d--worked-walkthrough)
- [Appendix E — Config Heap Layout and Navigation API](#appendix-e--config-heap-layout-and-navigation-api)

---

## Design Philosophy

> **A module is a process; its boundary is a message, not an include.**
>
> Constraint context: Today every subsystem reaches every other through a pointer on
> `core::Global`, and protocol code includes interface, RIB and registry headers directly.
> Once a protocol is a shared object in its own process, that reach must end, or the
> `.so` is decorative.
>
> Mechanism: Nothing crosses the boundary except the POD message types in Appendix A and
> the offset-based config heap in Section 6. No C++ object, `std::` container, exception,
> or function pointer owned by one side is ever dereferenced by the other.
> Trade-off: every cross-module interaction becomes a request with a cost and a failure
> mode, and design decisions that used to be one function call have to be written down.
> Status: foundational invariant.

> **The manager parses; the owner executes.**
>
> Constraint context: The CLI grammar is one tree, compiled once into `Commands.bin` and
> memory-mapped by every session. Partial-word help, mode navigation, and prefix
> disambiguation need the whole tree in one place. Config execution needs the live
> registry object and the protocol it is bound to, which live in a module.
>
> Mechanism: One tree stays in the manager. A parsed command line becomes a *token
> program* (ordered `(node, text, pattern, flags)` records) that is routed to the module
> owning the target registry, where the existing `commitOneTuple` / `translateValue` code
> runs unchanged. Trade-off: an extra hop per command, and the manager can no longer read
> a field to answer a parse question — it asks the owner.
> Status: foundational invariant.

> **One writer per registry; everyone else reads a published mirror.**
>
> Constraint context: A registry field is a `std::atomic` inside a C++ object with
> virtual-adjacent container members, masking links to parent registries, and callbacks
> bound to a live protocol object. It cannot be shared by mapping it.
>
> Mechanism: The owning process is the only writer. It publishes a canonical,
> offset-based mirror of its registries into shared memory on every commit, using a
> release store on a per-scope version. Readers get a snapshot with no locks, and the
> manager maps every module's mirror read-only.
> Trade-off: two representations of the same config (live and mirror) and a publication
> cost per change. Reversing this means porting every registry container to a relocatable
> form, which is the whole-heap approach in `PROCESS_ISOLATION.md`.
> Status: foundational invariant.

> **A module's runtime state is disposable; its configuration is not.**
>
> Constraint context: Losing a BGP session on a crash is survivable. Losing the
> operator's configuration is not, and neither is a crash leaving the configuration half
> applied.
>
> Mechanism: The manager owns an append-only config journal — the ordered list of
> accepted token programs. A restarted module is replayed up to the journal head before
> it is announced ready. Runtime state (sessions, adjacencies, timers) is rebuilt by the
> protocol itself.
> Trade-off: recovery is graceful-restart-class, not non-stop. Status: deliberate scope.

> **The ABI is C, small, and versioned; C++ stays on one side.**
>
> Constraint context: Two processes built from the same tree still have separate address
> spaces. Passing a `std::string` or a vtable across that line is undefined behavior that
> happens to work until it does not.
>
> Mechanism: A single `extern "C"` header of versioned POD structs and function-pointer
> tables, plus a C++ wrapper (`libvrmodule`) that both sides compile against.
> Trade-off: boilerplate in the wrapper, and a marshalling step that a direct call would
> not need. Status: foundational invariant.

> **Threads live in modules, never in the manager.**
>
> Constraint context: The manager sets the ordering of every config change in the system.
> If it has threads, it has locks, and if it has locks it cannot be forked safely for a
> module spawn.
>
> Mechanism: The manager is one thread running one epoll loop with a timer heap. All
> concurrency — the existing `ThreadPool`, `ControlScheduler`, RX/TX queue threads,
> `TimeManager`'s thread — moves into the `core` and `fwd` modules. Inside a protocol
> module, `ProcessQueue` semantics are provided by an inline, single-threaded
> implementation of the same API.
> Trade-off: the manager is a single point of failure (Section 12) and every manager-side
> operation must be non-blocking or re-entrant. Status: foundational invariant.

---

## Decisions at a Glance

| # | Decision | Chosen | Rejected |
|---|---|---|---|
| D1 | How a module process starts | `posix_spawn` a loader stub that `dlopen`s the `.so` | `fork` + `dlopen` in the child; `dlopen` in the manager then `fork` |
| D2 | Grammar ownership | One build-time tree in the manager; modules declare ownership of its roots | Per-module trees merged at load |
| D3 | How a config write crosses | Forward the token program; the owner decodes and applies | Forward typed values decoded in the manager |
| D4 | Where config lives | Journal (manager) + live registry (module) + mirror (shared memory) | One config store in shared memory |
| D5 | What a CLI context is | A remote scope handle `(module, registry, slot, key)` | Raw pointers into live registries |
| D6 | Where shows render | In the owning module, streamed back | Stats mirrored to the manager and rendered centrally |
| D7 | Manager concurrency | Single-threaded event loop with a re-entrant `await` | A manager thread pool |
| D8 | Module concurrency | Single-threaded loop; inline `ProcessQueue` facade | A thread pool per module |
| D9 | Fault model | Restart + journal replay | Non-stop routing (deferred, see `PROCESS_ISOLATION.md`) |
| D10 | Binary interface | C function tables, versioned, capability bits | C++ classes across the `.so` boundary |
| D11 | Core runtime linkage | One shared `libvrcore.so` per process | Each `.so` statically linking its own copy |

---

## Current Baseline

What exists today, and what the split has to account for:

- **One process, one static library.** `VirtualRouter/CMakeLists.txt` globs every
  `.cpp` under `src/`, `common/`, and `types/` into a single `VirtualRouter` static
  library; `VirtualRouterExec` is `main.cpp` linked against it. There is no target
  granularity to split along yet.
- **`core::Global` is the hub.** It owns the interface map, the VRF map, the single BGP
  process, the DHCP servers, the thread pool, `TimeManager`, `ControlScheduler`, the key
  chain manager, the hardware manager, and the TX/RX queue managers. Twenty-one files
  under `routing/` reach it.
- **Protocols live inside the VRF.** `core::VirtualRouter` owns `eigrpList` (raw-pointer
  AS containers) and `ospfList` / `ospfv3List` by value, alongside the RIB, the FIB, the
  TCP engine and an interface namespace.
- **Config is 30 registry ids.** `config::CONFIG_ID_LIST` in
  `registry/config/ConfigTable.hpp` is a positional list; `registryIdV<T>` is the
  position, so ids are compile-time and globally stable. Fields are addressed as
  `(registry, ordinal)`.
- **Callbacks are compiled into the registry.** `registry/config/router/EigrpRegistry.cpp`
  defines `Registry<EigrpRegistry>::callbacksBlob()` whose lambdas take
  `routing::eigrp::Eigrp&` and call `enqueueSetRouterId`, `enqueueSyncTopology`, etc. The
  registries are therefore inseparable from the protocol objects they drive.
- **The CLI commits through one function.** `cli::execution::commitOneTuple`
  (`cli/execution/TupleStaging.cpp`) resolves the field from `ctx.ctx` / `ctx.ctxRegistry`,
  fills the tuple from tokens, and calls `utils::setListEntry` / `setValueEntry`.
  `cli::Context` is a `void*` plus a registry tag.
- **Shows resolve a live stat.** `handleShow` walks `config::RegistryEntries`; `tryShowOn`
  checks `ctx.ctxRegistry`, casts `ctx.ctx` to the registry, checks the `ContextType`
  `typeid`, takes `show::statOf(*derived)` and calls `action::runShow` with the format
  hash and token words.
- **The grammar and the formats ship together.** `command::Manager(COMMAND_TREE,
  SHOW_FORMATS, COMMAND_BIN)` compiles 2,196 format XML files plus the grammar JSON into
  one `Commands.bin` image and memory-maps it.
- **The build needs GCC 16 and `-freflection`.** The config, action and show registries
  are built from P2996 static reflection. Every `.so` and the loader must be built by the
  same toolchain and flags.

| Component | Today | Moves to |
|---|---|---|
| Interface map, ARP/ND, hardware threads | `Global` | `nbr` (with `core`) |
| ThreadPool, TimeManager, ControlScheduler | `Global` | `core` |
| VRF map and `VirtualRouter` | `Global` | `core` (VRF shell) + `rib` (RIB) |
| EIGRP / OSPF / BGP objects | `VirtualRouter`, `Global` | their own modules |
| EIGRP / OSPF / BGP registries and callbacks | in-tree | their own modules |
| Grammar tree, formats, sessions, journal | `main` + `CliEngine` | `mgmt` (= the manager) |
| Config commit (write path) | `Executor` | `mgmt` parses, owner applies |
| Running config | serializer over live registries | serializer over the journal |

---

## System Overview

```
                    ┌──────────────────────────────────────────────┐
                    │ mgmt  (VirtualRouterExec, single-threaded)   │
                    │  epoll loop · CLI/console/web/REST sessions  │
                    │  Commands.bin (grammar + format index)       │
                    │  dispatch tables · config journal            │
                    │  segment owner · module supervisor           │
                    └───────┬───────────┬───────────┬──────────────┘
                    spawn,  │           │           │  spawn
                    argv,fd │           │           │
              ┌─────────────▼──┐  ┌─────▼──────┐  ┌─▼────────────┐
              │ vr-modhost     │  │ vr-modhost │  │ vr-modhost   │
              │  dlopen        │  │            │  │              │
              │ ┌────────────┐ │  │ ┌────────┐ │  │ ┌──────────┐ │
              │ │ core.so    │ │  │ │ eigrp  │ │  │ │ ospf     │ │
              │ │ nbr · rib  │ │  │ │        │ │  │ │          │ │
              │ │ policy     │ │  │ │        │ │  │ │          │ │
              │ └────────────┘ │  │ └────────┘ │  │ └──────────┘ │
              └───┬────────┬───┘  └────┬───────┘  └──────┬───────┘
                  │        │           │                 │
   control socket │        │  config heap (shared memory)│
   (SEQPACKET)    │        └───────────┴─────────────────┘
                  │             mirrors, read-only to mgmt
                  │
             pidfds + SIGCHLD in the manager's epoll set
```

Per-process memory:

| Segment | Owner (RW) | Readers | Contents |
|---|---|---|---|
| `vr.config.core` | `core` | manager, all modules | Global / Vrf / Interface / Policy mirrors, schema headers |
| `vr.config.eigrp` | `eigrp` | manager | EIGRP mirrors, published enum/tuple keys |
| `vr.config.<mod>` | each module | manager | that module's mirrors |
| `vr.journal` | manager | manager (modules during replay) | accepted token programs |
| `vr.ring.<a>.<b>` | producer | consumer | data-plane rings (packets, routes, events) |

Modules other than `core` get one control socket to the manager and no direct sockets
between each other. Everything else is a ring or a mirror.

The manager knows nothing about a module beyond its manifest and what the module
publishes after `vr_module_init`. It never links a protocol's `.cpp`.

---

## 1. The Manager Process

**Purpose**

- Supervise module processes and own their lifetimes.
- Parse every command line and resolve it to an owner.
- Own all human I/O: console, sessions, web, REST, config journal.
- Own the config heap's lifecycle: create segments, map them, hand fds to children,
  validate and navigate their contents.
- Keep the system's ordering: a config change is applied in journal order, one at a
  time, across modules.

**Design Decision**

The manager is one thread running one event loop:

```
epoll set:   stdin/console fds, web/REST listeners, per-module control fds,
             pidfds (module death), timerfd, signalfd (SIGCHLD, SIGTERM, SIGINT)
timer heap:  absolute deadlines, one timerfd armed to the earliest
queues:      per-session outbound writes; per-module outbound messages
state:       sessions, pending requests (correlation id → continuation),
             module table (state, manifest, segment, socket, pidfd, fd)
```

`CliSession::handleInput` stops being a blocking read-execute-print loop. It becomes a
state machine fed by the event loop. The first cut keeps the existing blocking shape and
adds `mgmt::await(reply)` — a helper that runs the event loop until a correlation id
completes. That keeps sessions readable at the cost of re-entrancy (Ctrl-C during a
streamed show, a second session interleaving). Milestone 6 replaces it with explicit
continuations.

Rejected alternatives:

- *A manager thread pool for show rendering and config apply:* the manager is the
  ordering authority; more threads means the ordering moves into locks, and every lock is
  a fork hazard. The only thing that would benefit is show text assembly, which is cheap
  (Section 9).
- *Manager blocking on a module reply:* with one session it is harmless; with a web
  session and a CLI session it deadlocks behind a slow module. `await` is re-entrant.
- *Keeping the manager multi-threaded and forking a helper for each module:* the helper
  inherits a process that has already started threads, which is exactly the state
  `PROCESS_ISOLATION.md` rejects.

**Invariants**

- Exactly one thread ever calls `epoll_wait`, reads a module fd, or writes the journal.
- No operation issued by the manager blocks on a module. Requests carry a correlation id
  and complete through the loop.
- A config change is journaled only after the owning module reports success, and before
  the next change is dispatched.
- The manager never writes a module's segment. Modules' segments are mapped
  `PROT_READ` in the manager.
- The manager holds no live registry object. `cli::Context` carries a scope handle
  (Section 8).

---

## 2. Module Processes and the Loader Stub

**Purpose**

- Turn a `.so` into a process with a clean address space, its own crash log, its own
  fds, and its own `Global`-shaped runtime.
- Give the manager a uniform way to discover, start, stop and restart a module.

**Design Decision**

A module is not a process by itself. The manager spawns a small executable, `vr-modhost`,
once per module:

```
vr-modhost --module /usr/lib/vr/eigrp.so \
           --control-fd 3 \
           --config-seg 4 --config-size 8388608 \
           --name eigrp --instance 0
```

`vr-modhost`:

1. Opens the control fd (already connected, passed as fd 3 by `posix_spawn` file
   actions).
2. Maps the config segment read-write at whatever address the kernel chooses. The heap is
   offset-based, so no fixed address is required.
3. `dlopen(path, RTLD_NOW | RTLD_LOCAL)`.
4. Calls `vr_module_abi_version()`, then `vr_module_entry(&host_api)`.
5. Runs the wrapper loop until the control socket sends `STOP` or `SIGTERM`.
6. `dlclose`s and exits.

Why spawn + `dlopen` instead of `fork` + `dlopen` in the child:

- The child gets a fresh address space. No copy-on-write pages of the manager's mapped
  `Commands.bin` (1.9 MB in the current build), no inherited malloc arenas, no inherited
  stdio locks, no inherited event loop state.
- The manager's own crash handler, its `RCU` thread registration, its open fds and its
  `Logger` state are not duplicated.
- The module can be built, versioned, packaged and upgraded independently — a `.so` with
  its own `RPATH` and its own dependency list.
- The cost is a process spawn, *estimate* 1–3 ms per module at boot, which is invisible.

`posix_spawn` (not bare `fork`) additionally lets the manager set the child's process
group, redirect stderr to a per-module log file, and close every fd except the ones it
passes, all without a window where a signal-handler-unsafe call runs in the child.

Rejected alternatives:

- *`fork` without exec, then `dlopen` in the child:* works only while the manager is
  single-threaded, and only if libc is happy after `fork` from a process that has mmapped
  a mapped command image and registered crash handlers. It saves ~2 ms and makes one class of bug
  possible forever.
- *`dlopen` in the manager, then `fork`:* the module's threads do not survive the fork, so
  every module would have to be single-threaded before the fork and re-started after. It
  also loads every module's code into the manager, defeating `RTLD_LOCAL`.
- *One binary that re-executes itself in a module mode:* possible, and it avoids a second
  artifact, but it reintroduces a link-time dependency from the module image on the whole
  router and makes per-module packaging harder. `vr-modhost` is ~200 lines and stays out
  of the way.

**Lifecycle state machine**

```
discovered → spawning → loaded → initialized → registered → starting → running
                                                                     │
      unloaded ← stopped ← draining ← stopping ←───────────────────────┘
                            ▲
                            └──── lost (crash / SIGKILL) → restart with backoff
```

- `loaded`: `dlopen` + ABI version check + capability check + schema hash check.
- `initialized`: `vr_module_init` returned; the module has created its config slot
  tables and declared its registries, command roots, actions and formats.
- `registered`: the manager accepted the declaration, built dispatch entries, and
  mapped the segment.
- `starting`: journal replay from empty state up to the journal head.
- `running`: accepts requests.
- `draining`: rejects new work, finishes in-flight requests, publishes a final mirror
  version.
- `stopped`: process exited cleanly; sockets closed.

Any state before `running` fails into `failed` with the reason reported to the CLI
(`show module eigrp` prints it) and to syslog.

**Invariants**

- A module never inherits an fd it was not explicitly given.
- A module process never links `main.cpp`, the CLI, the HTTP server, or another module.
- The manager can always distinguish "module is busy" from "module is dead" (pidfd fires
  on death; a heartbeat is a warning only).
- Restarting a module never restarts its peers.

---

## 3. The Module ABI

**Purpose**

- Define exactly what may cross the `.so` and process boundary, so the boundary stays
  auditable.
- Let the manager treat a module as a versioned, replaceable plugin rather than as the
  rest of the same program.

**Design Decision**

One header, `vr_module_api.h`, `extern "C"`, no exceptions across it:

- **POD structs and integer ids only.** No `std::`, no references, no enums narrower than
  `uint32_t` (ABI-ambiguous), no bitfields. Every struct starts with `uint32_t size` and
  the module may only read the fields it was compiled against up to that size.
- **Function-pointer tables, both directions.** The manager passes a `vr_host_t` of
  services; the module exports `vr_module_entry` which returns a `vr_module_t` of
  handlers.
- **Version and capabilities.** `VR_ABI_MAJOR` / `VR_ABI_MINOR`; the manager rejects a
  major mismatch and masks off capabilities it does not know. `VR_CAP_RINGS`,
  `VR_CAP_SHOW_STREAM`, `VR_CAP_PACKET_PUNT`, `VR_CAP_POST_MIRROR`, etc.
- **Schema hash.** The module reports `registry_schema_hash` = a hash over the
  `CONFIG_ID_LIST` order plus each owned registry's field count. The manager computes the
  same value from its headers (it compiles them for the grammar), so a mismatched module
  is refused at load rather than misbehaving later.
- **No allocation across the boundary.** Every buffer in a message is either owned by the
  sender for the duration of the call, or lives in the config heap.

The full header sketch is in [Appendix A](#appendix-a--abi-header-sketch).

**What does not cross**

| Thing | Why not | Instead |
|---|---|---|
| `core::Global`, `VirtualRouter`, `Interface*` | Different process | Handles + read-only snapshots |
| `config::Registry<Base>` objects | Contain `std::` containers, masks, callbacks | `(module, registry, slot, key)` scope |
| `show::Stat` trees | `std::string`, `std::vector`, `unique_ptr` | Rendered text over the control channel |
| `std::exception` | Unwinds across DSOs | `vr_result_t` codes + a message string |
| `typeid` comparisons | RTTI identity across DSOs is fragile | Registry id |
| `ProcessQueue` handles | Not meaningful in another process | Ring endpoints, owned locally |
| `Logger` singleton | Two copies would exist | Host log service |

**Invariants**

- A module that fails any load check is never `dlopen`ed past `vr_module_abi_version`.
- Every message is self-describing enough to be validated before use (Section 6).
- The ABI header is additive-only within a major version. Removing a field is a major
  bump and a coordinated rebuild.

---

## 4. Module Runtime — the Wrapper Library

**Purpose**

- Be the one place a module author writes: startup, config publication, command
  dispatch, show dispatch, timers, logging, the event loop.
- Let the protocol code that exists today compile against the same names it uses now.

**Design Decision**

`libvrmodule.so` (or `libvrmodule.a` into each module) provides `namespace vr`:

```cpp
// vr/Module.hpp
namespace vr {

struct ModuleInfo
{
    const char* name;
    const char* version;
    std::span<const uint16_t> owns_registries;   // config::registryIdV<...>
    std::span<const char* const> command_roots;  // "router eigrp", "show ip eigrp"
    std::span<const char* const> format_prefixes;// "eigrp-"
    uint32_t config_bytes;
};

class Module
{
public:
    virtual ~Module() = default;

    virtual void onInit(Ctx&) = 0;                 // publish schema, bind registries
    virtual void onStart(Ctx&) = 0;                // after journal replay
    virtual void onStop(Ctx&) = 0;

    virtual bool onValidate(Ctx&, const ConfigOp&) { return true; }
    virtual bool onApply(Ctx&, const ConfigOp&) = 0;   // commitOneTuple in here
    virtual void onShow(Ctx&, const ShowRequest&, ShowWriter&) = 0;
    virtual void onAction(Ctx&, const ActionInvocation&) = 0;
    virtual void onCommand(Ctx&, const CommandInvocation&) = 0;
};

} // namespace vr
```

A module's entire entry point:

```cpp
// eigrp/Entry.cpp
struct EigrpModule : vr::Module
{
    void onInit(vr::Ctx& ctx) override
    {
        ctx.publish<config::EigrpRegistry>();
        ctx.publish<config::EigrpNamedRegistry>();
        ctx.publish<config::EigrpInterfaceRegistry>();
        ctx.publish<config::EigrpNeighborRegistry>();
    }

    bool onApply(vr::Ctx& ctx, const vr::ConfigOp& op) override
    {
        return cli::execution::applyTokenProgram(op);   // the existing commit path
    }

    void onShow(vr::Ctx& ctx, const vr::ShowRequest& req, vr::ShowWriter& out) override
    {
        cli::execution::renderShow(req, out);           // the existing tryShowOn path
    }
};

VR_MODULE(EigrpModule, "eigrp", "1.0");
```

**Config publication.** `ctx.publish<T>()` walks the registry's fields with the existing
reflection (`refl::fieldCount<T>`, `FieldTypeAt<T, I>`) and emits a schema descriptor and
a value writer per field kind. It is the mirror image of `utils::visitOne<T>` and reuses
the same field classifiers:

| Field kind | Mirror encoding |
|---|---|
| `AtomicField<T>` | inline value or `INHERIT` marker |
| `OptionalAtomicField<T>` | presence byte + value |
| `ValueField<T>` | inline value |
| `OwnedListField<T, K, H>` | child slot table, key blob, entries by insertion order |
| tuple-schema `ValueField<T>` | nested record with member ordinals |
| `EnumBitMap<E>` | 64-bit word |
| enums | `uint16_t` + published key table |
| strings | offset + length into the arena |
| `IPAddress` / prefixes / `Mac` / `InterfaceKey` | fixed-size inline encoding |

Publication is dirty-driven: `ctx.markDirty<T>(slot, ordinal)` is called by the
registry's commit wrapper, and the loop re-encodes only dirty fields and bumps the scope
version once per batch with a release store.

**Single-threaded execution.** Protocol code calls `ProcessQueue::post`,
`postAfter`, `waitIdle`, `waitScheduled`. Inside a module those names are provided by
`vr::Queue`, whose implementation is a deque plus a deadline list drained inline by the
module loop. Same API, same ordering, no threads, no atomics. `core::ControlScheduler`
and `core::ThreadPool` are therefore not linked into a protocol module at all — this is
a real simplification, not a translation layer. The porting rule is: inside a module,
`#include <vr/Queue.hpp>` provides `core::ProcessQueue` and `core::ControlScheduler`-
compatible types.

**The loop.**

```cpp
void vr::run(Module& m)
{
    while (!stopping())
    {
        const int timeout = millisUntilNextDeadline();     // -1 if none
        poll(controlFd, timeout);                          // or epoll on rings too

        drainControlMessages(m);                           // requests, journal replay
        drainInlineQueues(m);                              // vr::Queue
        runDueTimers(m);

        if (mirrorDirty())
        {
            publishMirrors(m);                             // seqlock bump, one membar
        }
    }
}
```

**Host services provided to a module** (`vr_host_t`):

| Service | What it does |
|---|---|
| `alloc` / `reserve` | config-heap allocation, offset handles |
| `log` | structured log to the manager's sink |
| `now` / `monotonic` | one clock, so timers agree with the journal |
| `send` / `call` | control messages to the manager |
| `ring_open` | map a ring endpoint the manager created |
| `interface_snapshot` | read-only RCU interface snapshot |
| `route_add` / `route_del` / `route_watch` | RIB operations on the `rib` module |
| `punt_subscribe` / `tx` | packet rings with `fwd` |
| `config_lookup` | read another module's mirror (policy, interfaces) |
| `journal_append` | request journaling (manager journals on success anyway) |

**Invariants**

- A module never creates a thread. If it needs concurrency, it asks the manager for a
  ring to a module that has threads.
- Every mirror write happens between two version bumps in the same loop iteration, so a
  reader never sees a half-applied batch.
- A module's handlers run to completion; no handler may block on the manager (the
  manager is servicing that same call).

---

## 5. IPC — Control Channels and Rings

**Purpose**

- One reliable, ordered, low-ceremony channel for control traffic: commands, config
  results, show text, journal replay, lifecycle.
- A separate mechanism for high-rate data that cannot afford a syscall per item.

**Design Decision**

**Control channel = `socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC)`.** One per
module, created before spawn, passed as fd 3. SEQPACKET preserves message boundaries, is
ordered, and supports `SCM_RIGHTS` for passing ring fds later.

Message envelope (fixed 64-byte header, then payload):

```
magic | abi | type | flags | corr_id | module_id | seq | payload_len | payload_crc
```

- `corr_id` correlates a reply with its request. The manager keeps
  `corr_id → continuation` in the module table.
- `seq` is per-channel, monotonic; a gap is a protocol violation and drops the channel.
- Payloads are POD serialized with a schema id, never raw structs with padding
  ambiguity: the wrapper provides `encode` / `decode` for the fixed catalog in
  [Appendix C](#appendix-c--message-catalog).
- Max payload 1 MiB. Show output larger than that is streamed as `SHOW_CHUNK` messages
  (Section 9).

**Data rings = SPSC shared-memory rings** for: packet punt, interface/adjacency events,
route notifications, and optionally show chunks. Ring metadata (head/tail/capacity/flags)
lives in the config heap segment's ring area; a futex word per ring wakes the consumer
only when it is sleeping.

Rejected alternatives:

- *D-Bus / gRPC / ZeroMQ:* a dependency, an IDL, and an allocation in the hot path for
  what is a couple of dozen fixed message types.
- *One ring for everything:* control messages need backpressure and correlation replies
  that a fire-and-forget SPSC ring does not provide without building a second protocol on
  top.
- *Pipes:* no message boundaries, no fd passing, and two syscalls per message.

**Ordering and backpressure**

- Per channel, strict FIFO. Config ops are additionally serialized globally by the
  manager (it dispatches the next only after the previous completes or fails).
- A bounded outbound queue per module. Control messages are never dropped: when the queue
  is full the manager stops reading new CLI lines from that session (session backpressure)
  rather than dropping a config op.
- Show chunks are the exception: on overflow the producer marks the reply `truncated`
  and the consumer prints `% output truncated`.

**Invariants**

- A module's replies arrive in request order.
- A config op's reply arrives before the next config op is dispatched.
- A ring never loses an item; a full ring is backpressure at the producer's next batch.
- No message contains a raw pointer or an offset into another segment.

---

## 6. Shared Memory — Segments, Arena, Config Heap

**Purpose**

- Give the manager a navigable, consistent, read-only view of every module's
  configuration without asking the module.
- Give modules a place to publish that view without locks, copies or a second schema
  language.

**Design Decision**

**Segment ownership.** The manager creates every segment as a `memfd_create` with
`MFD_CLOEXEC` off for the ones it hands out, `ftruncate` to the manifest's size, and maps
it. It passes the fd to the child; the child maps it RW. The manager maps module segments
RO and its own core segment RW. A segment is destroyed only after every process unmapped
it (refcount in the superblock, checked at module stop).

**Layout** (details in [Appendix E](#appendix-e--config-heap-layout-and-navigation-api)):

```
+--------------------------------------------------------------+ 0
| superblock: magic, version, size, refcount, generation,      |
|             schema_hash, epoch, ring area offset, arena off  |
+--------------------------------------------------------------+
| schema block: per registry id owned here                     |
|   field_count, field kinds, list key kind, tuple members,    |
|   enum key table, bitmap bit names, default value           |
+--------------------------------------------------------------+
| registry instance tables                                     |
|   per registry id: capacity, count, slot[]                   |
|     slot: version(seqlock), key offset/len, field[]          |
+--------------------------------------------------------------+
| arena: offset-addressed nodes, aligned 16                    |
+--------------------------------------------------------------+
| ring area: SPSC rings + futex words                          |
+--------------------------------------------------------------+
```

**Arena.**

- Every reference is a 64-bit handle: `offset (40 bits) | generation (24 bits)`. Freeing
  increments the generation, so a stale handle is rejected instead of aliasing a reused
  node.
- Allocator is a bump pointer plus size-class free lists (16/32/64/128/256/512/1K/4K
  bytes, larger via a best-fit heap region). No pointers, no fragmentation-sensitive
  general allocator. *Estimate*: a config change allocates 1–3 nodes, so a 4–16 MiB
  segment per module is generous.
- A node: `{ uint32 size, uint32 kind, uint32 gen, uint32 used }` then payload. Strings
  are `{ offset, len }`, never NUL-terminated assumptions.
- The allocator is single-writer by construction: only the owning module allocates in its
  segment; the manager only reads. The core segment inverts that (manager allocates,
  modules read).

**Publication protocol.**

Per registry slot there is a 64-bit `version` used as a seqlock.

- Writer: `version++` (odd = writing), write fields, `version++` (even) with a release
  store. One bump per published batch, not per field.
- Reader: read `version`; if odd, retry later; copy out what it needs; re-read `version`
  and retry if it changed. Since the manager is a reader for module segments, a
  retry-later path is always available.

Alternative considered: per-field atomics. Rejected — a multi-field command
(`network 10.0.0.0 0.0.0.255`) must be visible all at once to a reader, and seqlock gives
that for one store.

**Validation is mandatory.** The manager treats every module's segment as untrusted
bytes: every offset is bounds-checked against `size`, every length against the arena end,
every registry id against `registryCount`, every field ordinal against the published
`field_count`, every handle's generation against the node. A malformed mirror marks the
module `failed` and is never dereferenced. Without this, a module bug is a manager crash.

**What the mirror is and is not**

| It is | It is not |
|---|---|
| A read model for navigation, introspection, REST, debugging | The write path for config |
| A per-batch consistent snapshot | A log of changes |
| Small (config, not the RIB) | A place to put protocol state, stats or routes |
| Replaceable after a restart | Durable |

**Invariants**

- Exactly one process writes any given segment.
- A reader never observes a half-published batch.
- No raw pointer, `std::` type or vtable address is stored in a segment.
- Every read of a module segment is validated before use.

---

## 7. Configuration Ownership and Commit

**Purpose**

- Decide, for every one of the 30 registry ids, which process owns it.
- Make a config change atomic per command, ordered globally, and recoverable after a
  module crash.

**Design Decision**

**Ownership.** Every registry id has exactly one owning module, declared in the manifest
and enforced at load: two modules claiming the same id is a fatal configuration error.

- A list field's children belong to the same module as the list (so `InterfaceRegistry`
  and its nested `Nbr*` registries are one module; `EigrpRegistry` and everything nested
  under it are another).
- A masking chain never crosses modules. A child registry with a `setMask` parent is
  owned by the parent's owner. This is a load-time check.
- Shared policy registries (`StandardACL`, `ExtendedACL`, `PrefixList`, `RouteMap`) are
  owned by `policy`; every protocol reads them from the mirror, never writes them.

**Three stores, one truth each:**

| Store | Location | Written by | Authoritative for |
|---|---|---|---|
| Live registry | Module heap (C++ `Registry<Base>`) | Module | Runtime behavior, callbacks, validators |
| Journal | Manager memory + disk | Manager | Persistence, replay, running-config |
| Mirror | Shared memory | Module | Navigation, introspection, cross-module reads |

The journal records an *accepted token program*, not a resolved value: the node index of
the deepest token (the same provenance `deepestMember(members)->node.nodeIndex()` gives
today), the ordered tokens with their text, pattern and flags, and the scope handle it
applied to. That is enough to replay it without the grammar, and to render it back out.

**Commit pipeline.**

```
1. Manager parses (CliSession / ConfigLoader)                [existing tree walk]
2. Manager stages tokens into a scope-local group            [existing TupleStaging]
3. Manager picks the owner from the target registry id       [new dispatch]
4. Manager sends CONFIG_APPLY {scope, tokens[], flags, corr}
5. Owner decodes tokens with translateValue, fills the tuple,
   resolves the field with visitBound, calls setValueEntry,  [existing code]
   which runs validators, unset/mask logic, and CB callbacks
6. Owner marks the affected slots dirty
7. Owner replies CONFIG_RESULT {ok, errcode, message, provenance}
8. Manager: on ok, appends to the journal, notes the scope, msyncs;
            on failure, nothing was written and the CLI prints the message
9. Next loop iteration: owner publishes the mirror batch
```

Steps 5–6 are the same functions that run today; the only change is the process they run
in. This is deliberate: the callback lambdas in `EigrpRegistry.cpp` take
`routing::eigrp::Eigrp&`, which only exists in the EIGRP module.

Rejected alternatives:

- *Decode values in the manager and send typed values:* the manager would have to
  compile and instantiate every registry type it addresses, reimplement
  `translateValue` for every field kind, and publish enum/tuple/bitmap schemas for
  decoding. It also moves validation away from the object that owns the invariant.
- *Write the mirror directly and let the module poll it:* two writers to one field, and
  the module's callbacks need the value at the moment of the write, not a poll later.
- *Make the manager the single config store in shared memory and have modules read it:*
  every protocol field read becomes a validated shared-memory read with a version retry,
  and the live registry disappears — the whole registry layer would have to be rewritten
  as offset types.

**Ordering and transactions.**

- An individual command is atomic: validators and the field write happen inside the
  owner's handler, and a failure leaves the field untouched (today's `set()` contract).
- Across modules, the manager serializes: dispatch, await reply, journal, dispatch next.
- A startup-config or `rollback` that spans modules is therefore *ordered but not
  atomic*. A failure leaves earlier commands applied, which is today's behavior for the
  running config too. A two-phase commit (prepare all, then commit all) is possible later
  because every owner already separates validation from apply; it is not required for v1.
- Journal replay uses the same path in `starting` state with journaling and CLI output
  suppressed.

**Defaults, masks and `no`.**

- `no <field>` becomes the same token program with `negate = true`; the owner resolves
  the field and calls `unset()` exactly as today.
- A masking chain is module-local, so `resolveParent` never crosses a boundary.
- The mirror publishes effective values (post-mask), plus a per-field state byte
  (`INHERIT` / `CANNED` / `UNSET`) so an introspecting reader can tell a local value from
  an inherited one. Running-config is generated from the journal, so it needs the state
  anyway — the same provenance drives both.

**Running config.** `registry/serializer/RunningConfig.cpp` today walks live registries
and rebuilds text from `commandIndex` provenance. Under the journal model it becomes a
walk of the journal: replay each accepted token program to text in order. This is
strictly simpler, and it also means `show running-config` works while a module is down.
The existing serializer stays for the transitional in-process milestone (Section 14).

**Invariants**

- A registry id has exactly one writer process.
- A rejected config op leaves no trace in the journal and no partial write in the
  registry.
- Journal order is apply order; replay from an empty module reproduces the same effective
  config.
- The manager never needs to read a module to answer a config question it has journaled.

---

## 8. Command Execution

**Purpose**

- Keep one grammar tree and one parser, while executing commands in the process that
  owns their effect.
- Replace the manager's raw pointers into live registries.

**Design Decision**

**One tree, build-time.** `Commands.bin` keeps housing the grammar plus the format index.
A new ledger, `VirtualRouter/modules.modules.json` (Appendix B), maps each module to its
grammar roots (`router eigrp`, `show ip eigrp`) and format prefixes (`eigrp-`). The
grammar compiler validates the ledger at build time: every declared root must exist in
the tree, and every config node's registry must be owned by exactly the module that
declares it (or by no module, for transitional roots). This keeps the compile-time
coupling — the compiler still needs the registry structs — while removing the runtime
coupling: the manager does not instantiate those types.

**Dispatch table.** At load, the manager builds:

```
configNode → registryId → moduleId
actionNode → actionGroup → moduleId
showNode   → formatHash → moduleId       (via the format prefix ledger)
traverseNode → registryId → moduleId
modeNode / keyword → mgmt                (tree-local, no config effect)
```

**Remote scopes.** `cli::Context` keeps its shape but changes its payload:

```cpp
struct Scope
{
    uint16_t module;    // owning module id
    uint16_t registry;  // config::registryIdV<T>
    uint32_t slot;      // index in the module's slot table
    uint64_t key;       // arena handle of the key blob (VRF name, AS number, interface key)
};

class Context
{
    // was: void* ctx; uint16_t ctxRegistry;
    Scope scope;
    // ...negate / defaulted / pendingCtxField unchanged
};
```

Anywhere the executor needs the live object — `visitBound`, `resolveParent`, `emplaceBack`,
`find`, `erase` — it becomes a request to the owner and a handle back. The manager keeps a
per-session `Scope` cache so `interface Gi1` followed by three commands is one traverse
and three applies, not four round-trips.

This is the largest refactor in the plan. It touches `Executor`, `ExecutorUtils`,
`TupleStaging`, `TreeNavigator`, `ShowExecutor` and `ActionExecutor`. The good news is
that the grammar already carries `regId` and field ordinal per node, so the *target* is
known at parse time; only the *object* moves.

**Command classes and their route:**

| Command shape | Example | Route |
|---|---|---|
| Config write | `ip address 10.0.0.1 255.255.255.0` | Target registry's owner (`nbr`) |
| Traverse (creates/finds scope) | `router eigrp 10` | Owner of the list field (`eigrp`) |
| Mode change | `interface Gi1` → interface mode | `mgmt` (prompt) + traverse (`nbr`) |
| Action | `clear ip eigrp neighbors` | Action group's owner |
| Show | `show ip eigrp neighbors` | Stat's owner (`eigrp`) |
| Pure keyword / help | `show ?`, `router eigrp ?` | `mgmt`, local, fast |

Help and completion stay entirely in the manager, which is why the tree must not be
split: `?` over the whole tree at every keystroke is already the hot path.

**Asynchrony.** The manager cannot block. A command's execution is a continuation:

```cpp
void Session::execute(std::span<Token> tokens)
{
    ParseResult pr = parse(tokens);                // local
    for (const Step& step : pr.steps)
    {
        switch (step.kind)
        {
        case Step::Local:  runLocal(step); break;                    // help, prompt
        case Step::Remote: await(send(step.owner, step.msg),         // config, show, action
                                 [step, this](const Reply& r) { finish(step, r); });
                           break;
        }
    }
}
```

The first implementation of `await` re-entrantly runs the event loop until the
correlation id completes. That preserves today's straight-line session code and is
sufficient for a single session. Multi-session interleaving, streaming show and Ctrl-C
cancellation need the continuation form; they are Milestone 6.

**Token program on the wire.** A `CONFIG_APPLY` carries the staged tokens:

```
token { uint32 node_hash; uint16 pattern; uint8 flags; uint32 enum_idx;
        uint32 reg_id; uint32 resolved_reg_id; uint16 len; char text[len]; }
```

The owner rebuilds `cli::Token`s from its own tree handle (same `Commands.bin`, mapped in
every process) and runs the existing staging/commit code. `flags` carries `negate`,
`defaulted`, `deferred_write`, `ambiguous_tuple`. Provenance travels as the deepest node
index, exactly as `commitOneTuple` computes it today.

**Invariants**

- Every config node in the tree has exactly one owning module, checked at build time.
- The manager never holds a pointer into a module's heap.
- A session's scope handle stays valid across a module restart only until the restart;
  `Session::onModuleLost` moves it back to the nearest surviving ancestor and prints a
  warning.
- A command that targets a `failed` module is refused with a specific message, not a
  generic failure.

---

## 9. Show and Formats

**Purpose**

- Let a module own its show formats, its stats and its rendering, without shipping the
  stats to the manager.
- Keep the manager's console, paging, and text filters working over a remote stream.

**Design Decision**

**Formats move with the module.** The build partitions the format set by the ledger's
prefixes. Each module's wrapper loads only the formats it owns (a filtered view over the
mapped image, no copy). The manager keeps the name→hash index for `?` completion and for
`show <prefix> ?`, which needs names only.

**Render in the module.** A `SHOW_REQUEST` carries:

```
format_hash, words[], scope, terminal_width, terminal_height, flags（color, json, xml, brief）
```

The module resolves the show exactly as `handleShow` does today — `tryShowOn<T>` checks
`ctx.scope.registry`, casts its local registry, checks `ContextType`, takes
`show::statOf(*derived)`, and calls `action::runShow(...)` with a sink that writes into
the reply. The `ShowWriter` abstraction is the only new piece: on the module side it
buffers or streams; on the manager side it is a console sink.

Rejected alternative — *publish stats into the mirror and render centrally:* stats are
`std::string`, `std::vector`, `unique_ptr`-holding trees (`show/ShowBuilder.hpp`), so
mirroring them means a second stat schema and a second reflection pass, and every show
would pay a publication cost whether or not anyone looks. Rendering in the module costs
only when a show runs.

**Streaming.** Output is chunked: `SHOW_CHUNK {corr, seq, bytes}` then `SHOW_END {corr,
status}`. The manager writes to the console as chunks arrive (so a 10,000-route `show ip
route` starts printing immediately), applies generic text transforms on the byte stream,
and can abort the sequence with `SHOW_CANCEL` on Ctrl-C. A module that finishes within
one message sends `SHOW_END` with the payload inline.

**Where filters run.**

| Filter | Runs in | Why |
|---|---|---|
| `include` / `exclude` / `begin` / `section` | Manager | Pure text; keeps modules off the hook |
| `json` / `xml` | Module | Needs the stat and the typed X-list |
| `brief` / `detail` / `count-only` | Module | Part of the format's variant selection |
| Paging (`--More--`) | Manager | Terminal state |

**Large lists and terminal size.** The module renders to the width it was given. The
manager passes the live terminal width on every request and re-requests on resize only
for a currently-streaming show (a rare event; otherwise the next show picks it up).

**Shows the manager owns.** `show version`, `show clock`, `show users`, `show module`
and `show running-config` are manager-local (the first three are manager state; the last
is journal-derived). `show interfaces` belongs to `nbr`, `show ip route` to `rib`.

**Invariants**

- A format is owned by exactly one module (or by `mgmt` for manager-local shows).
- The manager never depends on a stat's type to render it.
- A show against a `failed` module returns a specific error, not empty output.
- Chunking never reorders or loses human-visible bytes.

---

## 10. Shared Services — Interfaces, Packets, RIB, TCP, Policy

**Purpose**

- Decide what "shared" means once there is no shared address space.

**Design Decision**

| Service | Owner | Protocol modules consume |
|---|---|---|
| Interface state, ARP/ND, hardware | `nbr` | Read-only RCU snapshot + event ring |
| Packet RX/TX, punt demux | `fwd` | Punt ring per protocol, TX ring |
| RIB/FIB, route watches | `rib` | `route_add`/`route_del`/`route_watch` calls + notification ring |
| Kernel TCP | `tcp` | Connection handles + byte rings |
| ACLs, route maps, prefix lists | `policy` | Read-only mirror, change notifications |
| Key chains, credentials | `core` | `config_lookup` on the published mirror |
| Timers, thread pool | `core` | Local `vr::Queue` deadlines inside modules |
| CLI, web, REST, journal | `mgmt` | Control messages |

**Interfaces.** `Global::addInterface` and `Interface::attach` split: `nbr` owns the
`Interface` objects and the `InterfaceRegistry`; protocols receive an immutable snapshot
keyed by `InterfaceKey` (addresses, flags, MTU, state, counters that are read-only). A
change is a message on the event ring. Protocol code that holds `Interface*` (21 files in
`routing/`) moves to holding `InterfaceKey` and resolving through the snapshot. That is
mechanical but wide; it is why interfaces are Phase 5, not Phase 1.

**Packets.** `processing/Process.cpp` currently demuxes punted packets and calls
`handleIncomingPacket` by protocol. It becomes a per-protocol SPSC ring; `fwd` writes the
packet's bytes and metadata, the protocol's loop reads and dispatches locally. Egress
calls become TX ring entries.

**RIB.** `RoutingTable::addRoute(RibEntry*)` is an ownership handoff today. Across a
process it becomes `ROUTE_ADD` records on a ring; `addRoutes` batches map one-to-one, and
this also eliminates the silent drop past ~4096 in-flight posts noted in the RIB
investigation, since ring capacity is explicit backpressure. `RouteWatcher` callbacks
become notification-ring messages carrying the same `WatchId`.

**Policy.** Route maps and ACLs are read on every route decision, so they must not be
IPC. `policy` publishes them as a mirror; protocols keep a process-local decoded copy
rebuilt on a change notification. The decoded copy is protocol-private (EIGRP's route-map
evaluation already caches) and is refreshed, never read live over the boundary.

**TCP.** BGP and HTTP sit on `tcp`. Today it is kernel sockets with an epoll thread. It
becomes a module owning those fds; connection handles are 64-bit ids; data crosses on
byte rings. BGP's `TcpEngine` coupling is the first "does this really work across a
process" test and the reason `tcp` precedes `bgp` in the migration.

**Invariants**

- No protocol module dereferences another module's object, ever.
- A shared service's crash is survivable by its clients (they retry or degrade), except
  `tcp`, whose loss resets the sessions riding on it — stated plainly in Section 12.
- Interface state is immutable between snapshots.

---

## 11. The Module Set

The initial cut. The manifest is the source of truth; this table is the intent.

| Module | Artifact | Owns registries | Threads | Talks to |
|---|---|---|---|---|
| `mgmt` (manager) | `VirtualRouterExec` | — | 1 | all |
| `core` | `libvr_core.so` | Global, Vrf | pool + timers | all |
| `nbr` | `libvr_nbr.so` | Interface, Arp, Ndp, NdpBase, NdpEntry | 2 (RX/TX helper) | core, fwd, protocols |
| `fwd` | `libvr_fwd.so` | — | N (RX/TX queues) | nbr, rib, protocols |
| `rib` | `libvr_rib.so` | — | 1 | protocols, fwd |
| `tcp` | `libvr_tcp.so` | — | 1 | bgp, mgmt (HTTP) |
| `bgp` | `libvr_bgp.so` | Bgp, BgpTransportBase, BgpAfBase, BgpNeighbor, BgpNeighborSession, BgpAddressFamily, BgpAfVrf | 1 | rib, tcp, core |
| `ospf` | `libvr_ospf.so` | Ospf, OspfArea, OspfInterface, OspfGlobalInterface | 1 | rib, nbr, core |
| `eigrp` | `libvr_eigrp.so` | Eigrp, EigrpNeighbor, EigrpNamed, EigrpInterface | 1 | rib, nbr, core |
| `rip` | `libvr_rip.so` | — | 1 | rib, nbr, core |
| `policy` | `libvr_policy.so` | StandardACE, StandardACL, ExtendedACE, ExtendedACL, PrefixList, RouteMapSequenceBase, RouteMapSequence, RouteMap | 1 | all |
| `dhcp` | `libvr_dhcp.so` | — | 1 | nbr, tcp |

`mgmt` is not a `.so`: it is the supervisor and cannot be restartable by itself. Every
other row is a `.so` loaded by `vr-modhost`.

**Granularity rule.** One process per protocol (all instances inside), not per instance.
A code bug hits every instance of a protocol anyway, and per-instance processes multiply
handoffs without buying isolation. Per-instance isolation stays available later because
the ABI does not assume one instance per process.

---

## 12. Fault Handling and Restart

**Purpose**

- Define exactly what the operator sees when a module dies and what the system does about
  it.

**Design Decision**

**Detection.** `pidfd_open` at spawn, added to the manager's epoll set. `EPOLLIN` on the
pidfd is death. `EPOLLHUP` on the control socket is the same event. A missed heartbeat
(module loop stamps a counter every iteration) is a warning, not a kill, unless it
exceeds a configured budget **and** a request is outstanding — then `SIGKILL` and restart,
because a hung module holding the config queue stops everything.

**Policy:**

1. Mark the module `lost`. Every pending reply for it fails with `VR_ERR_MODULE_LOST`.
2. Any session scope inside it is invalidated (Section 8).
3. Restart with exponential backoff (100 ms, 200 ms, 400 ms, … capped at 30 s).
4. On the second consecutive crash within a window, mark `quarantined`: stay down,
   report the reason, and require `clear module <name>` to try again. A restart loop must
   not paper over a deterministic crash.
5. On success, replay the journal into the module before announcing `running`.
6. Dependants that lost a shared service (`tcp` for BGP) get the same `module lost`
   treatment and reconnect when it returns.

**What survives a module crash**

| State | Survives? | Because |
|---|---|---|
| Operator config | Yes | Journal, owned by the manager |
| Config of other modules | Yes | They never stopped |
| Neighbor sessions / adjacencies | No | Rebuilt by the protocol |
| RIB entries from that protocol | No | Withdrawn on session loss, re-learned |
| Forwarding | Yes | `fwd` is a separate module |
| CLI sessions | Yes unless they were scoped into the dead module | Manager-owned |
| Show output in flight | No | Fails with an error |

This is graceful-restart-class behavior, not NSR. Peers see the protocol reset. That is
the deliberate simplification relative to `PROCESS_ISOLATION.md`; the journal and the
scope/schema contract here are exactly what would later let a standby replay instead of a
cold restart.

**Manager crash.** Everything dies. The plan's answer is operational, not architectural:
`systemd` restarts the manager, which replays the journal from disk, and modules restart
from their own journals. A tiny watchdog (`vr-watchdog`) that only knows "manager pidfd
fired → restart it" closes the gap where `systemd` restart-on-exit is not aggressive
enough. Do not build a second manager.

**Invariants**

- A module death is never observed as a hang by the manager.
- Config acknowledged as applied is always recoverable from the journal.
- A module is never restarted into a different ABI or schema without a manager restart.
- The manager's own crash never corrupts the journal (append + `fsync` before ack).

---

## 13. Build, Packaging, ABI Policy

**Purpose**

- Give the split a target graph, and stop the two failure modes that bite every plugin
  system: duplicate runtime state and ABI drift.

**Design Decision**

**Target graph.**

```
libvrcore.so        types, utils, Logger, RCU, IPAddress, command/tree readers,
                    show/Formats + Interpreter, config registry machinery,
                    action registry machinery, vr/ wrapper (libvrmodule)
libvr_core.so       core module (Global/Vrf/timers/pool)
libvr_<protocol>.so protocol modules
vr-modhost          loader stub, links libvrcore + libvrmodule
VirtualRouterExec   manager, links libvrcore + libvrmodule
```

`libvrcore.so` is **shared, not static**. This is the single most important build
decision. `utils::Logger` is a singleton, `utils::RCU` has process-wide thread
registration, and `Commands.bin` readers hold pointers into one image. If each `.so`
statically linked its own copy of `core`, a module would have a second `Logger`, a second
RCU registry, and a second `Formats` object. Linking one shared `libvrcore.so` per
process is both correct and cheap.

**Flags.**

- `-fvisibility=hidden` everywhere; ABI entry points marked
  `__attribute__((visibility("default")))`.
- `-Wl,-z,defs` on every `.so` so an undefined symbol is a link error, not a load-time
  surprise.
- Same GCC 16, same `-freflection`, same flags for manager and modules; the ABI check
  records a build stamp (compiler, flag set, `VR_ABI_MINOR`) and refuses a mismatch.
- No `-fno-rtti`/`-fno-exceptions` divergence. Exceptions must not cross the boundary,
  but they may be used inside a module.
- `RPATH=$ORIGIN/../lib` so the install tree is relocatable.

**ODR and RTTI.** `typeid(D*)` comparisons across DSOs are only reliable when both sides
were linked against the same `libvrcore.so` and the type has default visibility. The
design removes the need for them: show dispatch keys on registry id, not `typeid`. Where
a `typeid` check survives (`tryShowOn`), it stays inside one module, where the type is
defined once.

**Commands.bin in modules.** Every process maps the same `Commands.bin`. A module's
wrapper:
- reads its grammar roots and translates node indices into its own handles;
- reads only the formats whose hash is in its prefix set;
- never modifies the image.

The image is generated once at build time by the manager's build, installed alongside
the modules, and version-stamped. A module whose image stamp does not match is refused.

**Packaging.** `vr-modules-<name>` packages install `.so` + manifest fragment; a
`modules.d/` directory is read by the manager at startup. Installation never touches the
manager's binary.

**Invariants**

- One copy of every process-wide singleton per process.
- A `.so` cannot load with an unresolved symbol.
- A module is refused if its ABI, schema hash, or image stamp disagrees with the manager.
- Building the manager alone still yields a working router with zero modules (it degrades
  to `show version` + help), which keeps the build bisectable.

---

## 14. Migration Path

Each phase is independently useful and testable with the existing `Internal_*` suites.
The sequencing deliberately keeps the seam *in-process* for three phases before any
process is forked, because the `Context`/scope refactor is the risky part, not the
sockets.

**Phase 0 — Freeze the seam (no behavior change).**
Land `vr_module_api.h`, `libvrmodule`, the manifest ledger, and an in-process transport
(`vr::Transport` with a direct-call backend) used by tests. The manager still owns
everything. *Done when:* a trivial `EchoModule` is loaded in-process by a unit test and
answers a `PING` and a `SHOW_REQUEST`.

**Phase 1 — Carve the first module in-process.**
Move the EIGRP registry `.cpp` (callbacks), appliers, actions and show handlers behind
`vr::Module`, still linked into the manager and still called directly. Replace `Global`'s
EIGRP entry points with `core`-module calls. The manager begins routing EIGRP commands
to the module through the *same* dispatch table it will use later. *Done when:*
`Internal_EigrpTest.*` passes with the test constructing the module through its API, and
`GeneratedCommandTest` round-trips EIGRP config unchanged.

**Phase 2 — Scope handles and the mirror.**
Introduce `Scope`, replace `Context::ctx` in `Executor`/`ExecutorUtils`/`TupleStaging`/
`TreeNavigator`/`ShowExecutor`, and add `ctx.publish<T>()` for the EIGRP registries. The
journal comes online for EIGRP config only. *Done when:* EIGRP config is navigable from
the manager through the mirror, `show running-config` for EIGRP is journal-derived, and
the mirror validator rejects a deliberately corrupted segment in a test.

**Phase 3 — First `.so`, still in-process.**
Build `libvr_eigrp.so`; the manager `dlopen`s it (no fork) and talks to it over the
in-process transport, then over a real socketpair in the same process. *Done when:* the
full suite passes with EIGRP loaded from a shared object, and an ABI/schema mismatch is
refused at load in a test.

**Phase 4 — First module process.**
`vr-modhost`, `posix_spawn`, pidfds, the control channel, and the lifecycle state machine.
EIGRP moves to its own process. *Done when:* CLI/config/show work end to end against a
separate EIGRP process, `SIGKILL`ing it is detected and reported, and a restart replays
the journal.

**Phase 5 — Split the shared services and remaining protocols.**
Order: `core` (threads, timers, VRF shell) → `nbr` (interfaces, ARP/ND) → `rib` → `tcp`
→ `bgp` → `ospf` → `rip` → `policy` → `fwd` → `dhcp`. Each split is the same recipe:
publish, route, move the `.cpp`, replace pointers with handles/snapshots. *Done when:*
every protocol runs in its own process and the manager links none of them.

**Phase 6 — Asynchronous sessions and streaming.**
Replace re-entrant `await` with continuations; stream shows; support multiple sessions,
web and REST against the module set; Ctrl-C cancellation. *Done when:* a slow module
cannot stall a second session, and `show ip route` starts printing before the module
finishes.

**Phase 7 — Fault handling and performance.**
Backoff, quarantine, dependency gating, watchdog, upgrade-by-restart. Measure and tune
segment sizes, chunk sizes, and ring depths. *Done when:* the Section 15 kill matrix
passes and the performance baselines are within the stated budgets.

**What stays until the end.** The grammar compiler, `Commands.bin`, the registry
*headers* (needed at build time by both manager and modules), and the JSON/XML show
formats all remain build-time artifacts. The runtime coupling is what disappears.

---

## 15. Validation

**Functional**

- Every existing `Internal_*` suite must pass at every phase. Phase 5's splits do not
  change test bodies; they change what the test fixture constructs.
- `GeneratedCommandTest` round-trip (load → serialize → diff) is the config-fidelity gate
  for the journal change. Its baseline (3432 refused / 688 dropped / 107 added as of the
  Oct 2026 work) must not regress.
- `vrlib` / FRR-topotest-shaped runs drive the real CLI, so they are the end-to-end gate
  for the whole command path.
- The live-CLI rig (in-process two-router + Docker run) validates EIGRP UP and OSPF FULL
  after each split.

**Boundary**

- `vr-abi-check` compares the manager's exported ABI version, per-module schema hashes,
  and the `Commands.bin` stamp. Run in CI and at every load.
- A corrupt-segment fuzz test feeds the manager's mirror validator random bytes, truncated
  offsets, and recycled generations; it must always reject, never crash.
- ASan/UBSan on both sides; a module built with ASan must not report on the manager's
  memory (they do not share any).

**Failure matrix (Phase 7)**

| Kill | Expect |
|---|---|
| `eigrp` mid-config | Config op fails cleanly, journal unchanged, restart replays |
| `eigrp` idle | Restart within 100 ms + replay, `show ip eigrp` works again |
| `rib` | Protocols' route calls fail, retry; forwarding unaffected |
| `fwd` | Traffic stops; control plane survives; restart resumes |
| `tcp` | BGP sessions reset; `bgp` reports module lost; both restart cleanly |
| `nbr` | Interfaces flap in every protocol; restart resettles |
| `mgmt` (manager) | Everything dies; systemd restart; journal intact |

**Performance baselines to take before Phase 3** (*estimate* targets, unmeasured):

| Metric | Today | Target after split |
|---|---|---|
| CLI keystroke → help (`?`) | measure | ≤ +1 ms (local parse only) |
| Simple config command latency | measure | ≤ +2 ms (one round trip) |
| `show ip route` (full table) first byte | measure | ≤ +5 ms |
| Idle CPU, 4 cores | measure (5 spinning workers) | ≤ 5% total |
| EIGRP adjacency up after boot | measure | ≤ +50 ms |
| Module restart to running | n/a | ≤ 150 ms + replay |

Take the "today" column with the existing binary before touching anything; several of
these will move in the *good* direction because the spinning `ThreadPool` workers leave
the manager.

---

## 16. Risks and Open Questions

| Risk | Severity | Mitigation |
|---|---|---|
| The `Context`/scope refactor touches every executor file | High | Phase 2 is dedicated to it; the seam is in-process and every `Internal_*` suite gates it |
| Show output semantics change when rendered remotely (width, colors, streaming) | Medium | Byte-level diff of `show` output against today's binary across the whole format set before Phase 3 ships |
| Journal-based running-config diverges from today's serializer | Medium | `GeneratedCommandTest` round-trip as the gate; keep the old serializer until parity |
| Module count vs. a 2–4 core box | Medium | One process per protocol, not per instance; `core` owns the only thread pool |
| A buggy module corrupts its segment | High | Manager maps it RO and validates every read; corruption marks the module failed, never the manager |
| Cross-module policy reads are hot | Medium | Decoded process-local copy rebuilt on change, not per-decision IPC |
| Startup ordering (policy before protocols, interfaces before protocols) | Medium | Manifest `depends_on`; replay after dependencies reach `running` |
| `.so` ABI drift across rebuilds | Medium | Build stamp + schema hash + major version gate; refuse, do not guess |
| Re-entrant `await` hides a re-entrancy bug | Medium | Milestone 6 continuations; temporary invariant: no show may touch session state mid-stream |
| Duplicate singletons if the core lib is linked twice | High | `libvrcore.so` shared, `-Wl,-z,defs`, a test that asserts one `Logger` instance per process |

Open questions to settle before Phase 4:

1. **Module granularity for multi-VRF.** One process per protocol, or one per (protocol,
   VRF)? The plan picks per-protocol; confirm against the deployment target.
2. **Where `fwd` lives.** In this model it is a module like any other; whether it should
   be the manager for latency reasons (no, by the single-threaded rule) or pinned to
   isolated cores (yes) is a tuning decision.
3. **Config journal on disk.** Reuse `StartupFiles` (the `-c` writable config), or a
   separate binary journal plus a generated running-config? The plan assumes both: binary
   journal for replay, text for the operator.
4. **Two-phase commit scope.** Per-command is enough for v1; decide whether a `rollback`
   or a multi-module startup config needs atomicity before shipping.
5. **Module trust.** Same UID, so the segment is not a security boundary — only a
   robustness boundary. Say so in the ops docs rather than pretending otherwise.
6. **Reload vs restart.** A `.so` cannot be replaced under a live process. Upgrades are
   per-module process restarts; decide whether that is acceptable for the target.

---

## Appendix A — ABI Header Sketch

```c
/* vr_module_api.h — the only thing that crosses a process boundary. */

#define VR_ABI_MAJOR 1u
#define VR_ABI_MINOR 0u

enum vr_result : uint32_t {
    VR_OK = 0, VR_ERR_ARG, VR_ERR_NO_MEM, VR_ERR_UNKNOWN,
    VR_ERR_MODULE_LOST, VR_ERR_REJECTED, VR_ERR_BUSY, VR_ERR_TIMEOUT
};

enum vr_cap : uint32_t {
    VR_CAP_RINGS         = 1u << 0,
    VR_CAP_SHOW_STREAM   = 1u << 1,
    VR_CAP_PACKET_PUNT   = 1u << 2,
    VR_CAP_POST_MIRROR   = 1u << 3,
    VR_CAP_ROUTE_WATCH   = 1u << 4
};

typedef struct { uint32_t size; } vr_header;

typedef struct {
    vr_header h;
    uint32_t major, minor;
    uint32_t capabilities;
    uint32_t schema_hash;      /* CONFIG_ID_LIST order + owned field counts */
    uint32_t image_stamp;      /* Commands.bin build stamp */
} vr_abi_info_t;

typedef struct { uint64_t handle; } vr_arena_ref_t;  /* offset:40 | gen:24 */

typedef struct {
    vr_header h;
    uint16_t module, registry;
    uint32_t slot;
    vr_arena_ref_t key;
} vr_scope_t;

/* --- host services ------------------------------------------------ */
typedef struct {
    vr_header h;
    void*    (*alloc)(void* host, uint64_t bytes);
    void     (*free)(void* host, vr_arena_ref_t ref);
    void*    (*resolve)(void* host, vr_arena_ref_t ref);   /* validated */
    vr_result(*send)(void* host, const void* msg, uint32_t len);
    vr_result(*call)(void* host, const void* msg, uint32_t len,
                     void* reply, uint32_t cap, uint32_t* used);
    uint64_t (*now_ns)(void* host);
    void     (*log)(void* host, uint32_t level, const char* msg);
    int      (*ring_open)(void* host, uint32_t ring_id, void** tx, void** rx);
    /* route / packet / interface / config_lookup as separate tables */
} vr_host_t;

/* --- module side --------------------------------------------------- */
typedef vr_result (*vr_handler_fn)(void* mod, const void* req, uint32_t len,
                                   void* reply, uint32_t cap, uint32_t* used);

typedef struct {
    vr_header h;
    vr_handler_fn on_init, on_start, on_stop;
    vr_handler_fn on_config, on_show, on_action, on_command, on_event;
} vr_module_t;

/* exported by every module */
uint32_t      vr_module_abi_version(void);
const vr_abi_info_t* vr_module_abi_info(void);
const vr_module_t*   vr_module_entry(const vr_host_t* host);
```

`vr_abi_info_t` is checked before `vr_module_entry`; a module is refused when `major`
differs, `schema_hash` differs, or `image_stamp` differs.

---

## Appendix B — Module Manifest

`/etc/vr/modules.d/10-eigrp.json` (the build also emits a merged
`VirtualRouter/modules.modules.json` for validation):

```json
{
  "name": "eigrp",
  "version": "1.0.0",
  "library": "libvr_eigrp.so",
  "abi_major": 1,
  "registries": ["Eigrp", "EigrpNeighbor", "EigrpNamed", "EigrpInterface"],
  "command_roots": ["router eigrp", "ip hello-interval eigrp",
                    "show ip eigrp", "clear ip eigrp"],
  "format_prefixes": ["eigrp-", "show-ip-eigrp"],
  "depends_on": ["core", "nbr", "rib"],
  "config_bytes": 8388608,
  "config_schema_hash": "0x51c3a90e",
  "restart": { "backoff_ms": 100, "max_backoff_ms": 30000,
               "quarantine_after": 2, "window_s": 60 },
  "log_level": "info"
}
```

Build-time validation, run by the grammar compiler:

- every `command_roots` entry resolves to a real subtree;
- every config node under those roots names a registry in `registries` (or a shared one
  the module only reads);
- every `format_prefixes` entry matches at least one format;
- no registry id appears in two manifests;
- `depends_on` is acyclic.

---

## Appendix C — Message Catalog

All messages carry the 64-byte envelope from Section 5.

| ID | Name | Direction | Payload | Reply |
|---|---|---|---|---|
| 0x01 | `HELLO` | mgmt→mod | ABI info | ABI info |
| 0x02 | `DECLARE` | mod→mgmt | manifest echo, schema hash | `DECLARE_ACK` |
| 0x10 | `CONFIG_APPLY` | mgmt→mod | scope, token program | `CONFIG_RESULT` |
| 0x11 | `CONFIG_RESULT` | mod→mgmt | ok/err, message, provenance | — |
| 0x12 | `CONFIG_REPLAY_BEGIN` | mgmt→mod | journal head, count | — |
| 0x13 | `CONFIG_REPLAY_END` | mgmt→mod | head | `REPLAY_RESULT` |
| 0x20 | `SCOPE_FIND` | mgmt→mod | registry, key blob | `SCOPE_RESULT` |
| 0x21 | `SCOPE_CREATE` | mgmt→mod | registry, key blob, parent | `SCOPE_RESULT` |
| 0x22 | `SCOPE_ERASE` | mgmt→mod | scope | `SCOPE_RESULT` |
| 0x23 | `SCOPE_LIST` | mgmt→mod | registry, cursor | `SCOPE_PAGE` |
| 0x30 | `SHOW_REQUEST` | mgmt→mod | format hash, words, scope, size, flags | `SHOW_CHUNK`*/`SHOW_END` |
| 0x31 | `SHOW_CHUNK` | mod→mgmt | bytes | — |
| 0x32 | `SHOW_END` | mod→mgmt | status, total bytes | — |
| 0x33 | `SHOW_CANCEL` | mgmt→mod | corr | — |
| 0x40 | `ACTION_INVOKE` | mgmt→mod | action group, args | `ACTION_RESULT` |
| 0x41 | `COMMAND_INVOKE` | mgmt→mod | raw token program | `COMMAND_RESULT` |
| 0x50 | `MODULE_STATE` | mod→mgmt | state, reason | — |
| 0x51 | `HEARTBEAT` | mod→mgmt | counter, deadline | — |
| 0x60 | `STOP` | mgmt→mod | drain timeout | `STOPPED` |
| 0x61 | `STOPPED` | mod→mgmt | final mirror version | — |
| 0x70 | `RING_OPEN` | mgmt→mod | ring id, role, fd via SCM_RIGHTS | `RING_ACK` |
| 0x7F | `ERROR` | both | code, text | — |

The token-program payload (0x10, 0x41) is the array from Section 8; the owner rebuilds
`cli::Token`s from the shared tree by node hash.

---

## Appendix D — Worked Walkthrough

### (a) `interface GigabitEthernet1`

1. Manager parses against the tree. The token is a `traverse` bound to
   `InterfaceRegistry`'s list field. Dispatch table: registry → `nbr`.
2. Manager sends `SCOPE_FIND{Interface, key="GigabitEthernet1"}`.
3. `nbr` looks the key up in its `OwnedListField`; not found → `SCOPE_CREATE` if the mode
   allows creation (it does). The slot is created, `Global::addInterface` equivalent
   runs, and the reply is
   `{module=nbr, registry=Interface, slot=17, key=0x…}`.
4. Manager stores the `Scope` on the session and switches the prompt. The interface
   object exists only in `nbr`.

### (b) `ip address 10.0.0.1 255.255.255.0`

1. Manager stages the three tokens (`ip address <A.B.C.D> <A.B.C.D>`), node hashes, flags.
2. Dispatch: the node's `regId` is `InterfaceRegistry` → `nbr` → `CONFIG_APPLY{scope=17,…}`.
3. `nbr` rebuilds `cli::Token`s, runs `commitOneTuple`: `visitBound` → `setValueEntry` on
   `ADDRESS`, which runs the field's validator, updates the atomic, and fires the CB that
   programs the interface.
4. `nbr` marks the slot dirty and replies ok with provenance (deepest node index).
5. Manager journals the token program, then the next loop iteration `nbr` publishes the
   mirror: slot 17's `ADDRESS` field re-encoded, `version` bumped twice.
6. A `show running-config` walk of the journal now contains the line; a `policy` module
   that wanted to know addresses reads the mirror.

### (c) `router eigrp 10`

1. Traverse bound to `EigrpRegistry`'s list → dispatch to `eigrp`.
2. `SCOPE_CREATE{Eigrp, key=10}` → `eigrp` creates the `EigrpRegistry` slot and, via the
   applier, the `routing::eigrp::Eigrp` object bound as its `Context`.
3. Reply carries the scope. Subsequent lines in the mode are applied to that scope.
4. `router eigrp 10` is journaled as a traverse so replay recreates the process.

### (d) `network 10.0.0.0`

1. Config write into `EigrpRegistry` → `CONFIG_APPLY`.
2. `eigrp` runs the existing commit path; the CB calls `enqueueSetNetwork(...)`, which
   posts onto the module's inline `vr::Queue`.
3. The reply is sent before the protocol has acted — the config write succeeded, the
   protocol effect is asynchronous (as it is today).
4. The module's next loop iteration drains the queue, updates topology, and sends route
   adds to `rib`.

### (e) `show ip eigrp neighbors`

1. Manager resolves the format hash and the word hashes; the format is in `eigrp`'s
   prefix set → dispatch to `eigrp`.
2. `SHOW_REQUEST{format, words, scope=…, width=120, flags=color}`.
3. `eigrp` runs `handleShow` locally: `tryShowOn<EigrpRegistry>` checks the scope's
   registry, casts the local registry, checks `ContextType`, takes
   `show::statOf(*derived)`, and renders through `action::runShow` into a `ShowWriter`.
4. Output streams back in 8 KiB chunks; the manager writes it to the console and pages.

### (f) `show running-config`

1. Manager-local: no module is contacted.
2. The journal is replayed to text in order (each accepted token program rendered).
3. A module being down does not affect the output.

---

## Appendix E — Config Heap Layout and Navigation API

Superblock:

```c
typedef struct {
    uint32_t magic;          /* 'VRCG' */
    uint32_t version;
    uint32_t size;
    uint32_t refcount;       /* processes mapped */
    uint64_t generation;
    uint32_t schema_hash;
    uint64_t epoch;          /* publication batch */
    uint32_t schema_off, slot_tables_off, arena_off, ring_off;
    uint32_t arena_bytes, ring_bytes;
} vr_seg_super_t;
```

Registry instance table:

```c
typedef struct {
    uint16_t registry;       /* config::registryIdV */
    uint16_t field_count;
    uint32_t capacity, count;
    uint32_t key_kind;       /* string / u32 / InterfaceKey / tuple */
    uint64_t slots_off;      /* vr_slot_t[capacity] */
} vr_registry_table_t;

typedef struct {
    uint64_t version;        /* seqlock: odd = publishing */
    uint32_t state;          /* 0=absent 1=present */
    vr_arena_ref_t key;
    uint64_t fields_off;     /* vr_field_t[field_count] */
} vr_slot_t;

typedef struct {
    uint32_t kind;           /* INLINE / STRING / LIST / TUPLE / BITMAP / ENUM */
    uint32_t state;          /* INHERIT / CANNED / UNSET */
    union { int64_t i; uint64_t u; double d; };
    vr_arena_ref_t ref;      /* payload for STRING/LIST/TUPLE */
} vr_field_t;
```

Navigation API (manager side, `libvrmodule`):

```c
vr_result vr_cfg_root(uint16_t module, vr_scope_t* out);
vr_result vr_cfg_children(vr_scope_t parent, uint32_t cursor, vr_scope_t* out);
vr_result vr_cfg_by_key(uint16_t module, uint16_t registry,
                        const void* key, uint32_t key_len, vr_scope_t* out);
vr_result vr_cfg_field(vr_scope_t scope, uint16_t ordinal, vr_field_t* out);
vr_result vr_cfg_string(vr_scope_t scope, vr_field_t, const char** p, uint32_t* len);
vr_result vr_cfg_list(vr_scope_t scope, uint16_t ordinal, uint32_t* count);
```

Every call returns `VR_ERR_REJECTED` on a stale generation, a bad offset, an ordinal past
`field_count`, or an unknown registry id. None of them can be made to dereference a bad
pointer.

Reading a scope is a loop:

```
v1 = slot->version;
if (v1 & 1) { retry later; }
copy fields;
v2 = slot->version;
if (v1 != v2) { retry; }
```

Because the manager is single-threaded, "retry later" is a resume point in the session
state machine, not a spin.
