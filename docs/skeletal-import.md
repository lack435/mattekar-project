# Cookless skeletal content

Characters and animated scenery use `runtime-rig-corpus.accontent` from the accepted
Local set. UE builds skeletal meshes and sequences from this archive on demand; no
skeletal manifest or imported SkeletalMesh/AnimSequence package takes part in the live
character route. Creature replacements bind to these rigs (ADR 0045).

AC models use rigid parts with absolute object-space transforms. The runtime rig
has one bone per part. Mirrored characters follow the retail client's raw animation
DID and fractional cursor; complete retained-part snapshots preserve any suffix
the active animation does not author. Missing data holds the previous usable pose.
Local default-animation scenery keeps its own loop clock.

## Export the runtime corpus

Use a permanent DAT copy under `dat/`, so the exporter does not contend with the
running client's files. Build datpipe in Release, then run from the repository root:

```powershell
dotnet datpipe/bin/Release/net10.0-windows/datpipe.dll --dat dat export-runtime-rig-corpus --map re/tools/data/setup_motiontable.world.json --out out/static
```

For a focused export, place setup IDs after `export-runtime-rig-corpus`. With no IDs,
the command exports the full corpus. CI's activation check uses this scoped path to
validate representative door/chest/device rigs and their full raw source clips.

The corpus includes raw DID bindings, a normalized idle carrier for initial rig
creation and preview, and local DefaultAnimation loops. The DefaultAnimation also gets a
raw DID binding, so a live object of a Setup with no motion table follows retail's cursor;
that Setup's default loop is then its rig carrier. It does not export semantic
stance/motion descriptors; live animation selection comes from retail raw DIDs.

The setup-to-motion-table map supplies tables that the DAT setup does not store.
The exporter also seeds every playable body from CharGen, each with its sex's motion
table: the base setup, the hair styles' alternate body setups (the Undead skeleton and
zombie bodies), and the barber-only variants the client hard-codes (Undead no-flame,
Umbraen/Penumbraen no-crown and Void). It then uses a setup's DefaultMotionTable when
available.

A setup can be used with more than one table. The world map keeps each setup's most common
table under `map` and the rest under `alternates`: the human NPC setup alone is paired with 19
tables. A player body's CharGen table becomes its primary, and a world-weenie table it
displaces becomes an alternate, as for the Gear Knight male and the Empyreans. Empyreans also
get the bound table the server swaps in. The idle comes from the primary table. The raw
animation descriptors cover every table, so a server-driven clip from any of them plays.
`datpipe player-setup-seed-self-test` pins these rules without DAT files. Regenerate the
committed map with `re/tools/extract_world_motiontables.py`, or use the live motion-table
harvest for additional observed setups.

Install the resulting corpus through the normal Local content workflow in
[asset-pipeline.md](asset-pipeline.md). Re-exporting into `out/` alone does not replace
the accepted Local artifact.

## Verify in the editor

Launch the client and editor through MCP, enter PIE, and inspect
`ac.RuntimeSkeletalCache.Status <object-id>`. Check the applied raw DID, authoritative
flag, displayed cursor, and retained-part completeness. Use actual live movement,
casts, or activation when validating those behaviors; a skeletal actor count alone
does not prove playback fidelity. Retail owns gameplay and particle state.

The runtime cache pins active meshes and clips. First-use loading may still hold a
pose and then catch up to the current cursor. Transport capacity and invalid source
data preserve the last usable pose. No full-roster visual coverage is claimed.
