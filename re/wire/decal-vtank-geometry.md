# VTank geometry boundary

Observed with the installed VTank and real Decal on the generated Arwic
fixture. The private Hooks survey and current target-dependent trace request
geometry dimensions and position offsets in addition to the skill receiver.
These are plugin-facing process-local values,
not game messages.

Native casts and kills the fixture creature but reports a geometry warning.
Stock's matching run does not report that warning. Both can classify an item
with the same Classic Looter profile. Stock item transfer after manually opening
a corpse is confirmed; automatic corpse opening is not yet established by this
control.

The slot-3 lookup ABI and its unknown-key behavior are in
[the skill receiver note](native-decal-skill-receiver.md). The observed geometry
keys are:

| Key | Result |
| --- | --- |
| `9c5e52a21260eb9f53be0ecf39c6e17e` | Radius callback |
| `a41ded351a8b1c7ef7b0ff6d758d28b2` | Height callback |
| `57f19d7d658e0dc324cbea27fc6d06e2` | Object-id offset, 0x08 |
| `7bca79ce8aea2fea87a8dd309c22e44d` | Physics position offset, 0x48 |
| `100ef7c96772843430b183ad46f777e0` | Position-relative quaternion W offset, 0x08 |
| `494393e3c2bbfa2346e98d32d39112bf` | Position-relative quaternion X offset, 0x0C |
| `c98a1e237d71d5fdd1c3c213385ce5c8` | Position-relative quaternion Y offset, 0x10 |
| `79f9e3687a435de5f240930be98bb91c` | Position-relative quaternion Z offset, 0x14 |
| `511d0b43bb84b469840c4c77fe6d8e00` | Position-relative origin X offset, 0x3C |
| `93e14b7b44a46b95574ffacd2d8b8283` | Position-relative origin Y offset, 0x40 |
| `bc1b7f403daea8e8679727cf07c9a8ec` | Position-relative origin Z offset, 0x44 |

The current native trace requests all eleven geometry keys immediately before
the warning. Previously all eleven returned zero; the two skill keys succeeded.
The observed geometry keys must return S_OK and their process-local value.
Unknown keys retain S_FALSE and zero.

The dimension callbacks take the physics-object receiver in ECX, have no stack
arguments and return a float. They use the object's Setup dimensions and scale.
The sidecar returns authored callbacks, never retail entry points. It validates
receivers against its own live world before reading dimensions; an unknown,
removed or logged-out receiver returns zero.

The physics projection supplies the object id at 0x08 and the current quaternion
at 0x50..0x5C, in W/X/Y/Z order. Existing cell, origin and distance offsets are
unchanged. Position updates refresh the quaternion along with the origin.
Development tracing reports the requested key and native answer without
changing lookup results.

## Frame transform

After the geometry keys become available, the installed plugin constructs a
ThisCall delegate for `Frame::globaltolocal` at RVA `0x526C0`. The managed
delegate returns void and takes the receiver plus two by-reference vectors.
Stock call-boundary observation confirms ECX is the receiver, followed by output
and input pointers on the stack. The native return value is the output pointer;
the callee removes eight argument bytes.

The receiver contains four quaternion floats, nine cached matrix floats, then
three origin floats at byte 52. The transform subtracts that origin and takes
the dot product with each consecutive matrix row. It reads the cached matrix,
not the quaternion. A render-thread probe using only probe-owned buffers gave:

| Matrix rows | Origin | Input | Output |
| --- | --- | --- | --- |
| Identity | 10,20,30 | 12,23,34 | 2,3,4 |
| 0,-1,0 / 1,0,0 / 0,0,1 | 10,20,30 | 12,23,34 | -3,2,4 |
| 1,2,3 / 4,5,6 / 7,8,9 | 10,20,30 | 12,23,34 | 20,47,74 |

The host provides its own arithmetic implementation for this exact entry. CLR
delegate construction first reads the entry byte, so its guard page must be
readable before plugin startup. The page contains only anonymous zero-filled
data and stays non-executable. An execution fault at the exact entry redirects
to the authored callback. Unsupported entries raise a catchable managed error
under [the shared delegate boundary](decal-client-delegates.md).
No retail instructions are copied or executed. The managed surface fixture
constructs the same delegate and calls through the guarded entry.

The installed delegate passes a four-float value type whose first three fields
are a vector. A stock control sets the input fourth float to 7 and the output
fourth float to -99: all three transform cases leave the output fourth float
at -99. Only the vector prefix is transformed. An aliased input/output must
also preserve that trailing float. This is distinct from copying a whole
four-float sphere value.

## Remaining land-cell dependency

The next live macro retake gets past the frame entry but still exits the host.
Its saved exception identifies another CLR delegate-construction read, at RVA
`0x133AF0`. The secondary symbol table names this entry `CLandCell::Get`.
The installed delegate metadata is `IntPtr Invoke(Int32)`, Cdecl. Its observed
argument is the current outdoor cell id (`0xC6A90009`). The stack runs through
the plugin's cell wrapper and geometry calculation before the combat rule.

Stock's matching Arwic call returns a non-null cell pointer and leaves ESP
unchanged, consistent with Cdecl cleanup by the caller. The bounded returned
data has the cell id at 0x28 and 0x58, an identity quaternion at 0x5C, identity
matrix at 0x6C, and origin (36,12,0) at 0x90. These are observations of this
outdoor cell, not yet a complete returned-cell layout. Other cells, absence
behavior and downstream readers still need measurement.
The native host now answers this entry with its projected land cell
(`TankGeometryEntries` in `tools/decal_plugin_host/TankCellGeometry.cpp`,
[decal-vtank-cell-geometry.md](decal-vtank-cell-geometry.md)).

## Rotation cache

Controlled stock calls to `Frame::set_rotate` (RVA `0x135DC0`) run once on
EndScene with probe-owned buffers. Identity, quarter turns around each axis,
and a mixed quaternion confirm that it writes the supplied W/X/Y/Z values,
refreshes all nine matrix entries, and leaves the origin unchanged. For
quaternion components w,x,y,z, the consecutive matrix rows are:

```text
1-2*(y*y+z*z), 2*(x*y+w*z),   2*(x*z-w*y)
2*(x*y-w*z),   1-2*(x*x+z*z), 2*(y*z+w*x)
2*(x*z+w*y),   2*(y*z-w*x),   1-2*(x*x+y*y)
```

The mixed stock input (0.5,-0.5,0.5,-0.5) produces rows (0,-1,0),
(0,0,-1), (1,0,0). The quarter-turn inputs use float32 sqrt(0.5), so their
nominal zero entries retain small rounding residuals. The native projection
must refresh this matrix with every pose update, at physics offset 0x60,
along with its quaternion and origin. Fixture comparisons allow float rounding.

## Sibling scope and verification

The geometry fix covers the mechanism's consumers together. A single successful
cast or callback is not sufficient evidence that this family works.

| Sibling | Current evidence | Remaining check |
| --- | --- | --- |
| All eleven private geometry keys | Lookup fixture covers every published offset and both dimension callbacks | Stock/native combat, loot and navigation consumers |
| Player and other-object projections | Fixture covers current pose, scale, removal, logoff and reset | Full frame data used by the installed plugin |
| Cached frame matrix | Controlled stock inputs establish identity, all three axes and mixed rotation | Preserve the full frame on projected pose updates and observe installed-plugin receivers |
| Frame transform | Controlled stock vectors and actual CLR delegate fixture agree | Reached naturally in a working macro loop in both views |
| Land-cell lookup and following geometry calls | Fatal delegate address and Cdecl signature recorded | Survey the complete delegate family and returned data on stock |
| UtilityBelt confirmation request and reply | Both entries are in the existing readable-page and execute-redirect allowlists | Preserve confirmation behavior in the final regression take |
| UtilityBelt vendor open and close | Both entries use the same existing sparse-page mechanism | Preserve vendor behavior in the final regression take |
| UtilityBelt busy decrement and appraisal | Both entries are exposed before CLR construction and have authored redirects | Preserve existing action fixtures and observed appraisal behavior |

The existing UtilityBelt code exposes all six fallback entries before its core
starts. It also handles fallbacks sharing writable call-site pages. This is a
code-inspection result, not a new live parity pass. The new geometry entries
must preserve the same read-before-construction, non-executable-page and
exact-entry redirect requirements. Unknown addresses follow the shared
managed-error boundary. The final PR must list the siblings actually checked and keep any
unverified or unsupported behavior explicit.
