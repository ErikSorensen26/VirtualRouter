# VirtualRouter — Process Isolation & Non-Stop Routing

Proposed architecture for splitting the router into isolated processes with
non-stop routing (NSR) across every routing and forwarding service, minimal
context switching, and correct operation on 2–4 cores. This is a future design;
nothing here is implemented. Statements about the current code were checked
against the source on 2026-10-05; cost figures marked *estimate* are unmeasured.

---

## Table of Contents

- [Design Philosophy](#design-philosophy)
- [Subsystem Architecture](#subsystem-architecture)

---

## Design Philosophy

> **A service crash is invisible to neighbours.**
>
> Constraint context: NSR means no session, adjacency, or forwarding disruption when a control-plane process dies. Graceful restart is not sufficient: with GR the neighbour knows you restarted and holds routes on your behalf; with NSR it never finds out. That requires every byte of protocol and session state to survive the death of the process that owns it.
>
> Mechanism: State lives outside the process. Each service's heap is a memory segment held by the supervisor; the process is a disposable worker attached to it. A hot standby has the same segment mapped and takes over by rolling back the last uncommitted batch and replaying its inputs. No state is copied or replicated on the hot path. Trade-off: every write to service state pays a page-granular undo cost (see Decision: Page-granular undo), and the whole design depends on that cost being acceptable.
>
> Status: This is a foundational invariant and not a tunable optimization.

> **No service is a single point of failure for another.**
>
> Constraint context: Bundling protocols, or letting one shared service take down its clients, turns one bug into a router-wide outage. The RIB, the TCP service, and the forwarder are shared by every protocol, so their failure must not be fatal to anything that depends on them.
>
> Mechanism: One process per protocol. Services communicate only through rings in shared memory; a producer whose consumer is dead keeps running and its messages wait in the ring until the consumer's standby takes over. There is no central dispatcher or event manager process: core arbitration is a word in shared memory. Trade-off: every interaction that is a function call today becomes a ring message, and every process boundary on a hot path costs context switches (see Subsystem 2).
>
> Status: This is a foundational invariant and not a tunable optimization.

> **Context switches happen only where the design says they happen.**
>
> Constraint context: A process switch costs the switch itself plus cache and TLB refill for the incoming process. Today, switching from OSPF work to BGP work is a function call on the same worker thread; any split into processes adds switches where work crosses a boundary. They cannot be eliminated, so they must be bounded and predictable.
>
> Mechanism: Core leases (Subsystem 2) keep exactly one router thread runnable per pool core, so the kernel never chooses between router threads and never preempts one for another. A switch happens only at a lease handoff, only at a batch boundary, and never while a single process has work. Pool cores are isolated so that handoffs are the only switches. Trade-off: work queued for a non-running process waits up to one batch budget.
>
> Status: This is a foundational invariant and not a tunable optimization.

> **The design runs on 2 cores and scales up without changing shape.**
>
> Constraint context: The router must run on small machines (2–4 cores) as well as large ones. Designs that dedicate a core per service or busy-poll unconditionally do not fit.
>
> Mechanism: The control plane runs on a pool of cores the operator assigns; every control process can run on every pool core. The forwarder polls adaptively and sleeps when idle. Nothing in the design depends on core count except throughput. Trade-off: on a 1-core pool, every cross-process hop is a switch.
>
> Status: This is a foundational invariant and not a tunable optimization.

> **The existing actor model is kept, not replaced.**
>
> Constraint context: ControlScheduler and ProcessQueue already give every protocol a lock-free, serialized execution model, and every protocol is written against it. Replacing it would mean rewriting every protocol.
>
> Mechanism: ControlScheduler and ProcessQueue are unchanged inside each process. What changes is the layer beneath them (the ThreadPool workers become lease-aware and sleep instead of spinning; TimeManager's thread is removed) and the six points where protocols reach outside their own queues (Subsystem 9).
>
> Status: This is a foundational invariant and not a tunable optimization.

---

## Subsystem Architecture

### Current Baseline

What the code does today, which this design builds on:

- **M:N actor scheduling.** Every protocol instance, RIB address family, and interface timer is a serialized `ProcessQueue` (`core/ControlScheduler.h`). All of them multiplex over one `ThreadPool` (`core/ThreadPool.hpp`). Moving from one queue's work to another's is a function call.
- **Workers never sleep.** `ThreadPool::workerLoop` spins on `_mm_pause` when the ring is empty. With `threadPoolCoreCount = 5`, five threads burn 100% CPU even when the router is idle. On a 2–4 core machine they outnumber the cores, so CFS has to time-slice them (involuntary switches; *unmeasured*, check with `pidstat -w -t -p <pid> 1`).
- **One timer thread.** `TimeManager` runs its own thread, which sleeps until the next deadline, wakes, and posts the callback to the pool: an extra wake per timer.
- **Kernel TCP.** `TcpEngine` sits on kernel `SOCK_STREAM` sockets with epoll. The kernel owns sequence numbers, retransmit queues and windows.
- **RCU FIB.** `Fib` and `LpcTrie` update slots in place with atomic stores and defer frees through `RCU::retire`; they are not path-copy structures.
- **No mutable statics** in `routing/` or `core/`.

### System Overview

```
supervisor ── holds memfds + socket fd dups, watches pidfds, watchdog, promotion
   └─ zygote ── pristine, single-threaded, reserves VA windows, forks with CLONE_PARENT
        ├─ fwd     AF_XDP adaptive poll, FIB + adjacency lookup (cross-process RCU),
        │          punt demux by protocol, BFD, periodic TX
        ├─ nbr     ARP/ND, netlink/HardwareManager; publishes adjacency + interface tables
        ├─ tcp     TcpEngine on kernel sockets; byte rings per connection
        ├─ rib     RIB + RouteWatcher; publishes the FIB to fwd
        ├─ bgp     ┐
        ├─ ospf    │ one process per protocol, all instances of that protocol inside,
        ├─ ospfv3  │ each with a hot standby
        ├─ eigrp   │
        ├─ rip     ┘
        └─ mgmt    CLI, web, config journal
```

Core layout:

| Cores | fwd | Control pool | Notes |
|---|---|---|---|
| 2 | core 0, adaptive poll | core 1 | Every control process leases the one pool core. |
| 3 | core 0 | cores 1–2 | |
| 4 | cores 0–1 (or 0) | cores 2–3 (or 1–3) | |
| N | `rxThreadPool` / `txThreadPool` as today | the rest | |

mgmt runs in the pool with a low weight. The supervisor is tiny and runs under CFS on any core.

Pool cores are isolated on the kernel command line. Example for a 4-core box with cores 2–3 as the pool:

```
isolcpus=2,3 nohz_full=2,3 rcu_nocbs=2,3 irqaffinity=0,1
```

- `isolcpus` removes the cores from load balancing, so every worker is pinned explicitly.
- `nohz_full` stops the scheduler tick while one task is runnable.
- `rcu_nocbs` moves RCU callbacks off the pool.
- `irqaffinity` steers interrupts away. Interrupts are not switches, but they pollute the cache.

With these settings, a lone runnable thread on a pool core keeps the CPU for as long as it has work. Verify with `perf stat -e context-switches -C 2,3`: the count must equal the lease handoffs.

---

### 1. Supervisor & Zygote

**Purpose**

- Owns everything that has to outlive a service: segment memfds, duplicates of every TCP socket fd, and the pidfds of every process.
- Detects deaths and hangs and performs promotions.
- Cannot be merged into a service, because its whole job is to survive that service's death. Cannot be merged with the zygote, because anything the supervisor holds would be inherited by every forked child.

**Design Decision**

The supervisor starts first, then forks a zygote before it holds any fds. The zygote is single-threaded and never changes: it reserves fixed virtual address windows (`PROT_NONE`) for every segment, then forks services on request with `CLONE_PARENT`, so services are the supervisor's children. The supervisor passes each child only its own fds over `SCM_RIGHTS`. Restarts always fork from the zygote, never from a crashed process.

Rejected alternatives:
- *Supervisor forks services directly:* children inherit every fd the supervisor holds, so OSPF holds an fd that maps the RIB's segment writable.
- *fork+exec per service:* gives each process its own address layout, which breaks the fixed windows that let raw pointers work across processes.
- *Fork from a running multi-threaded process:* only the calling thread survives in the child, and locks other threads held (malloc arenas, scheduler mutexes) stay locked forever.

> **Decision: Fixed address windows**
>
> Constraint: Protocol state is full of raw pointers, `std::` containers, vtable pointers and function pointers. A standby must interpret the segment exactly as the active process did. Affects Supervisor & Zygote, State Segments, and every service.
>
> Mechanism: The zygote reserves every segment's address range before forking, so every child maps every segment at the same address. Raw pointers in a segment are valid in every process forked from that zygote.
>
> Trade-offs: All children share one address layout (no ASLR between them). Vtable and function pointers are only valid for the same binary at the same load address, so in-service software upgrade by promoting a standby running a new binary is not possible; upgrades need explicit state migration. Reversing this means converting all state to offset pointers.

**Invariants**

- The zygote holds no fds other than its supervisor channel, and has never created a thread.
- Every service is a child of the supervisor, which learns of its death through a pidfd within the same event loop iteration.
- Every TCP socket fd has a duplicate in the supervisor before the connection is announced to any protocol.
- If the supervisor crashes, nothing in a hot path notices. Its replacement re-adopts services with `pidfd_open` and collects their socket fds again with `pidfd_getfd`. A tcp crash during that window is the one case that is not covered.

---

### 2. Core Leases

**Purpose**

- Shares the control-plane core pool among all control processes, with a bounded and predictable number of context switches.
- Cannot be merged into the supervisor, because a central arbiter would add a switch to every handoff and become a single point of failure.

**Design Decision**

- Each control process has one worker per pool core, pinned to that core. This is the existing ThreadPool, sized to the pool and pinned.
- Each pool core has a **lease word** in shared memory naming the process that owns the core, with the holder's pid and a generation number. At most one router control thread is runnable per core; every other worker sleeps on its own futex.
- A process sets its **ready bit** when one of its queues goes IDLE→SCHEDULED. ControlScheduler's drain state machine already detects that transition.
- The lease holder drains its own process's ready queues using the existing drain loop. It gives up the core only when:
  - its process has no work left: the lease passes to the next ready process, preferring whichever ran most recently on this core so its cache is still warm; or
  - its budget (default 1 ms) runs out **and** another process is ready.
- **Handoff:** set the lease to the target, futex-wake the target's worker on this core, then futex-wait. That's exactly one switch, and the kernel has exactly one choice.
- **Producers never interrupt a busy core.** New work for a different process is picked up at the next batch boundary. A producer wakes a core only when that core is idle.
- **Idle cores** sleep with a timeout equal to the earliest published timer deadline across all processes. Each process publishes its next deadline in shared memory, and lease holders check deadlines at batch boundaries. TimeManager's thread is removed.

Rejected alternatives:
- *SCHED_FIFO plus a central event manager waking processes through epoll:* at least two switches per event (manager, then target), and the manager is a single point of failure. Under FIFO, a runaway thread starves its peers.
- *SCHED_DEADLINE budgets:* enforces time limits, but adds admission control and root-domain constraints to solve a starvation problem that only realtime classes create.
- *Each process schedules its own threads under CFS:* every message across processes wakes a thread, and the kernel time-slices freely, so switches are unbounded.
- *Dedicated cores per service:* doesn't fit on 2–4 cores and wastes idle cores.
- *Keep the spinning workers:* burns every pool core at 100%, and oversubscribes small machines.

> **Decision: Bounded switch rate**
>
> Constraint: Context switches between processes cannot be eliminated once services are separate processes; they have to be bounded. Affects Core Leases, Process Rings, and every control process.
>
> Mechanism: With one process ready there are zero switches. Under contention there's at most one switch per core per budget: about 1,000 per second per core at 1 ms. At an *estimated* 5 µs per switch including cache refill, that's under 0.5% of a core.
>
> Trade-offs: Work for a non-running process waits up to one budget. Raising the budget lowers the switch rate and raises latency. Reversing this means returning to kernel-scheduled threads, with unbounded switches.

**Context-switch accounting**

- **Compared to today:** more switches. The current single process has zero-cost handoffs between protocols. The one exception is the oversubscription caused by today's spinning workers on small machines, which step 1 of the migration removes without any process split.
- **Compared to other multi-process designs:** far fewer, for the reasons in the rejected alternatives above.
- **Where switches come from:** the number of process boundaries crossed per unit of work, not the scheduler. The busiest crossings are:
  - tcp → bgp: every received BGP message.
  - bgp → rib → bgp: route records in, watch notifications back.
  - ospf/eigrp → rib.

  On a 1–2 core pool during a full-table BGP load, expect the tcp → bgp → rib → bgp cycle about once per budget period.
- **Levers:**
  1. Budget size.
  2. Coalescing on both sides of every ring: one handoff carries a batch of messages, never a single one.
  3. Grouping fault domains: two services in one process have function-call handoffs but crash together. Ruled out for protocols; available as a deliberate trade for other pairs.

**Invariants**

- At most one router control thread is runnable per pool core at any time.
- A busy core is never interrupted by a producer.
- A lease held by a dead process is reclaimed when its pidfd fires. A lease held past `k × budget` while other processes are ready triggers the watchdog (Subsystem 5).
- No timer threads exist in control processes.

---

### 3. Process Rings

**Purpose**

- The only channel between processes. Packets, route records, notifications, config deltas and TCP bytes all cross process boundaries this way.
- Cannot be replaced by sockets or pipes, which cost a syscall per message.

**Design Decision**

- Single-producer/single-consumer rings in shared memory.
- The producer issues a futex wake only if the consumer has set its sleeping flag (the same `NEED_WAKEUP` pattern as AF_XDP).
- Under load there are no syscalls between processes; from idle, at most one wake per hop.
- A full ring is backpressure: the producer keeps the work in its own state and retries at its next batch.
- Readers see only committed data: producer indices are published at the producer's commit (Subsystem 4).

Rejected alternatives:
- *Unix sockets / pipes:* a syscall per message.
- *Reading another service's segment directly:* would expose uncommitted state.

**Invariants**

- Every ring has exactly one writing process and one reading process.
- Nothing past a producer's last committed index is visible to the consumer.
- A full ring never loses data. This also removes the class of bug behind today's silent `Rib::addRoute` drop.

---

### 4. State Segments & Commit

**Purpose**

- Makes service state survive the death of its process and keeps it consistent at the moment of death.
- Cannot live in the services themselves, because a dead process's memory is gone.

**Design Decision**

- **Whole heap in the segment.** Each service's malloc is replaced so that its entire heap, including every `std::` container, lives in a memfd segment held by the supervisor and mapped at its fixed address. Existing code runs unchanged.
- **Epoch commits.** A process commits when it becomes quiescent, which is when its last lease is released; lease release is already the batch boundary. A process that stays busy on several cores has its workers park at their next task boundary every epoch (default 5 ms), and the last one to park commits.
- **Outputs at commit.** TX packets, route records and notifications are written to rings during the batch but only published at commit.
- **Porting rule: no kernel resources in state.** fds are handed back to a standby at the same numbers through `dup2`, and epoll sets and timers are rebuilt on takeover. `Global`'s pointer is set from a root object in the segment.

> **Decision: Page-granular undo**
>
> Constraint: Consistent rollback of a partially executed batch, without porting every container to a logged structure. Affects State Segments, Standby & Promotion, and every service.
>
> Mechanism: Between commits, segment pages are read-only. The first write to a page in an epoch faults; the handler claims the page in an atomic bitmap (so two threads never save it twice), saves its pre-image to the undo area, and makes it writable. Commit publishes ring indices and input cursors with one release store, discards the pre-images, and makes dirty pages read-only again. No thread of the process is running at commit, so this causes no cross-core TLB flushes. Rollback restores the pre-images. An unlogged write cannot happen, and a stray write outside a batch faults.
>
> Trade-offs: *Estimated* a few µs per page touched for the first time in an epoch, and allocator metadata pages are touched in every epoch. This is the cost the whole design depends on, and it's measured in step 4 of the migration with a full BGP table. If it's too high, the measured hot structures (most likely BGP's RIB) move to explicit undo logging and are excluded from page protection. Reversing this means porting all state to logged containers.

> **Decision: FIB rollback in two phases**
>
> Constraint: fwd reads the FIB while rib changes it in place (`LpcTrie` atomic slot stores). Rolling back a rib batch must never show fwd a torn or freed node. Affects rib, fwd, and RCU.
>
> Mechanism: Memory retired through `RCU::retire` is freed only after commit. Rolling back the FIB area restores pointer words with aligned 8-byte atomic stores, waits one RCU grace period across fwd's threads, then restores everything else. `RCU.hpp` becomes cross-process, with fwd's quiescent counters in shared memory.
>
> Trade-offs: rib's rollback takes one grace period longer. Reversing this means making the FIB path-copy.

Rejected alternatives:
- *Undo-logged segment containers:* port every container, and an unlogged write is a silent bug that only a separate checker catches.
- *Shadow copy of the whole segment with asynchronous write-protect tracking:* no per-page signal, but doubles memory, which is too much for a full-table RIB.
- *Checkpoint only small state and rely on graceful restart:* neighbours notice the restart, so this is not NSR.

**Invariants**

- Every byte of a service's heap lives in its segment.
- After a crash at any instruction, the segment rolls back to the last commit, and nothing produced after that commit was visible to any other process.
- Memory retired through RCU is never freed before the batch that retired it commits.

---

### 5. Standby & Promotion

**Purpose**

- Turns the surviving segment into a running service again within milliseconds.
- Cannot be replaced by a cold restart, because a fresh process mapping a multi-GB segment takes about a million minor faults before it's usable.

**Design Decision**

- Each service has a standby that has the segment mapped read-only, page tables already populated, sleeping on a futex.
- **Promotion:** the supervisor confirms the active is dead (pidfd), or kills it and waits for the pidfd. The standby then takes the write lease (epoch number), restores the pre-images, re-acquires its fds, and replays from the committed input cursors.
- **Watchdog:** each service declares its maximum batch time. A lease held past that while other work is ready, or input waiting with no heartbeat progress, means SIGKILL and promotion. Long computations (a large SPF, full-table best-path) are split across batches.
- **Quarantine:** when the same input crashes the service twice, the generic layer identifies it by content hash, and the protocol decides what to do. BGP resets that one session; OSPF drops the LSA and the adjacency it came from, with a log. If a crash isn't tied to an input (timer-driven), the service cold-restarts with graceful restart as the last resort.

Rejected alternatives:
- *Replicating state to a standby via messages (classic NSR):* costs CPU on every state change and is a bug surface of its own.
- *Dropping the poisoned input silently:* the RIB then disagrees with the peer, and a dropped OSPF LSA is reflooded and crashes the service again.

Fault table:

| Failure | Response | Neighbours notice? |
|---|---|---|
| Service crash | Promote standby, roll back, replay | No |
| Service hang | Exceeded max batch time → SIGKILL → promote; BFD and periodic TX in fwd cover the gap | No |
| Same input crashes twice | Protocol-specific quarantine | One session or adjacency at most |
| Repeated crash not tied to an input | Cold restart with graceful restart | Yes; forwarding continues |
| rib crash | Protocols keep running, route messages queue in rings, FIB keeps forwarding | No |
| tcp crash | Sockets survive via the supervisor's duplicates; byte-counter recovery | No |
| fwd crash | Restart, re-attach to published FIB and adjacency tables | Traffic drops for a few ms |
| Supervisor crash | Restart, re-adopt, collect fds again | No, unless a second failure lands in that window |

**Invariants**

- The old active is confirmed dead before a standby gets write access.
- A promoted standby resumes from exactly the last commit.
- The same poisoned input never crash-loops a service more than twice.
- Management sessions (CLI, web) are the only state that does not survive. Committed config does.

---

### 6. fwd — Forwarder

**Purpose**

- Moves packets: AF_XDP RX/TX, FIB and adjacency lookup, punting control traffic, BFD.
- Cannot share a process with control services, because forwarding must continue through any control-plane failure.

**Design Decision**

- Holds almost no state of its own: it reads the FIB from rib's segment and the adjacency and interface tables from nbr's, all through cross-process RCU. A restart costs only rebuilding its AF_XDP sockets.
- **Adaptive poll:** busy-polls while traffic flows and drops to `waitEvent` when idle. `IngressBase::runLoop` already falls back this way.
- **Punt demux by protocol only** (EIGRP, OSPF 89, and so on), into that protocol process's ring. Choosing the instance stays inside the protocol, as `OspfProcess::handleIncomingPacket` already does today. Traffic to the router's own addresses on TCP ports gets `XDP_PASS`, so BGP's TCP stays in the kernel stack.
- **BFD and periodic transmit:** BFD runs entirely in fwd. Services register hello templates and intervals, and fwd keeps sending them. This covers a hung service until the watchdog fires.

Rejected alternatives:
- *Demuxing instances in fwd:* duplicates protocol logic in the forwarder.
- *BFD in the protocol processes:* a 150 ms detection time doesn't survive a hang.

**Invariants**

- fwd never blocks on a control process.
- FIB and adjacency tables survive an fwd restart.

---

### 7. tcp — Transport Service

**Purpose**

- Owns every kernel TCP socket, for BGP now and other TCP protocols later.
- Kept out of BGP by decision. With kernel sockets it has to be outside the protocol anyway: socket state lives in the kernel, and a socket closes when the last fd referencing it closes.

**Design Decision**

- TcpEngine runs as a single-threaded service, matching its existing design. Each connection gets an RX byte ring and a TX byte ring, plus a shared control ring for connect, listen, close and events. `Tcp` / `Connection` / `Listener` stay as the facade on the protocol side and write to rings.
- **RX:** `recvmsg` (two iovecs to handle wrap) writes straight into the RX ring, which survives a crash. On restart, `tcpi_bytes_received − SIOCINQ` is the stream offset the kernel has handed out; ring contents up to that offset are valid and get published.
- **TX:** send from the TX ring. On restart, `tcpi_bytes_acked + SIOCOUTQ` gives the resume offset.
- Each counter pair is read repeatedly until two passes agree, since packets can arrive between the two syscalls.
- A full RX ring stops the reads, which closes the TCP window, so ordinary TCP flow control is the backpressure. Rings are small (around 256 KB).
- Every accepted fd goes to the supervisor before the connection is announced. A crash in that window loses only a session that never reached OPEN.
- Socket softirq work lands on the core that runs tcp. Keep tcp's sockets off the pool cores, or accept that kernel work there.

Rejected alternatives:
- *TcpEngine inside BGP:* rejected by decision.
- *Peek, publish, then discard (`MSG_PEEK` + `MSG_TRUNC`):* two syscalls per read.
- *TCP_REPAIR:* kept as the fallback if the counters prove unreliable.

**Invariants**

- A BGP crash never closes a socket. Bytes the kernel has ACKed are in the RX ring after BGP's committed cursor.
- A tcp crash never closes a socket, and resumes RX and TX with no loss or duplication.
- To verify: how SYN and FIN affect the counters, at handshake and at close. Pin it down in a unit test before anything relies on it.

---

### 8. rib — Routing Information Base

**Purpose**

- Best-path selection across protocols, RouteWatcher subscriptions, and publishing the FIB.
- Separate from the protocols so that a protocol crash never corrupts the RIB, and a RIB crash never stops a protocol.

**Design Decision**

- The existing `RoutingTable` / `Rib` / `RouteWatcher` are unchanged inside the process.
- `addRoute(RibEntry*)` pointer handoff becomes route records on a ring; `addRoutes` batches map one-to-one.
- RouteWatcher callbacks become notifications on a ring back to the subscriber, keeping the same WatchIds.
- The FIB stays in rib's segment and is read by fwd through cross-process RCU (Decision: FIB rollback in two phases).

Rejected alternatives:
- *FIB download to fwd:* fwd would hold a second copy, and an fwd restart would need a full re-download.

**Invariants**

- The FIB keeps forwarding through a rib crash and promotion.
- Watch notifications resume after promotion with no gap, because pending notifications sit in committed rings.

---

### 9. Protocol Processes

**Purpose**

- bgp, ospf, ospfv3, eigrp, rip: one process each.
- Separate so that a bug in one protocol never takes down another.

**Design Decision**

- All instances of a protocol live in its process. The same binary also runs a single instance as its own process when isolation per instance is wanted.
- ControlScheduler and ProcessQueue are unchanged. Each process has its own `Global` holding only what it needs.
- The six coupling points become ring interfaces:

| Coupling today | Where | Becomes |
|---|---|---|
| Packet demux calls `handleIncomingPacket` directly | `processing/Process.cpp` (OSPF, EIGRP) | Punt ring per protocol process |
| `addRoute(RibEntry*)` ownership handoff | every protocol → `RoutingTable` | Route records on a ring |
| `RouteWatcher` callbacks on the RIB's queue | 12 sites in `AddressFamilyInstance.h`, 3 in OSPF ASBR | Notification ring with the same WatchIds |
| Direct egress calls | OSPF/EIGRP TX paths, `NeighborAf.h` | TX ring to fwd |
| `Interface*` held directly | 21 files in `routing/` | Read-only RCU interface snapshot from nbr plus an events ring |
| `Global` lookups | 11 files in `routing/` | Per-process `Global` |

Rejected alternatives:
- *All protocols in one process:* a single point of failure for every routing mechanism.
- *One process per instance by default:* more processes and more handoffs, while a code bug hits every instance of a protocol anyway.

**Invariants**

- A protocol process touches other processes only through rings and published RCU snapshots.
- No protocol process's crash affects any other protocol process.

---

### 10. nbr — Neighbour & Interface Service

**Purpose**

- ARP/ND resolution, netlink monitoring (today's `HardwareManager` thread), and interface state.
- Separate from fwd so that fwd stays stateless, and from rib so that adjacency churn never contends with route churn.

**Design Decision**

Publishes the adjacency and interface tables as RCU snapshots in its segment. fwd reads them for forwarding; protocols read the interface snapshot and receive interface events on a ring.

**Invariants**

- Adjacency and interface state survive an nbr crash and an fwd crash.

---

### 11. mgmt — Management

**Purpose**

- CLI, web, and the config journal.
- Separate so that a management crash never touches routing.

**Design Decision**

- Config commits go into a journal and are delivered as deltas on rings to the processes that own them. Each process holds the registries for what it owns. mgmt holds the full command tree for the CLI.
- Show commands send a request on a ring and get the answer in the owner's next batch.

**Invariants**

- Committed config survives any crash. Open CLI and web sessions do not.

---

### Migration Path

Each step is independently useful and testable with the existing Internal_* suites.

1. **No process split yet.** Replace `ThreadPool::workerLoop`'s spin with futex sleep, and replace TimeManager's thread with published deadlines. This fixes idle CPU burn and oversubscription on small machines today.
2. **Still one process.** Turn the six coupling points into in-process rings. This is the bulk of the work.
3. **Split into processes.** Zygote, supervisor, cross-process leases, cross-process RCU, fwd/nbr/tcp/rib/protocols/mgmt.
4. **Fault tolerance.** Segment heaps, page undo, epoch commits, standbys, watchdog, quarantine. Measure the undo cost with a full BGP table before going further.
5. **fwd timers.** BFD and periodic transmit.

### Validation

- **NSR:** SIGKILL every process type at random points while vrlib peers hold sessions. Pass means no NOTIFICATIONs, no hold or dead timer expiries, and an identical RIB afterwards.
- **Context switches:** `perf stat -e context-switches,cpu-migrations -C <pool>` under mixed protocol load. Pass means at most one switch per core per budget, and the measured count equals the lease handoff count.
- **Baseline before step 1:** `pidstat -w -t -p <pid> 1` on a 4-core run of today's binary, to confirm or refute the oversubscription claim.
- **Undo cost:** time per epoch and pages touched per epoch, full-table BGP load, step 4.
- **TCP counters:** a unit test for SYN/FIN accounting in `tcpi_bytes_received` / `tcpi_bytes_acked`.
