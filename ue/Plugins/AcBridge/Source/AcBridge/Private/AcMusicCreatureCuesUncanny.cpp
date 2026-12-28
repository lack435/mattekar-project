// Creature cues for the uncanny: spirits, constructs, elementals, cursed objects and eldritch
// things (Shadows, Idols, Wisps, Elementals, the Virindi's hollow minions, simulacra and
// touched, Crystals, Zefirs, Gear Knights, the harvest's pumpkins and the cursed toys). A new
// spirit, construct, cursed object or eldritch family's cue goes here. The dispatch and the servant accents stay in
// AcMusicCreatureCues.cpp.

#include "AcMusicRenderer.h"

void FAcMusicRenderer::AddShadowCue(uint64 Bar, int32 Eighth, float GainScale)
{
	// A muted-trumpet sigh every four bars: a long D falling to A, or C to A on alternate
	// spans. No third. Danger holds a vibrato contrabass pedal on the low D under it, and
	// on some spans the sigh rises a half step to the danger palettes' Eb instead of falling.
	const uint32 Span = Variation(Bar / 8);
	const float Side = (Span & 4u) != 0 ? -0.3f : 0.3f;
	if (Bar % 4 == 0 && Eighth == 0)
	{
		AddVoice(ETimbre::TrumpetHarmon, (Span & 1u) != 0 ? 10 : 12, 0.019f * GainScale, 2.5f, Side, false, ELayer::Creature);
		if (bThreatened)
		{
			AddVoice(ETimbre::ContrabassVibrato, -12, 0.020f * GainScale, 4 * EighthsPerBar * EighthSeconds(), -Side,
				false, ELayer::Creature, 0.0f, 0.8f);
		}
	}
	if (Bar % 4 == 1 && Eighth == 4)
	{
		const int32 Fall = bDarkMode && (Span & 2u) != 0 ? 13 : 7;
		AddVoice(ETimbre::TrumpetHarmon, Fall, 0.016f * GainScale, 1.5f, Side, false, ELayer::Creature);
	}
}

void FAcMusicRenderer::AddIdolCue(uint64 Bar, int32 Eighth, float GainScale)
{
	// A tubular-bell toll on the D every eight bars, ringing, answered four bars later on the
	// A, or on the fourth (G) on alternate spans. No third. Danger tolls every four bars and
	// on a rare span answers with the danger palettes' Eb.
	if (Eighth != 0)
	{
		return;
	}
	const uint32 Span = Variation(Bar / 8);
	const float Side = (Span & 4u) != 0 ? -0.2f : 0.2f;
	const uint64 Period = bThreatened ? 4 : 8;
	if (Bar % Period == 0)
	{
		AddVoice(ETimbre::TubularBells, 12, 0.060f * GainScale, 6.0f, Side, false, ELayer::Creature);
	}
	if (Bar % Period == Period / 2)
	{
		const int32 Answer = bDarkMode && (Span & 3u) == 0 ? 13 : (Span & 1u) != 0 ? 17 : 19;
		AddVoice(ETimbre::TubularBells, Answer, 0.048f * GainScale, 6.0f, -Side, false, ELayer::Creature);
	}
}

void FAcMusicRenderer::AddWispCue(uint64 Bar, int32 Eighth, float GainScale)
{
	// A rare glint: one high glockenspiel D (or the A below it on some spans) at a seeded
	// place once every eight bars. Danger adds a bell-tree stroke every four bars.
	const uint32 Span = Variation(Bar / 8);
	const uint64 GlintBar = (Span >> 3) % 8u;
	const int32 GlintEighth = static_cast<int32>((Span >> 6) % 3u) * 2;
	const float Side = (Span & 4u) != 0 ? -0.5f : 0.5f;
	if (Bar % 8 == GlintBar && Eighth == GlintEighth)
	{
		AddVoice(ETimbre::Glockenspiel, (Span & 1u) != 0 ? 31 : 36, 0.048f * GainScale, 2.5f, Side, false, ELayer::Creature);
	}
	if (bThreatened && Bar % 4 == 1 && Eighth == 0)
	{
		AddVoice(ETimbre::BellTree, 0, 0.036f * GainScale, 2.0f, -Side, false, ELayer::Creature);
	}
}

void FAcMusicRenderer::AddElementalCue(uint64 Bar, int32 Eighth, float GainScale)
{
	// The elementals of no single element: a quiet Renaissance-organ open fifth (D and A)
	// swelling in every eight bars. Danger adds the octave above, swelling in a bar later and
	// again four bars on.
	const uint32 Span = Variation(Bar / 8);
	const float Side = (Span & 4u) != 0 ? -0.3f : 0.3f;
	if (Bar % 8 == 0 && Eighth == 0)
	{
		const float Hold = 3 * EighthsPerBar * EighthSeconds();
		AddVoice(ETimbre::RenaissanceOrgan, 0, 0.012f * GainScale, Hold, -Side, false, ELayer::Creature, 0.0f, 0.8f);
		AddVoice(ETimbre::RenaissanceOrgan, 7, 0.010f * GainScale, Hold, Side, false, ELayer::Creature, 0.0f, 0.8f);
	}
	if (bThreatened && (Bar % 8 == 1 || Bar % 8 == 4) && Eighth == 0)
	{
		AddVoice(ETimbre::RenaissanceOrgan, 12, 0.007f * GainScale, 2 * EighthsPerBar * EighthSeconds(), 0.0f, false,
			ELayer::Creature, 0.0f, 1.0f);
	}
}

void FAcMusicRenderer::AddFireElementalCue(uint64 Bar, int32 Eighth, float GainScale)
{
	// Embers: a slow baritone-sax subtone swell every three bars, on the D or the A below it
	// by seed. No third. Danger adds a bass drum's crescendo rolling up every four bars.
	const float Side = (Variation(Bar / 8) & 4u) != 0 ? -0.25f : 0.25f;
	if (Bar % 3 == 0 && Eighth == 0)
	{
		AddVoice(ETimbre::BaritoneSaxSubtone, (Variation(Bar) & 1u) != 0 ? -5 : 0, 0.032f * GainScale, 3.2f, Side, false,
			ELayer::Creature, 0.0f, 1.2f);
	}
	if (bThreatened && Bar % 4 == 1 && Eighth == 0)
	{
		AddVoice(ETimbre::BassDrumCrescendo, 0, 0.032f * GainScale, 6.0f, -Side, false, ELayer::Creature);
	}
}

void FAcMusicRenderer::AddFrostElementalCue(uint64 Bar, int32 Eighth, float GainScale)
{
	// Hoarfrost: a cold, breathy chalumeau clarinet swell every three bars, on the D or the A
	// above it by seed. No third. Danger adds a soft gong stroke every six bars.
	const float Side = (Variation(Bar / 8) & 4u) != 0 ? -0.25f : 0.25f;
	if (Bar % 3 == 0 && Eighth == 0)
	{
		AddVoice(ETimbre::ClarinetChalumeau, (Variation(Bar) & 1u) != 0 ? 7 : 0, 0.030f * GainScale, 3.0f, Side, false,
			ELayer::Creature, 0.0f, 0.8f);
	}
	if (bThreatened && Bar % 6 == 2 && Eighth == 0)
	{
		AddVoice(ETimbre::ConcertGong, 0, 0.025f * GainScale, 6.0f, -Side, false, ELayer::Creature);
	}
}

void FAcMusicRenderer::AddLightningElementalCue(uint64 Bar, int32 Eighth, float GainScale)
{
	// Thunder rolling away: every three bars a cascade of five to seven timpani strokes on D,
	// A and C, each a little later and softer than the one before. No third. Danger rolls
	// longer cascades every second bar.
	static constexpr int32 Drums[5] = {-12, -5, -2, 0, 7};
	if (Eighth != 0 || Bar % (bThreatened ? 2 : 3) != 0)
	{
		return;
	}
	const uint32 Roll = Variation(Bar);
	const int32 Strokes = (bThreatened ? 6 : 5) + static_cast<int32>(Roll % 3u);
	const float Side = (Roll & 8u) != 0 ? -0.3f : 0.3f;
	float When = 0.0f;
	float Gain = 0.060f;
	for (int32 Stroke = 0; Stroke < Strokes; ++Stroke)
	{
		AddVoice(ETimbre::TimpaniCascade, Drums[(Roll >> (4 + 3 * Stroke)) % 5u], Gain * GainScale, 1.2f,
			Side * (Stroke % 2 == 0 ? 1.0f : -0.5f), false, ELayer::Creature, When);
		When += 0.07f + 0.03f * Stroke;
		Gain *= 0.78f;
	}
}

void FAcMusicRenderer::AddAcidElementalCue(uint64 Bar, int32 Eighth, float GainScale)
{
	// Verdancy gone sour, but never sour: a group of short bagpipe-drone swells, two or three
	// beats each, moving D to A and home to D (sometimes through G, or up through C to the
	// high D), every six bars, the last D doubled an octave down. No third. Danger brings
	// shorter swells every five bars with the A3 layered with each D.
	static constexpr int32 Shapes[4][4] = {{0, 7, 0, -1}, {0, 7, 0, -1}, {0, 5, 7, 0}, {0, 7, 10, 12}};
	const uint64 Period = bThreatened ? 5 : 6;
	const uint32 Group = Variation(Bar / Period);
	const int32 (&Shape)[4] = Shapes[Group & 3u];
	const int32 Index = static_cast<int32>(Bar % Period);
	if (Eighth != 0 || Index > 3 || Shape[Index] < 0)
	{
		return;
	}
	int32 Tone = Shape[Index];
	// Its highest recording is G3 (MIDI 55): where a score's key lifts the climb's top past its
	// reach, the C and the D it climbs to sound an octave lower. Both, though in E the C alone
	// would fit: a C left up there would fall ten semitones to its D instead of stepping home.
	if (Tone > 7 && ScoreParameters.RootMidi + 12 > 55 + 8)
	{
		Tone -= 12;
	}
	const uint32 Swell = Variation(Bar);
	const int32 Beats = bThreatened ? 1 + static_cast<int32>(Swell & 1u) : 2 + static_cast<int32>(Swell & 1u);
	const float Seconds = Beats * 3 * NormalizedEighthSeconds();
	const float Side = (Group & 16u) != 0 ? -0.2f : 0.2f;
	AddVoice(ETimbre::BagpipeDrone, Tone, 0.030f * GainScale, Seconds, Side, false, ELayer::Creature, 0.0f, Seconds * 0.4f);
	const bool bLast = Index == 3 || Shape[Index + 1] < 0;
	// The bagpipe drone's lowest recording is G2 (MIDI 43): where a score's key drops the root,
	// the octave-down doubling is left out rather than stretched.
	if (bLast && Tone % 12 == 0 && ScoreParameters.RootMidi + Tone - 12 >= 43 - 8)
	{
		AddVoice(ETimbre::BagpipeDrone, Tone - 12, 0.018f * GainScale, Seconds, -Side, false, ELayer::Creature, 0.0f,
			Seconds * 0.4f);
	}
	if (bThreatened && Tone % 12 == 0)
	{
		AddVoice(ETimbre::BagpipeDrone, 7, 0.020f * GainScale, Seconds, -Side, false, ELayer::Creature, 0.0f,
			Seconds * 0.4f);
	}
}

void FAcMusicRenderer::AddHollowMinionCue(uint64 Bar, int32 Eighth, float GainScale)
{
	// A saxello call every four bars: D rising to A, or A rising to D on some spans. No third.
	// Danger adds cajon knocks on alternate bars.
	const uint32 Span = Variation(Bar / 8);
	const bool bRise = (Span & 1u) != 0;
	if (Bar % 4 == 1 && Eighth == 0)
	{
		AddVoice(ETimbre::Saxello, bRise ? 7 : 12, 0.034f * GainScale, 0.9f, 0.3f, false, ELayer::Creature);
	}
	if (Bar % 4 == 1 && Eighth == 3)
	{
		AddVoice(ETimbre::Saxello, bRise ? 12 : 19, 0.029f * GainScale, 1.2f, 0.3f, false, ELayer::Creature);
	}
	if (bThreatened && Bar % 2 == 0 && (Eighth == 0 || Eighth == 3))
	{
		AddVoice(ETimbre::Cajon, 0, (Eighth == 0 ? 0.045f : 0.034f) * GainScale, 0.3f, -0.3f, false, ELayer::Creature);
	}
}

void FAcMusicRenderer::AddSimulacrumCue(uint64 Bar, int32 Eighth, float GainScale)
{
	// Two Nyunga Nyunga mbira plucks every two bars, A then D (or D then E on some spans). No
	// third. Danger adds a muted cowbell on alternate bars.
	const uint32 Span = Variation(Bar / 8);
	if (Bar % 2 == 0 && Eighth == 0)
	{
		AddVoice(ETimbre::MbiraNyunga, (Span & 1u) != 0 ? 12 : 7, 0.099f * GainScale, 1.0f, 0.25f, false, ELayer::Creature);
	}
	if (Bar % 2 == 0 && Eighth == 2)
	{
		AddVoice(ETimbre::MbiraNyunga, (Span & 1u) != 0 ? 14 : 12, 0.079f * GainScale, 1.0f, -0.25f, false, ELayer::Creature);
	}
	if (bThreatened && Bar % 2 == 1 && Eighth == 3)
	{
		AddVoice(ETimbre::Cowbell, 0, 0.066f * GainScale, 0.4f, 0.35f, false, ELayer::Creature);
	}
}

void FAcMusicRenderer::AddCrystalCue(uint64 Bar, int32 Eighth, float GainScale)
{
	// A cold glint: one high tubular-glockenspiel D at a seeded place in each eight bars, and
	// on some spans an E four bars after it, with long silences between. Danger adds
	// triangle ticks.
	const uint32 Span = Variation(Bar / 8);
	const uint64 StrikeBar = (Span >> 3) % 4u;
	const int32 StrikeEighth = static_cast<int32>((Span >> 6) % 3u) * 2;
	const float Side = (Span & 4u) != 0 ? -0.4f : 0.4f;
	if (Bar % 8 == StrikeBar && Eighth == StrikeEighth)
	{
		AddVoice(ETimbre::TubularGlockenspiel, 36, 0.120f * GainScale, 3.0f, Side, false, ELayer::Creature);
	}
	if ((Span & 1u) != 0 && Bar % 8 == StrikeBar + 4 && Eighth == StrikeEighth)
	{
		AddVoice(ETimbre::TubularGlockenspiel, 38, 0.096f * GainScale, 3.0f, -Side, false, ELayer::Creature);
	}
	if (bThreatened && Bar % 2 == 1 && Eighth == 3)
	{
		AddVoice(ETimbre::Triangle, 0, 0.030f * GainScale, 0.8f, -Side, false, ELayer::Creature);
	}
}

void FAcMusicRenderer::AddZefirCue(uint64 Bar, int32 Eighth, float GainScale)
{
	// Air: two to four staccato-ocarina blips on the high A, D, E and G, scattered at seeded
	// places across each four bars and panned wide. No third. Danger adds a siren-whistle gust.
	static constexpr int32 Tones[4] = {31, 36, 38, 41};
	const uint32 Figure = Variation(Bar / 4);
	const uint32 Pitches = Variation(Bar / 4 + 7919u);
	const int32 Blips = 2 + static_cast<int32>(Figure % 3u);
	for (int32 Blip = 0; Blip < Blips; ++Blip)
	{
		const uint32 Place = Figure >> (2 + 6 * Blip);
		if (Bar % 4 == (Place & 3u) && Eighth == static_cast<int32>((Place >> 2) % 6u))
		{
			AddVoice(ETimbre::OcarinaStaccato, Tones[(Pitches >> (2 * Blip)) & 3u], 0.030f * GainScale, 0.3f,
				Blip % 2 == 0 ? -0.7f : 0.7f, false, ELayer::Creature);
		}
	}
	if (bThreatened && Bar % 4 == 2 && Eighth == 0)
	{
		AddVoice(ETimbre::SirenWhistle, 0, 0.020f * GainScale, 1.5f, 0.3f, false, ELayer::Creature);
	}
}

void FAcMusicRenderer::AddGearKnightCue(uint64 Bar, int32 Eighth, float GainScale)
{
	// Clockwork: a straight-muted trumpet call in even eighths, two on the D, two on the A below
	// it, two on the D above, every four bars. No third. Danger adds timpani-snare taps.
	static constexpr int32 Tones[3] = {12, 7, 24};
	if (Bar % 4 == 0 && Eighth < 6)
	{
		AddVoice(ETimbre::TrumpetStraightMute, Tones[Eighth / 2], (Eighth % 2 == 0 ? 0.075f : 0.060f) * GainScale, 0.25f,
			0.2f, false, ELayer::Creature);
	}
	if (bThreatened && Bar % 2 == 1 && (Eighth == 0 || Eighth == 3))
	{
		AddVoice(ETimbre::TimpaniSnare, 0, (Eighth == 0 ? 0.045f : 0.035f) * GainScale, 0.4f, -0.3f, false, ELayer::Creature);
	}
}

void FAcMusicRenderer::AddHarvestCue(uint64 Bar, int32 Eighth, float GainScale)
{
	// Hollow gourd knocks: traditional-mallet balafon on the D, then its A or the D above by
	// span, every two bars, with a third knock on some figures. No third. Danger adds a log drum.
	const uint32 Span = Variation(Bar / 8);
	const uint32 Figure = Variation(Bar / 2);
	if (Bar % 2 == 0 && (Eighth == 0 || Eighth == 2 || ((Figure & 1u) != 0 && Eighth == 3)))
	{
		const int32 Tone = Eighth == 0 ? 12 : Eighth == 2 ? ((Span & 1u) != 0 ? 24 : 19) : 12;
		AddVoice(ETimbre::BalafonTraditional, Tone, (Eighth == 0 ? 0.108f : 0.086f) * GainScale, 0.5f,
			Eighth == 2 ? -0.3f : 0.3f, false, ELayer::Creature);
	}
	if (bThreatened && Bar % 2 == 1 && (Eighth == 1 || Eighth == 4))
	{
		AddVoice(ETimbre::LogDrum, 0, (Eighth == 1 ? 0.045f : 0.034f) * GainScale, 0.5f, -0.3f, false, ELayer::Creature);
	}
}

void FAcMusicRenderer::AddToysCue(uint64 Bar, int32 Eighth, float GainScale)
{
	// A cursed music box: a slow FM-clavi figure on the high D, A and D above every four bars,
	// winding down as it plays (each note lands a little later than the last, by a seeded
	// amount) and now and then dropping a note. No third. Danger adds a low toy-whistle fall.
	static constexpr int32 Tunes[2][5] = {{24, 31, 36, 31, 24}, {36, 31, 24, 31, 36}};
	const uint32 Span = Variation(Bar / 8);
	const uint32 Figure = Variation(Bar / 4 + 104729u);
	const int32 Note = Eighth;
	if (Bar % 4 == 0 && Note < 5 && ((Figure >> (3 * Note)) & 7u) != 0)
	{
		const float Drift = 0.05f * Note * Note * (0.6f + 0.4f * ((Figure >> 16) & 15u) / 15.0f);
		AddVoice(ETimbre::Clavisynth, Tunes[Span & 1u][Note], (0.038f - 0.004f * Note) * GainScale, 0.8f,
			Note % 2 == 0 ? -0.25f : 0.25f, false, ELayer::Creature, NormalizedEighthSeconds() * Drift);
	}
	if (bThreatened && Bar % 4 == 2 && Eighth == 0)
	{
		AddVoice(ETimbre::ToyWhistle, 0, 0.020f * GainScale, 1.5f, 0.3f, false, ELayer::Creature);
	}
}
