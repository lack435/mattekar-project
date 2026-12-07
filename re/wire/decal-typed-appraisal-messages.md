# Typed Decal appraisal messages

## Observed boundary

The installed public `DecalNet` type library defines `IMessage`, `IMessage2`,
`IMessageMember` and `IMessageIterator`. The installed `messages.xml` schema
defines inbound `F7B0/00C9` appraisal fields. This contract uses that public
schema and SDK observations; no plugin implementation is an input.

The paired public Echo callback capture delivered the same 124-byte appraisal
body on stock and native. Only the envelope sequence word differed. Stock
returned 25 fields, in this order:

```
character sequence event object flags success
dwordCount dwordUnknown dwords doubleCount doubleUnknown doubles
flags1 health healthMax strength endurance quickness coordination focus self
stamina mana staminaMax manaMax
```

Integer field values are exposed as signed values: object IDs can be negative.
`RawValue(0)` returned the exact four character-ID bytes. `Struct(0)` returned
`E_POINTER`, because that field is scalar. `Struct(8)` returned the `dwords`
member. It had count 3, begin offset 32 and end offset 56, measured from the
beginning of the complete message. Its first child was named `0` and its raw
value was the eight bytes of the first key/value record. Both `Value` and
`Struct` returned child objects for nested fields. `Begin` returned an iterator;
its first value, current value, field name and index matched field zero.

Private evidence lives under `AC\Reports\6814\20261204-paired-v3\` on the LAN
NAS. It is not distributed with the product.

## Native ownership and decoding

The message owns its raw byte copy and parsed appraisal tree. A returned member
or iterator retains that shared ownership after the callback and root interface
are released. Parsing is bounded by the message length; a truncated table or
field does not publish a partially parsed tree. Raw bytes remain available for
unrecognized or malformed messages. Unsupported typed layouts stay explicit.

The appraisal field order follows the installed public schema. Quality-table
counts and bucket words are separate fields; table children are named by their
zero-based position and contain the schema's key/value fields. Raw slices and
member offsets refer to the original full message, including its envelope.
The root opcode itself is available through `Type`, not as field zero.

This change does not alter inbound observation, filter/Echo delivery or the
subsequent `MessageProcessed` callback.

## Typed values and boundary behavior

A subsequent public SDK-only stock callback capture covered the creature and
wielded caster. DWORDs are signed `VT_I4`, WORDs are signed `VT_I2`, doubles are
`VT_R8`, and nested values are `VT_UNKNOWN` objects exposing `IMessageMember`.
The string-table values are `VT_BSTR`. Unknown root names and out-of-range root
indices return `S_OK`/`VT_EMPTY` from Value, `S_OK`/null from RawValue and
`S_FALSE`/null from Struct. Nested missing Value and Struct return
`DISP_E_TYPEMISMATCH`; nested missing RawValue returns `S_OK`/null. An empty name
returns `E_NOINTERFACE` on those three methods. An out-of-range FieldName is
`S_OK`/null at both root and nested levels.

An iterator starts at field zero, so Current is immediately readable. Next
accepts an absolute index or field name. Next with `VT_EMPTY` returns
`E_POINTER`; indexed exhaustion returns the observed HRESULT `0x80000008` and
preserves the old index. Child NextObjectIndex returns the current child and
then advances, with the same status at exhaustion. Reset returns to zero.
NextString/NextInt/NextFloat on the negative object-ID scalar convert it to the
requested type; NextQWord returns `0x80131516` for that negative value.

The capture and source-only reader are under
`AC\Reports\6819\20261204-stock-contract\` on the LAN NAS. Case sensitivity and
unobserved primitive conversions are not claimed by this capture. Do not
attribute the VTank automatic-cast refusal to typed messages without the
same-target live acceptance.
