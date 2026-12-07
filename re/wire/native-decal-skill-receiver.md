# Native Decal skill receiver

VTank's skill query obtains the local player through GetWeenieObjectPtr, reads
the pointer at byte offset 0x14C, and passes that value as the receiver of
CACQualities::InqSkill. The x86 call has skill id, output pointer and raw flag
on the stack and the receiver in ECX. It returns a success integer.

The private Hooks lookup interface has IID
67afc283-4a3c-4d5d-86c0-3ea230687ffe. Slot 3 has an x86 stdcall entry: interface
pointer, wide key and pointer to one 32-bit output word. The installed VTank
delegate declares these three arguments. The stock lookup returns with a
12-byte stack pop. Capacity is not an argument. Key
53206ac42f1fde4291705f53a44be5df returns offset 0x14C. Key
db5ff26ac4680fc26c2d021bfe6a432d returns the authored skill callback. Unknown
keys return S_FALSE and zero the output word. A null output returns
E_INVALIDARG.

The same interface serves the observed
[geometry keys](decal-vtank-geometry.md), with authored callbacks and offsets
into the sidecar-owned physics projection.

The interface also contains slots after lookup. VTank's Attack preparation
calls slot 5 with one object id argument and accepts an unsupported HRESULT.
Keep that slot and its preceding slot present, returning E_NOTIMPL. Falling
past the vtable can produce an arbitrary delegate pointer and a CLR crash.

The sidecar owns the object receivers and the player's qualities token.
Public stock GetWeenieObjectPtr observations on the described player and its
wielded Training Wand return nonnull roots with their object ids at +0x08.
The wand's +0x14C slot is zero; the player's slot is the skill receiver described
above. Native returns a receiver for the described player and for objects
currently present in WorldFilter, including inventory and wielded items. The
only defined non-player field is the object id at +0x08. This does not expose
retail vtables, equipment lists, qualities or another client object graph.
Unknown objects and requests outside a described character session return zero.

Repeated requests for an object within a session keep the same receiver. Reset
retires every object receiver; a later session must not reuse its address.
Removed objects no longer resolve through GetWeenieObjectPtr. Retired storage
remains readable until Hooks destruction, but is no longer a current object.
The bounded public root pair established this pointer/id parity gap separately
from the combat failure: neither attributed macro window requested the wand's
weenie or physics pointer. A nonnull item receiver alone is not evidence of an
automatic-cast repair.

The player's skill callback validates token identity
before querying the current decoded qualities, enchantment registry and portal
DAT formula tables through FDerivedQualities. Raw and effective queries share
that implementation, including untrained skills absent from the player record.
Missing player, formula table, skill definition or output returns
failure without changing the output. Session reset invalidates the token.
Retired receiver storage remains owned until the Hooks object is destroyed so
a later login cannot reuse a stale token address.

The separate fixed entry 0x00592B40 uses this same token but returns only the
stored initial level plus earned ranks. It is used by MySpell.get_MyRangeMeters
and has two stack arguments, rather than this interface's raw/effective flag.
Its stock observations and unsupported-delegate boundary are specified in
[client-address delegates](decal-client-delegates.md).
