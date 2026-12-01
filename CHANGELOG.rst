
Changelog for Eclipse Cyclone DDS
=================================

`Unreleased <https://github.com/eclipse-cyclonedds/cyclonedds/compare/0.7.0...master>`_
---------------------------------------------------------------------------------------

.......................................
Limitations on backwards compatibility:
.......................................

* Local readers still default to ``ALLOW_TYPE_COERCION``. Cyclone now
  interprets an omitted type consistency policy from a discovered reader
  as ``DISALLOW_TYPE_COERCION``, except for older Cyclone participants
  that used omission to mean ``ALLOW_TYPE_COERCION``.
  By default Cyclone publishes the policy explicitly for both kinds, so
  older writers also see the reader's intended setting.
  ``Compatibility/ExplicitlyPublishQosSetToDefault`` now accepts a
  comma-separated list of QoS policies and defaults to ``tce`` (type
  consistency enforcement). Existing XML ``true`` and ``false`` settings retain
  their meanings. With ``false``, an older Cyclone writer can interpret
  an omitted ``DISALLOW_TYPE_COERCION`` policy as allowing coercion.
  Users of ``dds_create_domain_with_rawconfig`` can set
  ``explicitly_publish_qos_mask`` to zero, ``UINT64_MAX``, or a mask of
  ``DDSI_QP_*`` values.
* The numeric value of ``DDS_DYNAMIC_MEMBER_ID_AUTO`` and
  ``DDS_DYNAMIC_MEMBER_ID_INVALID`` has changed from ``0x0f000000`` to
  ``0xf0000000``. The old value was a valid XTypes member id, contrary to the
  API documentation. Applications that used the numeric literal instead of the
  macro must update it; ``0x0f000000`` is now treated as an ordinary explicit
  member id.
* The Dynamic Type API now defines
  ``DDS_DYNAMIC_MEMBER_ID_DISCRIMINATOR`` for selecting a union discriminator
  in member property setters. Passing member id ``0`` for a union now selects
  an actual member with id ``0`` if one exists; otherwise it still selects the
  discriminator for compatibility with existing discriminator configuration
  code.
* The C binding now accounts for collections whose element keys serialize
  to zero bytes. If the complete serialized key fits in 16 bytes, the
  inline RTPS key hash can now contain the key directly.
* When a struct uses an unkeyed union as a key field, the C binding now
  includes the discriminator and the selected arm in the instance key.
  Regenerate C topic descriptors for affected types. Previously generated
  descriptors use only the discriminator and can identify instances
  differently from regenerated descriptors.
* Regenerate C topic descriptors produced by ``idlc`` 11.0.1 or earlier
  if the topic contains a union whose ``default`` arm precedes another
  arm. Those descriptors can select the wrong arm even for scalar
  members. With ``idlc`` 11.1.0, check unions whose ``default`` label
  precedes another label. For mutable unions the generated descriptor
  could give the default arm the wrong member ID, even for scalar arms.
  For any extensibility, regenerate if the default arm is a struct,
  union, or enum requiring value metadata, or if an earlier arm is an
  array, sequence, bounded string, or bitmask. The generated case
  table can contain incorrect branch targets or enum metadata offsets.
  These cases apply to both keyed and unkeyed unions.
  Also regenerate descriptors for unions whose discriminator uses a
  typedef of an enum or bitmask. Earlier generators could place the
  discriminator's value limit or valid-bit mask after the case table.
* The C binding now computes the RTPS key hash using big-endian XCDR2
  for both XCDR1 and XCDR2 samples. For XCDR1 samples this can change
  the serialized key bytes used to compute the hash and the decision to
  use MD5. The size calculation also handles large collection bounds
  for both representations. Peers that use the optional inline key hash may
  see a different value after upgrading. When a dispose or unregister
  supplies only a key hash, the C binding now decodes recoverable keys
  using the same XCDR2 rules.
* Regenerate C topic descriptors for key collections of structs to use
  canonical member-ID order and omit struct headers in the RTPS key
  hash. Older descriptors that omit the necessary member IDs retain
  their historical write order and decline ambiguous key-hash-only
  disposals and unregistrations.
* Regenerate C topic descriptors if a final or appendable derived
  struct lies on a direct key-member path and a derived key member has
  a smaller member ID than an inherited key member. This can happen
  when a struct with no explicit keys is itself a key field. Older
  descriptors place all inherited key members first in the RTPS key
  hash.

`V0.7.0 (2020-08-06) <https://github.com/eclipse-cyclonedds/cyclonedds/compare/V0.6.0...0.7.0>`_
-----------------------------------------------------------------------------------------------

This release brings support for the DDS Security 1.1 specification:authentication, access control and encryption. It also provides significant performance improvements with large samples, by better scheduling of retransmit requests and by avoiding the occasional excessive latency caused by dropping the heartbeat rate too soon.

One can choose to build Cyclone DDS without support for DDS Security if one wants to reduce the size of the resulting library. The default plug-ins are built only if security is enabled and OpenSSL is available, as those are implemented using the cryptographic operations and I/O primitives for handling certificates and exchanging keys that OpenSSL provides. If one chooses to exclude security support from the build, setting any security related property or adding it to the configuration files will result in participant creation failing with a "precondition not met" error.

A lot of effort has gone into testing and checking that malformed or unexpected messages are handled correctly, that message authentication codes are checked and that no data never goes out unencrypted by accident. Still, it is only prudent to assume the existence of vulnerabilities.

Noteworthy bug fixes:

* DATA_AVAILABLE was not always triggered when by a dispose and sometimes triggered in the absence of an observable state change (arrival of a dispose for an already-disposed instance where the dispose had not yet been read);
* Restores functionality of the "raw ethernet" mode as well as IPv6 with link-local addresses, both accidentally broken in 0.6.0;
* Fixes a crash in processing endpoint discovery data containing unrecognised locator kinds;
* Fixes type conversion for local historical data (e.g., mixed use of ROS 2 C/C++ type supports in combination with transient-local endpoints within a single process);
* Fixes a use-after-free of "lease" objects with manual-by-topic writers;
* Mark instance as "alive" in the reader history and generate an invalid sample to notify the application even if the sample itself is dropped because the same or a later one is present already (e.g., on reconnecting to a transient-local writer);
* Fix a crash when doing an instance lookup on a built-in topic using the key value;
* No longer auto-dispose instances as soon as some registered writer disappears, instead do it only when all of them have unregistered it;
* Fix performance of read_instance and take_instance by performing a proper instance lookup.

`V0.6.0 (2020-05-21) <https://github.com/eclipse-cyclonedds/cyclonedds/compare/V0.5.0...0.6.0>`_
-----------------------------------------------------------------------------------------------

* Support for mixed-language programming by supporting multiple (de)serializers for a single topic in a single process. This way, a program that consists of, say, C and C++ can use a different representation of the data in C than in C++. Before, all readers/writers in the process would be forced to use the same representation (or perform an additional copy). Currently C is still the only natively supported language, but one can use an evolving-but-reasonable-stable interface to implement different mappings.
* Improved QoS support: full support for deadline, lifespan and liveliness. The first is for generating notifications when a configured instance update rate is not achieved, the second for automatically removing stale samples, the third for different modes of monitoring the liveliness of peers.
* Improved scalability in matching readers and writers. Before it used to try matching a new local or remote reader or writer with all known local & remote entities, now only with the right group with the correct topic name.
* Improved tracing: discovery data is now printed properly and user samples have more type information allowing floating-point and signed numbers to be traced in a more readable form.
* Extension of platform support
  * Known to work on FreeBSD, CheriBSD
  * Known to work with the musl C library
* Windows-specific changes
  * Fixes multicasts to addresses also used by non-Cyclone processes (caused by accidentally linking with an old sockets library)
  * Correct handling of non-English network interface names

`0.5.1 (2020-03-11) <https://github.com/eclipse-cyclonedds/cyclonedds/compare/V0.5.0...0.5.1>`_
-----------------------------------------------------------------------------------------------

An interim tag for the benefit of ROS2

* Enable QOS features: liveliness, lifespan, deadline
* Fix issues on Windows where multicast data was not received

`V0.5.0 (2019-11-21) <https://github.com/eclipse-cyclonedds/cyclonedds/compare/V0.1.0...V0.5.0>`_
-------------------------------------------------------------------------------------------------

This is the fist release candidate for the long overdue second release of Eclipse Cyclone DDS.
We are updating the version number from 0.1 to 0.5 to make up for the lack of more timely releases and to reflect that progress towards a 1.0 release (a minimum profile DDS implementation + DDS security) has been more significant than a version of "0.2" would suggest.

Updates since the first release have been legion, pretty much without impact on application code or interoperatbility on the network.
Some of the highlights:

* Support for ROS2 Dashing and Eloquent (via an adaption layer).
* Support for an arbitrary number of concurrent DDS domains (fully independent instantiations of DDS) in a single process.
* Abstracting the notion of samples, types and reader history caches, allowing overriding the default implementations of these to get behaviours more suited to the applications.
  This is particularly relevant to language bindings and embedding Cyclone DDS in other frameworks, such as ROS2.
* Platform support is extended beyond the usual Linux/Windows/macOS: FreeRTOS is now known to work, as is Solaris 2.6 on sun4m machines.
* Acceptance of some malformed messages from certain implementations improved interoperability on the wire.

.......................................
Limitations on backwards compatibility:
.......................................

* A change in how implicitly created "publisher" and "subscriber" entities are handled: they now never lose their "implicitness", and in consequence, are now deleted when their last child disappears rather than deleted when their one child disappears.
* The set of entities that can be attached to a waitset is now restricted to those owned by the parent of the waitset, before one was allowed to attach entities from different participants to the same waitset, which is tantamount to a bug.
* A participant entity now has a parent. The "get_parent" operation no longer returns 0 for a participant because of the addition of two additional levels to the entity hierarchy: a domain, possibly containing multiple participants; and one that represents the entire library.
* The data from a reader for a built-in topic has been extended, breaking binary compatibility.


`V0.1.0 (2019-03-06) <https://github.com/eclipse-cyclonedds/cyclonedds/compare/7b5cc4fa59ba57a3b796a48bc80bb1e8527fc7f3...V0.1.0>`_
-------------------------------------------------------------------------------------------------------------------------------------

Eclipse Cyclone DDS’ first release!
