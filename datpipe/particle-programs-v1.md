# Particle source programs v1

`export-particle-programs --out <dir>` writes `particle_programs_v1.json`, schema
`mattekar.particle-programs.v1`: the raw retail particle source catalog. It sits beside
the `setup_particles.json` / `script_particles.json` playback maps and does not change
them. It contains no synthesized emitter lifetime, recursively flattened CallPES, or
admission rule based on whether an effect has a bounded lifetime.

## Records

All top-level record-map keys and DID values use `0xXXXXXXXX` strings, including zero. Emitter
instance IDs and part indices are unsigned JSON numbers; `0xFFFFFFFF` part indices
remain `4294967295`. Vectors and frames are raw AC coordinates in meters. Frames
are `[x,y,z,qw,qx,qy,qz]`, without normalization, owner scale, or parent composition.

- `emitter_infos`: every `0x32` record, keyed by DID. Carries all decoded source
  fields: raw emitter/particle types, software `gfx_id`, `hw_gfx_id`, birth rate,
  limits, lifespan/randomness, offset and A/B/C vectors/ranges, scale/transparency,
  and the raw integer `is_parent_local`. `header_word` preserves the DAT word that
  precedes the emitter fields, without assigning it a meaning. Zero limits stay zero even
  if a particular script later destroys the emitter. Both graphics choices remain
  available; hardware/software selection is not made by this exporter.
- `setups`: setups with a nonzero `default_script` or `default_script_table`.
  These are distinct identities, not aliases. Includes `default_animation`,
  `part_count`, `part_frames_present`, and canonical `part_frames` for static
  fallback (the mesh export's Resting, else Default, else first placement).
  Missing frames are explicit, not synthesized identity. Raw hook offsets remain
  separate. This is not a substitute for a live owner's animated part pose.
- `scripts`: every `0x33` record, including scripts with no particle operations.
  `source_count` includes all hooks; `duration` is the greatest timestamp of all
  hooks, including unsupported particle actions such as sound (zero for empty).
  `operations` remain in source order and retain double `start_time` and zero-based
  `source_index`. Retail sorts by timestamp; equal-time sort stability is not
  assumed. Source order is evidence, not a promise about retail tie execution.
- `script_tables`: every `0x34` PhysicsScriptTable, keyed by DID. `source_count`
  counts table entries. Each `entries` row has a raw unsigned `script_type`
  (PScriptType enum, not a DID), `source_index`, and ordered `candidates` carrying
  float `mod`, `script` DID, and `source_index`. Empty rows, duplicate thresholds,
  unsorted thresholds, and zero script DIDs remain intact.
- `animations`: clips with at least one supported operation. Includes raw `flags`,
  `part_count`, `frame_count`, and total hook `source_count`. Operations retain
  zero-based `frame_index` and per-frame `source_index`, including first/last-frame
  hooks. Animation DATs contain no seconds-based rate: consumers need the playing
  motion's frame range, rate, and direction rather than an invented 30 Hz time.
- `meshes`: metadata for every nonzero software/hardware root and reachable degrade
  alternate, using the legacy mesh metadata shape (blend, sort center, ordered
  degrade rows and thresholds). Null degrade rows remain in metadata but do not
  become asset requests. `runtime-particle-meshes.accontent` uses this same closure
  and its existing explicit unsupported-mesh records.

The shared runtime mesh archive covers this whole declared dependency closure, not
only what the playback maps reach. This costs disk/index space; the UE cache still
loads meshes on demand, and archive membership does not admit an emitter or select
hardware vs. software rendering.

Every operation has raw numeric `hook_type`, `direction` (-1 backward, 0 both,
1 forward), and `source_index`. Supported `op` values are:

| Operation | Additional fields |
| --- | --- |
| `create`, `create_blocking` | `emitter_info`, `emitter_id`, `part_index`, `part_offset` |
| `stop`, `destroy` | `emitter_id` |
| `call_pes` | `script`, raw float `pause` |
| `default_script` | None; needs native/default-table lookup |
| `default_script_part` | `part_index`; needs native/default-table lookup |

Create ID zero requests automatic native assignment; it is not an absent ID.
Blocking Create, ordinary Create replacement, Stop, and Destroy are distinct.
Repeated/self CallPES calls remain repeated/self calls. Pause is a random-delay
bound under retail's threshold rule, not a fixed wait or a child timestamp offset.
DefaultScript hooks do not resolve to `setup.default_script`; their lookup is
described below. Non-particle hook payloads are not exported; their timestamps still
determine duration. Unknown undecodable hooks or non-finite script timestamps fail
the export instead of silently losing them.

## Default-script lookup and static-placement boundary

Retail `CAnimHook` (`0x527810`, `0x527800`) forwards hook 17 to
`CPhysicsObj::play_default_script` (`0x513DB0`) and hook 18 to its part overload
(`0x513E00`). The relevant state is the *target physics object*: current table
pointer (+0x34), PScriptType key (+0x38), intensity (+0x3C), and actual cell pointer
(+0x90). No cell means success without playing; a missing table means failure.

Hook 18 scans the owner's child list in order for the first nonnull child whose
attachment `part_numbers` entry equals `part_index`, then runs the lookup on that
child. It does **not** select a mesh-part frame or use the parent's selector. No
matching child means failure. Static setup part frames do not encode this child
object graph.

`PhysicsScriptTable::GetScript` (`0x522990`) finds the exact PScriptType key.
`PhysicsScriptTableData::GetScript` (`0x522540`) scans its candidates in stored order
and returns the first script whose `mod` satisfies ordered `intensity <= mod`.
There is no interpolation, sorting, random choice, or last-row clamp. Missing keys,
empty lists, or no qualifying candidate return the native undefined-DID sentinel
stored at `0x8454E0`. The exporter preserves zero candidate DIDs; it does not treat
them as instructions to fall through to a later candidate. These selection and
child-targeting rules were checked against the offline executable, not just the
statically recovered signatures.

`CPhysicsObj::InitDefaults` (`0x5144D0`) directly starts the setup's `DefaultScript`
and separately installs its `DefaultScriptTable`; it does not set the dynamic key
or intensity. The base constructor (`0x512EF0`) initializes those to PS_Invalid
(0) and 0. `set_description` (`0x515A40`, writes at `0x515C14..0x515C23`) copies
the key/intensity from PhysicsDesc (+0xB8/+0xBC), and can replace the table from the
description too. PhysicsDesc serializes the key/intensity under flags 0x2000 and
0x4000. Thus setup assets cannot predict a network object's selector.

The DAT `Stab` placement has only model ID and Frame (`DatStab` in `Dat/CellObjects.cs`);
`LandblockObjects.ReadLandblock` exports those, not a PhysicsDesc or child list.
An interpreter restricted to a proven fresh DAT-only object can retain the native
constructor defaults; it must not choose an arbitrary nonzero table key to make an
effect appear. Otherwise it needs authoritative target table/key/intensity/cell and
child attachment state, or must report the instruction unresolved. Mirrored objects
already execute these hooks natively and must not be replayed locally.

## Pipeline and verification

The cookless export graph writes this file directly to the Local loose root; it is
listed in `RUNTIME_LOOSE_FILES` (`tools/rendition/production_pack_v1.py`), so ordinary
Local assembly hashes and stages it alongside the mesh corpus. Regenerate/reassemble
the Local set through the normal pipeline before consumption; copying a file into an
already accepted bundle does not update its identity. Captured mirrored owners use
native execution, never local replay.

`particle-program-self-test` uses synthetic decoded fixtures without DATs and
runs in CI. It covers raw create/blocking/stop/destroy/default-table instructions,
ID zero, repeated/self calls, full duration, animation frame coordinates, independent
raw limits, static part frames, root/alternate closure, and ordered table candidates
(including duplicate thresholds, zero script IDs, and empty rows). No retail payload
is checked in.
