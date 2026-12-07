# Decal typed ViewContents

The installed Decal 2.9.8.3 `messages.xml` declares inbound `F7B0/0196`
(ViewContents). The public `IMessage` root has six fields in this order.

| Offset | Field | Representation |
| --- | --- | --- |
| 4 | `character` | DWORD, `VT_I4` |
| 8 | `sequence` | DWORD, `VT_I4` |
| 12 | `event` | DWORD, `VT_I4`, value `0x0196` |
| 16 | `container` | DWORD, `VT_I4`, container IID |
| 20 | `itemCount` | DWORD, `VT_I4`, vector length |
| 24 | `items` | Vector of `itemCount` two-DWORD records |

Each child is a structure named by its zero-based decimal index. Its `item`
field is the IID and its `type` field carries the wire container properties.
Both return `VT_I4` and preserve all 32 bits. A child's raw slice is eight
bytes and the `item` slice is four bytes. An empty vector is present with
zero children. RawData includes the entire packet.

An offline x86 replay through the installed Decal Adapter and its public
message interfaces confirmed empty and two-row vectors, signed DWORD values,
field ordering, child names and raw item slices using generated packets. The
Adapter rejected a negative count and a truncated record. A complete empty
vector followed by extra bytes was still readable. Native returns a raw-only
message when the declared vector cannot fit in the packet.

UtilityBelt Looter reads `event`, `container`, `itemCount`, and
`items.Struct(index).Value<int>("item")` in its
[inbound handler](https://gitlab.com/utilitybelt/utilitybelt/-/blob/master/UtilityBelt/Tools/Looter.cs#L284-317).
This is the SDK projection of the existing
[external container event](native-external-container.md). Message delivery and
container ownership continue through the existing routes.
