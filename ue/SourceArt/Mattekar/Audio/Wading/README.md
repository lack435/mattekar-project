# Player wading

The remastered World mix follows the player's waterline with a continuous
blend of open-river wading and the wash of a sailing boat's bow wave.
It rises with speed and depth and fades when travel stops. Each new run
alternates between two 16.1 second loops cut from separate stretches of
both recordings. In the shallows each foot adds its own splash, loudest
as it lands. The next foot fades it, and very quick feet splash more
softly. At waist depth the recording supplies its own strokes.

Use `ac.audio.WadingVolume 0` to mute these sounds and `ac.audio.WadingVolume 1`
to restore the default.

The [CC0 recordings](CREDITS.md) are cut from Freesound HQ MP3 previews.
The recipe filters low rumble and mixes the wash into each loop before
limiting and crossfading the ends. It matches the individual splashes in
loudness and caps peaks at -12.4 dBFS to leave room for combat cues.
To regenerate this bank from the art lab checkout, run

```
python scripts/audio/prepare_surf_audio.py --wading --promote <mattekar-checkout>
```

The AcBridge build copies the prepared bank into Content for playback.
