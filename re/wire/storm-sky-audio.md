# Storm-sky rain audio

The retail outdoor storm-sky script dispatches wave `0x0A00038B` on a
2.8-second repeating interval. The sample uses object id zero, flags zero,
priority 1, authored volume 0.1, pan zero, and gain -2000 in hundredths of a
decibel. The storm-sky scripts that repeat this cue include `0x33000428`,
`0x33000429`, `0x3300042C`, and `0x3300042D`.

In an emitting stock client at `0xDA55001D [78.8, 114.8, 20.005]`, weather
groups 0, 3, and 0 were held at day fraction 0.5625. The settled rings held
zero, six, and zero rain events respectively. Group 3 reported rain intensity
0.95. From the enclosed cell `0x00070156`, the same group and phase reported
cloudy, with zero rain events. Native Original View originally published the
same outdoor weather states but emitted zero rain events in the storm phase.

Native Original View plays the installed wave through its dry presentation
mix while it owns in-world sound, the sky is exposed, and committed weather
is valid, enabled, and rainy. Start when eligible and repeat at the authored
interval. End the local loop on clear weather, a change of audio owner,
entering a sheltered room or portal space, or leaving the world. These local
voices have no native sound-ring delivery to acknowledge. Remastered uses
its authored Weather bus for the rain bed and thunder.
