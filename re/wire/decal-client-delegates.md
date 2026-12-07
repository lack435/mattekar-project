# Native client-address delegates

Installed plugins can pass fixed client addresses to
`Marshal.GetDelegateForFunctionPointer`. The CLR reads the entry before returning
the delegate. A no-access entry can terminate the runtime during conversion,
before a plugin's ordinary managed event error handler can catch anything.

The observed failure is `/vt testspell 27`: both the host before the geometry
family and the current host terminate while `MySpell.get_MyRangeMeters` constructs
a delegate for VA 0x00592B40. A captured runtime stack identifies the conversion
boundary, rather than a plugin implementation body. The installed client's
bounded routine and secondary symbol metadata identify this particular entry as
`CACQualities::InqSkillLevel`: ECX is the qualities receiver, with skill id and an
integer output pointer on the stack. It returns integer success and removes eight
argument bytes. Its successful value is the sum of the stored initial level and
earned ranks. It does not include attributes, enchantments or vitae.

## Observed skill-level entry

A generated stock character in Arwic returned success 1 and value 5226 for
War (34), Life (33), Creature (31) and Item (32). The lookup record contained
5000 at byte 0x0C and 226 at byte 0x10. The decoded player description carries
these as WireInitialLevel and WireRanks. The character sheet instead reported
base 10231 and effective 9720; using either of those would change this API.
Missing records (skill 1 and 0xFFFFFFFF) returned 0 and preserved an output
sentinel of -99. The observed stack delta was eight bytes.

With real Decal and VTank loaded, `/vt testspell` completed normally with these
range values on the same character:

| Spell id | Spell | Range in meters |
| --- | --- | --- |
| 27 | Flame Bolt I | 75 |
| 5 | Heal Other I | 75 |
| 23 | Armor Other I | 75 |
| 25 | Imperil Other I | 75 |
| 2 | Strength Self I | 0 |

The native entry uses the same owned qualities token as the private Hooks skill
callback. It reads the current decoded skill record and adds WireInitialLevel
and WireRanks with 32-bit arithmetic. A missing record, foreign or retired token,
logged-off character, or absent output returns 0 without changing output. No
formula tables are required. Only the exact observed entry redirects here.

## Unsupported entry contract

The sidecar's reserved client range is anonymous mapped data. Keep the whole
range readable and zero-filled, with the existing explicit UtilityBelt data
slices layered over it. The mapping must never permit execute protection. This
lets the CLR construct a delegate without reading inaccessible memory; it does
not provide a client implementation or permission to execute client bytes.

An execute fault at an exact implemented entry still redirects to its authored
callback. Every other execute fault within the reserved client range must log
the requested address and redirect to a non-returning unsupported callback. That
callback raises an application-defined software SEH exception which the CLR
maps to a catchable managed `SEHException`. It does not return a value or guess a
calling convention, argument count or output layout. The managed caller decides
how to report the unsupported operation; the host remains usable afterward.

Reads outside the explicitly projected data slices see zero. Direct writes remain
denied except for the existing approved UtilityBelt slices. End of audit restores
the mapping to no access. UtilityBelt teardown restores each page's prior
protection so it cannot remove the readable delegate boundary during a session.

The managed fixture must construct and invoke unrelated unsupported entries
through Cdecl, StdCall and ThisCall signatures, catch the managed error, preserve
caller-owned output values, and then successfully invoke an implemented entry.
This verifies the process survival and stack boundary rather than merely checking
page flags or source text.

## Bounded plugin inventory

This is an observed subset, not a complete five-plugin startup inventory. The
earlier roster-to-world VTank trace includes the thirteen geometry RVAs in
[the geometry family](decal-vtank-cell-geometry.md), skill query RVA 0x193380,
and attack abort RVA 0x16BBD0. The spell-range diagnostic adds RVA 0x192B40.
Native supplies authored skill and dimension callbacks through the private Hooks
lookup, and exact fixed-entry redirects for the supported geometry operations.
The remaining attack-abort invocation is not established by this record.

The late stock CLR conversion observer attributes VA 0x00508E60, 0x005088E0 and
0x0058F510 to UBHelper delegate types using CLR MethodTable/module metadata.
A separate cached-delegate object read attributes VA 0x006A94A0 to
UtilityBelt.Tools.Assessor. The earlier startup trace also records RVAs 0x079AA0,
0x07A200 and 0x2A22A0 as non-VTank targets without a plugin attribution.
UtilityBelt's explicit compatibility callbacks are listed in
[its allowlist](../offsets/utilitybelt-compatibility.md).

VTank, VVS, UtilityBelt, Mag-Tools and GoArrow were loaded in the stock CLR domain.
The late observation covered normal VTank diagnostics, UtilityBelt help,
Mag-Tools selection and GoArrow help while VVS rendered their views. It found no
additional attributed fixed entries for VVS, Mag-Tools or GoArrow. Cached startup
delegates and unexercised commands are outside that observation; absence in this
take is not proof that a plugin never resolves client functions. The broader
marquee-plugin and cross-view sweep must continue that inventory.
