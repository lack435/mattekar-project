# Signed cursor alignment above 2 GiB

Issue #4059. Verified against the 2015 `acclient.exe` image (no ASLR, base `0x400000`).

## The bug

The client pads its pack and unpack cursors to 4 bytes with a signed `ptr % 4`, which MSVC
compiles to:

```
and  r32, 0x80000003
jns  L                ; a non-negative operand: the remainder is the low two bits
dec  r32              ; \
or   r32, 0xFFFFFFFC  ;  | a negative operand: a remainder in -3..-1
inc  r32              ; /
L: je skip            ; already aligned
```

`acclient.exe` is large-address aware, so on 64-bit Windows its heap reaches past
`0x80000000`. There, a misaligned cursor (residue `r` of 1-3) gets a remainder of `r - 4`,
and the padding `4 - rem` comes out `8 - r`: the cursor moves 4 bytes past the aligned
address. Readers then skip a field. Writers zero 4 bytes past the padding, which can run
past the buffer the size pass allocated.

The observed failure (a crash dump, a Heavy Weapon Mastery Self VII scroll appraisal):
`PStringBase<char>::UnPack` (`0x4FD460`) aligned the description's end `0x85274A91` to
`0x85274A98`, not `0x85274A94`. That skipped the next string property's key, so its decode
failed. `AppraisalProfile::UnPack` (`0x5B4A30`) ignores that nested failure and goes on to
the spell list (`PSmartArray<unsigned long>::StreamPack`, `0x5B47F0`), which read the text
`this` (`0x73696874`) as its count. `SmartArray::grow` (`0x500570`) then asked for
`0xCDA5A1D0` bytes and `portal_new_handler` (`0x411580`) raised
`OUT OF MEMORY: Failed to allocate -844783152 bytes.`

## The sites

[`re/tools/pointer_align_census.py`](../tools/pointer_align_census.py) lists every `and
r32, 0x80000003` followed by the sign fix-up on the same register (after at most one
interleaved mov, push or pop, none of which touch the flags), the `je` that skips an aligned
cursor and jumps past the padding, and the padding computed from the remainder (`mov r2, 4
; sub r2, rem` or `sub cursor, rem ; add cursor, 4`). The bridge checks each site against
the same rule. That is 190 sites, from `0x4FD1B6` to
`0x6B394E`, and every one is an alignment pad (188 `pad = 4 - rem`, plus
`PStringBase<char>::UnPack`'s `cursor - rem + 4` at `0x4FD52B`). They include the
`PStringBase` pack and unpack routines at `0x4FD1B6`-`0x4FD6E1`, the shared pack-align
helper at `0x500610`, and the runs of inlined message writers from `0x6A1E06`. A
disassembly classifier (capstone) found the same 190.

The census leaves out `0x547029`: a `% 4` of a `movzx` (a ring index that is never
negative), which is not an alignment.

## The bridge's fix

`bridge/src/pointer_align_fix.cpp` clears the mask's top byte at each site (`80` ->
`00`, so `and r32, 3`). The remainder is then 0-3 for every operand, the `jns` is always
taken and the fix-up never runs. Below `0x80000000` the `and` already produced that value,
so decoding there is unchanged. The bridge checks every site's instruction bytes before
it writes any, patches all of them or none, and reverts them on unload.
