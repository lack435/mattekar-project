# Sho gate bell recordings

The bronze-bell strikes `UAcShoGateBellAudio` plays when the Sho ceremonial gate's two bells
(`01000E77`, issue #3452) ring in the wind. They are a few hundred KB of prepared CC0 PCM16, so
this folder tracks them directly. AcBridge.Build.cs stages the manifest and every listed WAV into
Content/Mattekar/Audio/ShoGateBells as UFS files.

- manifest.json: each runtime file and its role. `bell_0` takes ring the lower-hung bell,
  `bell_1` takes the upper one; a strike picks any take of its bell but the last.
- provenance.json: each VCSL source's catalog path, git blob, licence and SHA-256, and each
  output's processing and SHA-256.
- CREDITS.md: per-recording credits.

When a bell rings: `AcShoGateBells` follows each clapper through the same swing the gate's
material draws (`AcWindBellAngle` / `AcWindClapperSwing` in `AcWindField.ush`). A swing out to
the shell is a contact strike; the far end of a smaller swing is sometimes a soft graze, likelier
the nearer it came. Calm and reduced motion still the bells and so silence them; a breeze gives a
few soft tinks a minute and a full storm a busy peal. Strikes play on the World bus at the
clapper with distance falloff, occlusion and reverb, within 45 m of the camera, at most two rings
per bell and four ringing bells. `ac.audio.ShoGateBellVolume` scales them for listening tests.

Do not edit the WAVs, manifest, provenance or credits by hand. The originals and the recipe live
in mattekar-art-lab: `manifests/audio/sho-gate-bell-sources.json` and
`scripts/audio/prepare_sho_gate_bell_audio.py --promote <this checkout>`, which rewrites them.
