# Weather recordings

The rain bed and thunder takes that `UAcWeatherAudioRenderer` plays on the Weather bus
(issue #2851; how they are used: [docs/weather.md](../../../../../docs/weather.md) "Weather audio").
They are a few MB of prepared CC0 PCM16, so this folder tracks them directly. Unlike the
music bank there is no fetch step. AcBridge.Build.cs stages the manifest and every listed
WAV into Content/Mattekar/Audio/Weather as UFS files.

- manifest.json: each runtime file and its role. `rain` is exactly one looping bed;
  `thunder_near` takes play for bolts under 750 m and `thunder_far` takes beyond.
- provenance.json: each source's Freesound page, author, licence, SHA-256 and size, and each
  output's span, processing and SHA-256.
- CREDITS.md: per-recording credits. Only CC0 1.0 or CC BY 4.0 recordings are accepted.

Do not edit these files by hand. The originals and the reproducible recipe live in
mattekar-art-lab: `manifests/audio/weather-sources.json` and
`scripts/audio/prepare_weather_audio.py --promote <this checkout>`, which rewrites this folder.
