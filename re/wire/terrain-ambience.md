# Terrain ambience

Terrain ambience is generated locally. The native client can publish its
resolved plays through the existing `AcSoundEvents` ring. The data comes from
the player's installed portal and cell DATs.

## Data and placement

- A landblock's `FFFF` record contains the 9 x 9 terrain words and height
  indices. The ambient source pass visits the lower 8 x 8 vertices, so a
  shared block boundary contributes one source per vertex. The height index
  resolves through the region's height table.
- In Region `0x13000000` (version 3), the terrain type is
  `(word >> 2) & 0x1F` and the scene slot is `word >> 11`. Use the
  selected terrain type's scene-slot array to find the region scene type.
  The scene type's STB index selects a record in the region's sound part.
  An absent scene slot or STB index contributes no ambient source.
- Each STB record has a SoundTable DID followed by descriptors of five
  fields. In order they are SoundType (u32), volume, base chance, minimum
  interval, and maximum interval (four f32s). Intervals use elapsed
  seconds. The region's day groups and calendar are separate from this
  lookup.
- The client groups nearby vertices by STB index. A vertex contributes full
  weight through 20 m, then `400 / distance_squared` through 120 m.
  Distance includes terrain height. Contributions normalize against the
  total weight of all the participating STBs, including the other terrain
  types near a border.
- Intermittent entries multiply their base chance by the STB's share of
  the total and roll once per due interval. Interval selection uses the
  descriptor's min and max even when a roll produces silence. The descriptor
  volume is passed at playback. Nearby vertices can contribute all eight
  sectors. Other vertices contribute to their compass sector. Each sector
  collects a distance range extending 10 m either side of the vertex.
  Playback selects a sector, jitters its heading within a 22.5 degree arc,
  and uses a squared distance draw within the sector's range.
- A zero base chance identifies a repeating center entry. It uses the
  minimum interval and weights its volume by the same STB share. The center
  entry becomes audible at a weighted volume of 0.03.

## Dispatch

Resolve the SoundType through its installed SoundTable and apply that entry's
probability. The existing SoundManager placement math gives client pan and
gain at full category volume. An ambient dispatch has no object emitter and
has `AC_SOUND_AMBIENT | AC_SOUND_TYPED`; repeats from center also set
`AC_SOUND_FROM_CENTER`. Original View replays the installed PCM through the
dry mix. Native Remastered sends the same stream to its Ambience bus. Each
route applies the player's Ambience control once. The retail-backed
Remastered path keeps its existing ambience producer.

## Stock observations

The 2015-06-12 executable's landblock source pass is at VA `0x531050`,
the weight calculation at `0x5519F0`, and the ambient due-queue pump at
`0x5524A0`. Live disassembly checked the entries and live float reads
confirmed 400, 14400, 0.03 and pi/8 at `0x82015C`, `0x820164`,
`0x820168` and `0x8201C0`, respectively. The per-frame pump continued
while stationary. After a trip from Sanamar into an enclosed dungeon and
back, the source pass visited nine landblocks on the outdoor rebuild.

At a stationary Sanamar hold in cell `0x33D90014`, the retail sound ring
showed ambient types 70, 71, 73, 75 and 76. Examples are Wave DIDs
`0x0A0001F4`, `0x0A00020D` and `0x0A000223`. Dispatch pan covered
-1400 to +1400 and gain covered -5000 to -900 in DirectSound units at full
ambience volume. Individual draws vary between runs.

The SoundManager entry and ring details are in [sound.md](../offsets/sound.md).
