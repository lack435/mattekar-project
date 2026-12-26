# AdminEnvirons (`0xEA60`)

The server sets the landscape's fog and light, or plays one sound to the player. The message is the opcode and one
little-endian u32 mode (`Handle_Admin__Environs`, `0x55EB40`).

## Fog modes

| Mode | Ambient RGB, level | Fog RGB, end | |
|---|---|---|---|
| 0 | | | clears the fog |
| 1 | (150, 0, 0), 0.4 | (150, 0, 0), 50 m | |
| 2 | (50, 0, 150), 0.3 | (50, 0, 150), 50 m | |
| 3 | (100, 100, 100), 0.4 | (100, 100, 100), 30 m | |
| 4 | (30, 100, 0), 0.3 | (30, 100, 0), 50 m | |
| 5 | (150, 150, 150), 0.8 | (0, 0, 0), 40 m | |
| 6 | as 5 | as 5 | also blanks the radar ([ui-radar.md](ui-radar.md)) |
| 9999 | (100, 100, 100), 0.4 | (100, 100, 100), 30 m | |

The fog always starts at 0 m. Each fog mode sets the override flag (`0x8427A9`) and restarts the blend
(`0x8427B8`) at 0. Mode 0 only clears the flag.

`LScape::UseTime` (`0x5062E0`) applies them while the landscape is loaded. It runs on the region's sky period
(0.8 s in the installed DAT) and refreshes the ambient light on the light period (15 s). Each refresh with the flag
set moves the scheduled value toward the target by the blend, truncating each color channel, and then adds 0.04 to
the blend. At 1.0 the target applies outright, so the fog takes about 20 s to close in. The ambient level blends
after the minimum clamp; the 0.2 share of the sun's strength is still added to objects, and the sun itself is the
schedule's. A fog refresh with no scheduled fog changes nothing. After a clear, each value returns at its next refresh.

`GameSky::Draw` (`0x507A50`) draws the sky with fog on while the flag is set, and leaves out sky objects with
property bit `0x2` (the clouds). The domes stand more than 1,000 m away, so the sky ends as plain fog color.

## Sound modes

Modes `0x65` to `0x7B` play a type of the interface sound table (`0x2000004B`) from the center (`0x551560`) once the
player object exists: `0x65`-`0x72` play types `0x76`-`0x83`, and `0x75`-`0x7B` play `0x84`-`0x8A`. `0x73`, `0x74` and
everything else play nothing. They leave the fog as it is.

## Mattekar

Original View applies the light, fog and sky above. Remastered plays the sounds and shows a fog mode in its own way,
by the user's choice: the mode's fog color goes into the weather's height and volumetric fog with a longer, softer
reach than 50 m, the sky light takes some of its hue, the sun dims and the clouds dissolve. It eases over 4 s, and an
arrival with a mode already set starts with it whole (`FAcAdminFog`). The mode's ambient color and level are not used.
The native backend decodes the message. On the retail backend the client applies the light itself, and Original
View's own fog schedule does not read its override.
