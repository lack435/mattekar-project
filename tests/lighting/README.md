# Lighting visual baselines

The canonical live scenes are declared in `visual/scenes.json`. They cover
Holtburg at midday, transition, and night plus the Town Portal Network,
Marketplace, and Arwic Mines.

Retail-derived screenshots are private runtime evidence and MUST NOT be
committed. The capture and report defaults stay under `ue/Saved`:

- acclient: `ue/Saved/LightingBaseline/acclient/<capture_name>.png`
- Mattekar: `ue/Saved/Screenshots/WindowsEditor/<capture_name>.png`
- metadata: `ue/Saved/LightingBaseline/metadata/<capture_name>.json`
- report: `ue/Saved/LightingBaseline/report/`

## Capture one scene

1. Start the client with the `ac-bridge` `launch_client` tool and travel using
   the scene's declared method.
2. Do not move or turn after arrival. For an outdoor scene, call
   `set_client_lighting_phase` with the scene's declared `time_control.phase`,
   then wait for the sky and streaming to settle. This asks AC's own region
   lighting code for that phase; it is not a synthetic RGB override.
3. Record `get_player` and `get_status` (including its `lighting` object) in the
   scene metadata JSON.
4. Call `capture_client_frame` with the scene's `capture_name`.
5. Launch the Mattekar `-game` mirror at 1280x720 with MCP enabled, confirm its
   Lumen/VSM and exposure settings, then call `game_ac_screenshot viewport
   <capture_name>`.
6. Record the returned client and Mattekar capture paths plus renderer settings
   in metadata. Use UTC ISO-8601 for `captured_at_utc`.
7. After the outdoor capture set, call `set_client_lighting_phase` with
   `restore=true` even if a capture failed. This invalidates the temporary day
   origin and forces AC's normal GameTime/LScape recomposition.

The required metadata keys are `scene_id`, `captured_at_utc`, `player`,
`lighting`, and `mattekar`. Additional capture/tool output should be retained;
the report intentionally accepts additive fields.

Build the fail-closed diagnostic report:

```text
python tools/lighting/visual_report.py
```

The numeric measurements expose crushed shadows and clipping, but they are not
pixel-match gates. Review the paired images against each scene's committed
intent. Metrics use the normalized central-world crop declared in `scenes.json`;
this excludes acclient's legacy UI chrome and applies the same region to the UE
capture. Arrival positions are pinned in the manifest; camera framing remains
renderer-owned, so the report deliberately does not assume pixel alignment.
