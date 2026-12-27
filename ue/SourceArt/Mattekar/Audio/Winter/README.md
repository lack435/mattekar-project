# Winter

With Winter on (ADR 0062), two recorded layers play on Winter ground: terrain the season
covers, and the existing snow terrain. Default never plays either.

- **Snow crunch** (World bus): one short mono footfall per foot plant while the player moves
  over covered ground, off the drawn road and outside rooms. The level rises with the pace.
  Each step fades the one before it over 80 ms, so a fast run stays in step. Use `ac.audio.SnowCrunchVolume 0` to mute it.
- **Quick snow crunch**: shorter, softer takes for steps closer together than about 150 ms, picked by
  the time between steps alone. The full crunches return above about 172 ms. The closer the steps,
  the softer each one.
- **Winter bed** (Ambience bus): a calm winter-forest loop that stands in for the region's
  terrain ambience while the player is on Winter ground, fading over three seconds as they
  step on or off it. Surf and weather keep playing. Use `ac.audio.WinterBedVolume 0` to give
  the ambience back to the region.

Retail's snow-region ambience was the reference for the mood only; nothing of it is used.
The [CC0 recordings](CREDITS.md) are cut from Freesound HQ MP3 previews. Each crunch is
320 ms, cut so its loudest point comes within about 50 ms of the foot landing. Preparation
gives it a 5 ms fade-in and a decaying tail, matches the takes to one A-weighted loudness,
and limits peaks to 0.14 (-17.1 dBFS), below the wading steps' 0.24. The quick takes start on the
crunches' own onsets, 230 ms long, and have fallen well away when the next foot lands. To regenerate this bank
from the art lab checkout, run

```
python scripts/audio/prepare_surf_audio.py --winter --promote <mattekar-checkout>
```

The AcBridge build copies the prepared bank into Content for playback.
