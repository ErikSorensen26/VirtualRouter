ipv6

Unspecified address (::/128): Never assigned to an interface or used as a destination address, used only to indicate the absence of an address. Equivalent to IPv4 0.0.0.0 address.
loopback address (::1/128): Used to identify a loopback interface, enabling a node to send packets to itself. It is equivalent to the IPv4 loopback address of 127.0.0.1.
2002::/16: This prefix is used for 6to4 addressing. Here, an address from the IPv4 network 192.88.99.0/24 is also used.
2001:db8::/32: Address range reserved for documentation. These should never be seen as the source or destination.
2001:0010::/28: Orchid fixed term experiment. Should not be seen as a source or destination
2001:0002::/48: Used for benchmarking, should not be seen as source or destination
2001:0000::/32: Teredo

FF02::1: The all-nodes address is used to reach all nodes on the same link.
FF02::2: The all-routers address is used to reach all routers on the same link.
FF02::5: The all-Open Shortest Path First (OSPF) router address is used to reach all OSPF routers on the same link.
FF02::6: The all-OSPF-designated router's address is used to reach all OSPF-designated routers on the same link.
FF02::1:FFXX:XXXX: The solicited-node address is used in the address resolution process to resolve the IPv6 address of a link-local node to its link-layer address. The last 24 bits (XX:XXXX) of the solicited-node address are the last 24 bits of an IPv6 unicast address.

properties:
address (Address/Netmask; Default: ): Ipv6 address. Allowed netmask range is 0..128. Address can also be constructed from the pool if from-pool property is specified. For example if address is set to ::1/64 then address will be constructed as follows <prefix_from_pool>::1/64
advertise (yes | no; Default: no): Whether to enable stateless address configuration. The prefix of that address is automatically advertised three times to hosts using ICMPv6 protocol. The option is set by default for addresses with prefix length 64. If address is removed or changed, then old prefix will be deprecated by automatically advertising the old prefix with lifetime set to "0s" three times to hosts using ICMPv6 protocol
comment comment (string; Default: ): Descriptive name of an item
disabled (yes | no; Default: no): Whether address is disabled or not. By default it is not disabled
eui-64 (yes | no; Default: no): Whether to calculate EUI-64 address and use it as last 64 bits of the IPv6 address.
from-pool (string; Default: ): Name of the pool from which prefix will be taken to construct IPv6 address taking last part of the address from address property.
no-dad (yes | no; Default: no): If enabled (yes) - disables Duplicate Address Detection (DAD) for IPv6 addresses on an interface. This can be useful in scenarios where you want to assign static IPv6 addresses to devices and avoid the delay caused by DAD.
interface (string; Default: ): Name of an interface on which Ipv6 address is set.

Read-only properties:
actual-interface (string): Actual interface on which address is set up. For example, if address was configured on ethernet interface and ethernet interface was added to bridge, then actual interface is bridge not ethernet.
dynamic (yes | no): Whether address is dynamically created
global (yes | no): Whether address is global
invalid (yes | no): Whether address is invalid
link-local (yes | no): Whether address is link local
deprecated (yes | no): Whether address is deprecated
slave (yes | no): Whether address belongs to an interface which is a slave port to some other master interface


ipv6 neighbot discovery

properties:
advertise-dns (yes | no; Default: yes): Option to redistribute DNS server information using RADVD. You will need a running client-side software with Router Advertisement DNS support to take advantage of the advertised DNS information.
advertise-mac-address (yes | no; Default: yes): When set, the link-layer address of the outgoing interface is included in the RA.
comment (string; Default: ): Descriptive name of an item
dns-servers (unspecified | ipv6 addresses; Default: unspecified): Specify a single IPv6 address or list of addresses that will be provided to hosts for DNS server configuration.
disabled (yes | no; Default: no): Whether an item is disabled or not. By default, entry is enabled.
hop-limit (unspecified | integer[0..255]; Default: unspecified): The default value that should be placed in the Hop Count field of the IP header for outgoing (unicast) IP packets.
interface (all | string; Default: ): The interface on which to run neighbor discovery.
managed-address-configuration (yes | no; Default: no): The flag indicates whether hosts should use stateful autoconfiguration (DHCPv6) to obtain addresses.
mtu (unspecified | integer[0..4294967295]; Default: unspecified): The MTU option is used in router advertisement messages to ensure that all nodes on a link use the same MTU value in those cases where the link MTU is not well known.
other-configuration (yes | no; Default: no): The flag indicates whether hosts should use stateful autoconfiguration to obtain additional information (excluding addresses).
pref64-prefixes (unspecified | ipv6 prefixes; Default: unspecified): Specify IPv6 prefix or list of prefixes within /32, /40. /48, /56, /64, or /96 subnet that will be provided to hosts as NAT64 prefixes.
ra-delay (time; Default: 3s): The minimum time allowed between sending multicast router advertisements from the interface.
ra-interval (time[3s..20m50s]-time[4s..30m]; Default: 3m20s-10m): The min-max interval allowed between sending unsolicited multicast router advertisements from the interface.
ra-preference (low | medium | high; Default: medium): Specify the router preference that is communicated to IPv6 hosts through router advertisements. The preference value in the router advertisements enables IPv6 hosts to select a default router to reach a remote destination
ra-lifetime (none | time; Default: 30m): Sets the RA lifetime. A Lifetime of 0 indicates that the router is not a default router.(see Section 6.2.3 of RFC 4861)
reachable-time (unspecified | time[0..1h]; Default: unspecified): The time that a node assumes a neighbor is reachable after having received a reachability confirmation. Used by the Neighbor Unreachability Detection algorithm (see Section 7.3 of RFC 2461)
retransmit-interval (unspecified | time; Default: unspecified): The time between retransmitted Neighbor Solicitation messages. Used by address resolution and the Neighbor Unreachability Detection algorithm (see Sections 7.2 and 7.3 of RFC 2461)


prefix

properties:
6to4-interface (none | string; Default: ): If this option is specified, this prefix will be combined with the IPv4 address of the interface name to produce a valid 6to4 prefix. The first 16 bits of this prefix will be replaced by 2002 and the next 32 bits of this prefix will be replaced by the IPv4 address assigned to the interface name at configuration time. The remaining 80 bits of the prefix (including the SLA ID) will be advertised as specified in the configuration file.
autonomous (yes | no; Default: yes): When set, indicates that this prefix can be used for autonomous address configuration. Otherwise, prefix information is silently ignored.
comment (string; Default: ): Descriptive name of an item
disabled (yes | no; Default: no): Whether an item is disabled or not. By default, entry is enabled.
on-link (yes | no; Default: yes): When set, indicates that this prefix can be used for on-link determination. When not set the advertisement makes no statement about the on-link or off-link properties of the prefix. For instance, the prefix might be used for address configuration with some of the addresses belonging to the prefix being on-link and others being off-link.
preferred-lifetime (infinity | time; Default: 1w): Timeframe (relative to the time the packet is sent) after which generated address becomes "deprecated". Deprecated is used only for already existing connections and is usable until valid lifetime expires.
prefix (ipv6 prefix; Default: ::/64): A prefix from which stateless address autoconfiguration generates the valid address.
valid-lifetime (infinity | time; Default: 4w2d): The length of time (relative to the time the packet is sent) an address remains in the valid state. The valid lifetime must be greater than or equal to the preferred lifetime.
interface (string; Default: ): Interface name on which stateless auto-configuration will be running.


Neighbor list

Read-only:
address (ipv6 address): link-local address of the node.
comment (string)
interface (string): The interface on which the node was detected.
mac-address (string): Mac address of the discovered node.
router (yes | no): Whether the discovered node is a router
status (noarp | incomplete | stale | reachable | delay | probe): Status of the cached entry:
      noarp - the neighbor entry is valid. No attempts to validate this entry will be made but it can be removed when its lifetime expires
      incomplete - address resolution is in progress and the link-layer address of the neighbor has not yet been determined;
      reachable - the neighbor is known to have been reachable recently (within tens of seconds ago);
      stale - the neighbor is no longer known to be reachable but until traffic is sent to the neighbor, no attempt should be made to verify its reachability;
      delay - the neighbor is no longer known to be reachable, and traffic has recently been sent to the neighbor, probes are delayed for a short period in order to give upper layer protocol a chance to provide reachability confirmation;
      probe - the neighbor is no longer known to be reachable, and unicast Neighbor Solicitation probes are being sent to verify reachability.


IPv4 pool

submenu:
comment (string; Default: ): Short description of the pool
name (string; Default: ): Unique identifier of the pool
next-pool (string; Default: ): When IP address acquisition is performed a pool that has no free addresses, and the next-pool property is set, then IP address will be acquired from next-pool
ranges (IP; Default: ): IP address list of non-overlapping IP address ranges in the form of: from1-to1,from2-to2,...,fromN-toN. For example, 10.0.0.1-10.0.0.27,10.0.0.32-10.0.0.47

Read-Only Properties:
address (IP): IP address that is assigned to client from the pool
info (string): For DHCP MAC address from leases menu and for PPP connections username of PPP type client
owner (string): Service which is using this IP address
pool (string): Name of the IP pool


Ipv6 pool

submenu:
name (string; Default: ): Descriptive name of the pool.
prefix (IPv6/0..128; Default: ): Ipv6 address prefix
prefix-length (integer [1..128]; Default: ): The option represents the prefix size that will be given out to the client.

Read-only properties:
dynamic (yes | no): Whether the pool is dynamic.
expire-time (time): Expire time is set to dynamic pools added by DHCPv6 client.


Ip Routing

Connected──┐
static─────┤
OSPF───────┤───> Rib ───> Fib
RIP────────┤
BGP────────┘

Rib

prefix-in ───> Private ───> policy update ───> update calculate ───> current  










/home
  └── user
    ├── documents
    │   └── project
    └── downloads

 main
  └── Terminal ── Console ── Config
      └── CommandProcessing  └── Interface
                                 ├── Ingress
                                 │   └── Que
                                 ├── Process
                                 │   ├── Decapsulation
                                 │   │   └── PacketStructure
                                 │   ├── RoutingTable
                                 │   └── Encapsulation
                                 │       └── PacketStructure
                                 └── Egress


                    ┌─────────────< Logincal-Int <──────────────┐
        ┌────────> BridgePort ──> MPLS ────────> IPv4/ipv6 ───> Decapsulate
  In-Interface      ├──> Input ───┘├──> Input ───┘├──> Input ───┘└─> LocalIn
                   ↓├──> Forward  ↓├──> Forward  ↓├──> Forward        └─> RouterProcess
  Out-Interface     ├──< Output <─┐├──< Output <─┐├──< Output <─┐          └─> LocalOut
        └────> Encalsulation <─── BridgePort <── MPLS <──────── IPv4/ipv6 <─────┘  ↑│w
                    └─────────────> Logincal-Int ───────────────────────────────────┘


                    ┌───────────────────────────────────────────< Logincal-Int <──────────────────────────────────────────────┐
        ┌────────> BridgePort ────────────────────> MPLS ─────────────────────────────────> IPv4/ipv6 ─────────────────────> Decapsulate
  In-Interface      │   ┌─> Pre-Routing ──┐  Input ──┘└─> Decision            ┌─ Decapsulate │└─> Pre-Routing <─ Decrypt      │└─> LocalIn
                    └─> DTS-NAT ───> Decision ──┤          │└─> Pop-Label ──> Tunnel ────────┘     └──> Decision  └─> Policy ─┘     └─> RouterProcess
                              ┌── Firewall <── Forward     └─> Switch-Label                     Forward <──┘└─> Input ───┘               └─> LocalOut
                    ┌─ Ip <─ SRC-NAT <─ Output                  │                                └─> Post-Routing <── Output                   │  │
                    │  └─> Post-Routing └─> Decision ┐┌─────────┘                                  ┌──┘   Encryption  │                        │  │
  Out-Interface     ├───────┘                        │├──Push-Label <──────── Decision ──────┐┌─> Policy <─┘└─> Decision ─────┐                │ ↑│
        └────────> Encalsulation <───────────────── BridgePort <─────────────────────────── MPLS <────────────────────────── IPv4/ipv6 <───────┘  │
                    └───────────────────────────────────────────> Logincal-Int ───────────────────────────────────────────────────────────────────┘

PreRouting ──> Hotspot-In ──> Raw-Routing ──> Connection-Tracking ──> Mangle-Pre-Routing ──> DTS-NAT
Input ──> Mangle-Input ──> Filter-Input ──> HTP-Global ──> Simple-Queues
Forward ──> Decision ──> TTL-1 ──> Mangle Forward ──> Filter-Forward ──> Accounting
Output ──> Decision ──> Raw-Output ──> Connection-Tracking ──> Mangle-Output ──> Filter-Output ──> Router-Adjustment
Post-Routing ──> Mangle-Post-Routing ──> SRC-NAT ──> Hotspot-Out ──> HTB-Global ──> Simple-Queues
