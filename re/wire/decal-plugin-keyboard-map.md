# Decal keyboard map query

`IPluginSite::QueryKeyboardMap(BSTR Name, long* Value)` is the backing COM
method for Adapter's `CoreManager.QueryKeyBoardMap(string)` and
`PluginHost.GetKeyboardMapping(string)`. The installed SDK calls the out
parameter `pAsciiVal`, but it contains a packed Windows virtual key.

## Source and lookup

The stock Inject site reads the user's selected **retail** file on each call.
It resolves the Windows Documents folder and appends `Asheron's Call`, then
reads `[Input] KeymapFile` in `UserPreferences.ini`. Its default filename is
`Default.keymap`. It opens the named file in that directory as text. This
is independent of the live input map, the DAT default and the Original View
bindings stored by Mattekar. The lookup never saves a profile or a keymap.

After the `Bindings` header, it scans for the requested retail action name
case-insensitively. It takes the first matching named row with an empty
context string and a keyboard control (device 0). Other device rows are
skipped. It accepts an optional hexadecimal modifier mask after the key
chord and uses zero if that mask is omitted. It uses written file order,
including when there are multiple keys for the same action.

The low byte of a recognized key is its Win32 virtual key, for example
`DIK_W` -> `0x57`, `DIK_UPARROW` -> `0x26`, and `DIK_NUMPADENTER` ->
`0x2B`. The high bits contain the file's mask shifted left by eight,
for example Ctrl+Shift+F1 with mask `0x3` returns `0x0370`. The query
does not translate the player's custom metakey definitions.

| Outcome | HRESULT | Out value |
| --- | --- | --- |
| A matching row with a known key | `S_OK` | `(mask << 8) \| virtualKey` |
| A matching row with an unknown key token | `S_OK` | `-1` |
| File opened but no matching keyboard row | `S_FALSE` | `0` |
| Selected file could not be opened | `S_FALSE` | Unchanged |

Native validates null COM arguments before reading the file. Native uses the
same retail file so the plugin query stays read-only and does not need the
action channel.

The static source is the installed x86 Decal 2.9.8.3 Inject implementation of
`IPluginSite` (IID `E9D10D39-63A9-478B-81FE-0045BA0593EF`), vtable slot
25, method RVA `0x39180` on the measured build. The configuration lookup
and directory construction, first matching row, key conversion and return
branches were traced there. See [retail keymap format](../offsets/retail-keymap.md).
