# Routing test framework (`vrlib`)

A pytest harness for the VirtualRouter, adapted from FRR's topotests.  It
builds real network namespaces and veth links, boots one VirtualRouter per
namespace, and asserts what the routing protocols actually install.

## Ground rules

| Concern | How it is done |
|---|---|
| Router configuration | **Startup config file only.** Each router gets `rN.conf` through `--startup-config`. Python never sends config commands at boot. |
| Reading state | The REST API (`GET /v1/show/...`, `GET /v1/config`), which the router elevates internally. |
| Commands after boot | REST only, and only when a change is genuinely required after startup (`POST /v1/config`, `POST /v1/cli`). |
| Host/interface commands | Run inside the router's network namespace (`TopoRouter.cmd`). |

## Layout

```
pytest_backend/        JSON bridge used by the C++ TestSelection TUI
vrlib/
  topogen.py           Topogen / TopoRouter / TopoFrrPeer
  router.py            pexpect CLI session and REST-backed session
  rest.py              HTTP client for the router API (shows + runtime commands)
  netns.py             netns, veth pair, management link lifecycles
  topotest.py          json_cmp, run_and_expect
  textjson.py          running-config -> dict
  frrpeer.py           optional real-FRR container peer (vtysh)
src/
  routing/interfaces/   link up, MAC binding, startup addresses
  routing/ospf/         OSPFv2 adjacency (broadcast)
  routing/ospf_routes/  OSPFv2 route exchange across a second hop (p2p)
  routing/ospf_multiarea/  areas 0/1, ABR and inter-area (IA) routes
  routing/ospf_passive/    passive-interface suppresses Hellos
  routing/ospf_cost/       interface cost feeds the SPF metric
  routing/ospf_ecmp/       equal-cost multipath (two next hops)
  routing/ospf_maxpaths/   maximum-paths limits ECMP
  routing/ospf_stub/       stub area default + summaries
  routing/ospf_nssa/       NSSA type-7 default + summaries
  routing/ospf_range/      ABR area-range aggregate and suppression
  routing/ospf_dr/         DR/BDR election by interface priority
  routing/ospf_p2mp/       point-to-multipoint network type
  routing/ospf_timers/     custom hello/dead intervals (and rejection on mismatch)
  routing/ospf_maxmetric/  max-metric router-lsa summary-lsa
  routing/ipv6_basic/      IPv6 addressing + unicast routing
  routing/ospf_v3/         OSPFv3 FULL adjacency over IPv6 + intra-area routes
  routing/ospf_v3_multiarea/ OSPFv3 ABR: area 0 <-> area 1 inter-area routes
  routing/ospf_withdraw/   shutting an interface withdraws its prefix remotely
  routing/ospf_broadcast/  OSPFv2 over broadcast segments (DR/Network-LSA)
  routing/ospf_virtual_link/ backbone adjacency tunnelled through area 1
  routing/eigrp_variance/  variance selects an unequal-cost successor
  routing/eigrp_no_variance/ default variance keeps only the best route
  routing/eigrp_maxpaths/  maximum-paths caps successors
  routing/eigrp_tuning/    AF-interface hello-interval + metric weights
  routing/eigrp/           adjacency, topology, route exchange, link flap
  routing/eigrp_ecmp/      equal-cost successors on parallel links
  routing/eigrp_stub/      receive-only stub advertises nothing
  example/              framework smoke tests
```

A test module may place `rN.conf` next to itself; `Topogen` finds it and
passes it to that router at boot.  `TopoRouter.links` maps peer -> kernel
interface name, and the router's hardware config lists those NICs in that
order, so `interface gig 0` is the first link.

## Running

```bash
cd Tests/Routing
python3 -m pytest src/routing -q        # full OSPF + EIGRP suite (~6 min)
python3 -m pytest src/routing/eigrp -q  # one protocol
python3 -m pytest src/example -q
```

Requires root (or `CAP_NET_ADMIN`) for namespaces and veth pairs.

The C++ TUI drives the same tests through `pytest_backend`:

```bash
python3 -m pytest_backend collect --root /workspace/Tests/Routing/src
python3 -m pytest_backend run --root /workspace/Tests/Routing/src \
    --test routing/ospf/test_ospf_basic.py::test_adjacency_reaches_full
```

## Router fixes this harness depends on

These were found while making the protocols testable, and are kept in the
router (not worked around in Python):

- **OSPFv2: Router-LSA re-origination on neighbor FULL.** A broadcast segment
  was advertised as a stub when the DR adjacency was still forming, and the
  LSA was never rebuilt; SPF then had no edges and installed no routes.
  `Neighbor::setState(FULL)` now calls `iface.updateOriginations()` (also on
  DOWN, to revert transit -> stub).
- **OSPF: DR/BDR election was not retriggered by a Hello change.**
  `RxV2` now runs the election when a neighbor's advertised DR/BDR changes,
  so the only other router on a segment takes BDR instead of staying DROTHER.
- **OSPF: summaries were blocked from stub/NSSA areas.** The E-bit check (an
  external-LSA property) gated type-3 summaries, so those areas got only the
  injected default. Only `stub no-summary` suppresses summaries now.
- **OSPF: inter-area and external LSAs arrived before SPF reachability.**
  Their derivation returned no route and was never retried. SPF now replays
  type-3/4 and type-5/7 LSAs after building the reach table. External
  post-processing also no longer depends on `topologyChanged` (false for
  externals), and received bodies are copied before the LSDB move.
- **OSPF: area-type/range config race.** Interfaces were created while the
  config file was still being applied, so a later `area ... nssa`/`range`
  line reached a half-built area (and could stall DBD in EXSTART). OSPF
  defers interface creation until the config finishes; the ABR transition and
  area registration re-originate type-dependent defaults.
- **OSPF: NSSA E-bit and ABR defaults.** NSSA areas now clear the E-bit, and
  stub/NSSA default routes are emitted when the area becomes an ABR area
  (regardless of which area was created first).
- **OSPF: area range advertised into the wrong area.** A non-backbone range
  aggregate is originated into area 0, not back into its source area.
- **Startup config mode.** `ConfigLoader` enters `enable` +
  `configure terminal` itself, so a flat `interface ...` startup file loads
  without Python sending mode commands.
- **EIGRP: full topology on neighbor UP.** A neighbor that came UP when its
  INIT arrived never got the initial dump; `checkInit` now sends it.
- **EIGRP: updates only on change.** Every sync re-advertised unchanged
  prefixes, which neighbors answered in kind. An UPDATE is now sent only when
  what was last advertised for a prefix changes.
- **EIGRP: retransmission timers outliving packets.** Acknowledging or
  dropping a multicast packet freed it while its retransmission timer was
  still armed, which could crash the router. The timer is now cancelled first.
- **EIGRP: configured bandwidth and path limits.** The composite metric now
  reads `bandwidth` from the interface config (previously only the NIC speed),
  and successor selection honours `maximum-paths`.
- **OSPF/OSPFv3 config wiring.** `ip ospf hello/dead-interval`,
  `max-metric router-lsa`, `ipv6 address`, `ipv6 unicast-routing`, and the
  OSPFv3 interface attach (`ospfv3 <proc> ipv6 area`) now bind to real config;
  OSPFv3's AF registry is registered with the grammar.
- **OSPFv3: Hello destination and checksum.** Hellos were sent to AllDRouters
  (ff02::6) instead of AllSPFRouters (ff02::5); RX verified a shorter length
  than the sender checksummed (LLS block), so every packet was dropped.
- **OSPFv3: router-id inheritance.** The AF instance is a child registry and
  never saw the `router-id` configured on its parent; it now inherits it.
- **OSPFv3: IPv6 TX source/NDP.** IPv6 packets for a unicast link-local
  destination are built with the link-local source.
- **NDP: frame length and queued ethertype.** Neighbor Solicitation /
  Advertisement bodies advanced the build cursor but not the frame length,
  so every NDP packet went out truncated at 54 bytes. Queued packets resolved
  by NDP were also stamped with an IPv4 etherType. Both fixed, which unblocked
  OSPFv3 unicast DBD delivery (the session used to stall in EXSTART).
- **OSPFv3: LSA type truncation.** DBD and LSU LSA headers wrote the LS type
  through a `uint8_t` cast (`0x2001` -> `0x0001`), so LSDB lookups missed for
  every type except Link-LSA (`0x0008`). The LSR entry now carries the
  RFC 5340 32-bit LS type field.
- **OSPFv3: LSA checksum coverage.** Router-LSA links omitted the reserved
  byte, Network-LSA bodies left the reserved byte uninitialised, and Link-LSA
  used a non-standard 1-byte prefix count. All now match RFC 5340 (and the
  Link-LSA prefix count is the standard 4 bytes), so checksums validate.
- **IPv6 prefix length lost on parse.** `IPv6Prefix::addPrefixLen()` masked
  the address but never stored the length, so every wire-parsed IPv6 prefix
  became `/0`; this broke OSPFv3 prefix LSAs and route installation. A /0
  wire prefix is also handled without reading zero bytes.
- **OSPFv3: transit links and SPF next hops.** The Hello interface ID is now
  stored on the neighbor, and a transit link names the DR's interface ID
  (RFC 5340 A.4.4.1) rather than the neighbor's. SPF also resolves a transit
  network originated by the local router (no neighbor entry for self) as a
  directly attached next hop, so an area converges in both directions.
- **OSPF: self-originated LSA install/flood.** A locally generated LSA was
  treated as "fight back" and then dropped by MinLSArrival; duplicate
  processing also refreshed the rate-limit anchor forever. Locally generated
  newer instances now install and flood immediately, and MinLSArrival only
  applies to another instance that does not advance the sequence.
- **OSPF: stale DBD retransmissions.** The ExStart DBD timer was not cancelled
  when the neighbor left Exchange, so a resent initial DBD demoted a Loading
  neighbor back to Exchange. The timer is cancelled on entering Loading and
  its handler ignores neighbors past Exchange.
- **OSPFv2: interface list churn on every refresh.** `refreshInterfaceList`
  compared the stored host prefix (10.0.0.2/24) with a re-masked network
  prefix (10.0.0.0/24), so every refresh removed *all* OSPFv2 interfaces;
  a shutdown then re-originated an empty Router-LSA with no interface left to
  flood it. The comparison now preserves host bits, and the withdrawal test
  covers the complete path.
- **OSPF: RIB entries lacked a process ID.** Routes were installed with
  `processId` defaulting to 0 but withdrawn with the process ID (1), so the
  bucket never matched and withdrawn prefixes stayed in the FIB. Install now
  sets `processId`.
- **EIGRP: per-path local metric.** Received routes added the NIC speed
  (`hwInfo.bandwidth`) instead of the configured `bandwidth`, so parallel
  links with different bandwidths produced identical feasible distances.
  Variance could not distinguish them, and the old code dereferenced a
  possibly-null `currentInterfaceInfo`. The configured bandwidth is used now;
  `eigrp_no_variance` and `eigrp_variance` cover both sides.
- **OSPFv3: late neighbor Interface-ID.** If a transit link was built while
  the neighbor's advertised Interface-ID was still unknown, it could never
  match the DR's Network-LSA and the SPF graph had no path to that router
  (the ABR then stayed unreachable and its type-3 summaries produced no
  route). A change in the Interface-ID now re-originates the Router-LSA.
- **OSPFv3: DR Network-prefix LSA.** A newly created Intra-Area-Prefix LSA
  referencing a Network-LSA used its own LSID as the reference and never
  appended the prefix that created it. Receivers therefore never matched the
  prefix to the network vertex (or saw an empty prefix list), so the DR's
  connected prefix intermittently never propagated. Both are fixed, and the
  stale-LSA path now actually flushes instead of being dropped.
- **OSPF: SPF on reaching FULL.** The new transit edge can leave every LSA
  body unchanged, so reaching FULL requests a recompute.
- **OSPF: lost SPF request.** A timer firing while an SPF pass was running
  returned without re-arming; the request (e.g., the SPF triggered by the
  Network-LSA that first makes an ABR reachable) could be dropped. It now
  sets `reschedule` so the running pass runs again.
- **OSPF: LSR/LSU retransmission.** The initial LSR burst never armed the LSR
  retransmission timer, and a unicast LSU response never armed the LSU
  retransmission timer, so one lost packet could leave a neighbor in LOADING
  indefinitely (Hellos keep it alive, so the dead timer never resets it).
  Both timers are armed when requests/updates remain outstanding.
- **OSPFv2 virtual links wired.** `area <id> virtual-link A.B.C.D` now creates
  the transit-area link. Virtual links reconcile their next hop over the
  transit area's SPF, send unicast Hellos (not multicast), synthesise their
  unicast neighbor, and area-0 packets arriving on the transit interface are
  routed to the matching virtual link. `hello-interval`/`dead-interval` bind
  on the virtual-link registry.
- **OSPFv3: interface creation synchronized with config load.** The OSPFv3
  interface callback ran on the configuration thread, constructing areas and
  interfaces before `area N` was applied. That raced with the OSPF scheduler
  (a variant could be observed mid-assignment, corrupting a Router-LSA) and
  briefly attached area-1 interfaces to area 0, leaking their prefixes as
  intra-area LSAs. Creation is now deferred until the startup config
  finishes, so each interface is built once with its final area; at runtime it
  is created immediately, and a later area change still moves the interface.
- **OSPFv3: area plumbing.** The OSPFv3 interface callback hard-coded area 0
  and ignored `ospfv3 <proc> <af> area <id>`, so every interface joined the
  backbone and area-scoped LSAs leaked across areas. The configured area is
  now honored, and a late area change moves the interface between areas.
- **Config callbacks with the wrong context type.** `utils::Any::cast`
  requires an exact type match, but the OSPF interface registries stored an
  `OspfInterfaceBase*` while their callbacks take `OspfInterface&`, so those
  callbacks (cost, network type, passive, area, ...) never fired. They now
  bind the concrete type.
- **OSPFv3: inter-area/external checksum bytes.** `Inter-Area-Prefix`,
  `Inter-Area-Router`, and AS-External `appendChecksum` omitted reserved zero
  octets; Fletcher's `c1` accumulates zero bytes too, so ABRs' type-3 LSAs
  failed every receiver's checksum and adjacencies stalled in LOADING. All
  three encoders now feed the exact wire bytes.

## Known limitations / not implemented by the router

These were checked against the CLI grammar: the commands exist but bind no
configuration, so no test can exercise them (per the project rule, features
that are not implemented are skipped rather than worked around in Python).

OSPF:
- interface authentication keys (`authentication-key`,
  `message-digest-key`); the area-level auth flag exists without a key
- `redistribute`, `default-information originate`, `summary-address`
  (the command is bound, but it only applies to external routes and
  redistribution is not wired), `graceful-restart`
- OSPFv3 virtual links (the v3 grammar's `virtual-link` node references an
  undefined variable; OSPFv2 virtual links are implemented and tested)
- OSPFv3 area ranges (`area ... range X:X::X/<len>`) have no config binding
  in the v3 grammar; ABR inter-area propagation itself is covered by
  `ospf_v3_multiarea`

EIGRP:
- `summary-metric`, `offset-list`, authentication, and a `passive-interface`
  command (the AF-interface mode has none)
- redistribution is explicitly not wired yet

Other:
- **BGP is not covered.** Its TCP transport uses kernel sockets, which need
  interface addresses the router does not program into the kernel, and the CLI
  exposes no usable BGP address-family/neighbor path.
- `vrlib/topojson.py` (JSON topology definitions) is not implemented yet;
  build topologies with `Topogen` + `add_link`/`add_router`.
