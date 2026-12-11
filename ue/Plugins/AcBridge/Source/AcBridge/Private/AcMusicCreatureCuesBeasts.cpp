// Creature cues for the beasts: animals, insects and the other creatures of the wild that
// hunt, graze or swarm (Olthoi, Grievvers, Shreth, Ursuin, Mattekars, the sharks, mites and
// their kin). A new animal or insect family's cue goes here. The dispatch and the servant
// accents stay in AcMusicCreatureCues.cpp.

#include "AcMusicRenderer.h"

void FAcMusicRenderer::AddGrievverCue(uint64 Bar, int32 Eighth, float GainScale)
{
	// A skitter of quick violin spiccato, three or four eighths at a seeded place every two
	// bars, drawn from D, E, G, A, C (no third). Danger adds a ratchet every four bars.
	static constexpr int32 Tones[6] = {12, 14, 17, 19, 22, 24};
	const float Side = (Variation(Bar / 8) & 4u) != 0 ? -0.45f : 0.45f;
	if (Bar % 2 == 0)
	{
		const uint32 Figure = Variation(Bar / 2);
		const int32 Start = static_cast<int32>(Figure % 3u);
		const int32 Count = 3 + static_cast<int32>((Figure >> 2) & 1u);
		const int32 Step = Eighth - Start;
		if (Step >= 0 && Step < Count)
		{
			const int32 Tone = Tones[((Figure >> (4 + 3 * Step)) & 7u) % 6u];
			AddVoice(ETimbre::ViolinSpiccato, Tone, (Step == 0 ? 0.060f : 0.048f) * GainScale, 0.3f,
				Step % 2 == 0 ? Side : -Side * 0.5f, false, ELayer::Creature);
		}
	}
	if (bThreatened && Bar % 4 == 3 && Eighth == 0)
	{
		AddVoice(ETimbre::Ratchet, 0, 0.045f * GainScale, 1.0f, -Side, false, ELayer::Creature);
	}
}

void FAcMusicRenderer::AddOlthoiCue(uint64 Bar, int32 Eighth, float GainScale)
{
	// The hive's swarm, darker: every third bar a short burst of cello-section tremolo, two or
	// three low tones a semitone or a whole tone apart around A2-C3, swelling in a step apart
	// and gone in about two seconds. Danger brings shorter bursts every second bar and a slow
	// rub on the bass drum's head every four bars.
	static constexpr int32 Clusters[4][3] = {{-5, -4, -2}, {-4, -2, -5}, {-5, -3, -4}, {-2, -4, -5}};
	const uint32 Span = Variation(Bar / 8);
	const float Side = (Span & 4u) != 0 ? -0.3f : 0.3f;
	if (Eighth == 0 && Bar % (bThreatened ? 2 : 3) == 0)
	{
		const uint32 Burst = Variation(Bar);
		const int32 (&Cluster)[3] = Clusters[Burst & 3u];
		const int32 Count = (Burst & 4u) != 0 ? 3 : 2;
		const float Hold = bThreatened ? 1.4f : 2.0f;
		for (int32 Voice = 0; Voice < Count; ++Voice)
		{
			AddVoice(ETimbre::CelloTremolo, Cluster[Voice], (Voice == 0 ? 0.040f : 0.032f) * GainScale, Hold,
				Side * (1.0f - Voice), false, ELayer::Creature, 0.12f * Voice, bThreatened ? 0.25f : 0.35f);
		}
	}
	if (bThreatened && Bar % 4 == 2 && Eighth == 0)
	{
		AddVoice(ETimbre::DrumRub, 0, 0.040f * GainScale, 2.0f, -Side * 0.5f, false, ELayer::Creature);
	}
}

void FAcMusicRenderer::AddShrethCue(uint64 Bar, int32 Eighth, float GainScale)
{
	// A soft balafon figure on D, A and the D above, one of three shapes per span, every two
	// bars. No third. Danger adds quick bongo pairs on the off-beat.
	static constexpr int32 Shapes[3][3] = {{12, 19, 24}, {24, 19, 12}, {12, 24, 19}};
	static constexpr int32 Steps[3] = {0, 2, 3};
	const uint32 Span = Variation(Bar / 8);
	if (Bar % 2 == 0)
	{
		const int32 (&Shape)[3] = Shapes[Span % 3u];
		for (int32 Index = 0; Index < 3; ++Index)
		{
			if (Eighth == Steps[Index])
			{
				AddVoice(ETimbre::Balafon, Shape[Index], (Index == 0 ? 0.062f : 0.050f) * GainScale, 0.6f,
					Index == 1 ? 0.3f : -0.3f, false, ELayer::Creature);
			}
		}
	}
	if (bThreatened && Eighth == 4)
	{
		AddVoice(ETimbre::Bongo, 0, 0.043f * GainScale, 0.3f, 0.4f, false, ELayer::Creature);
		AddVoice(ETimbre::Bongo, 0, 0.033f * GainScale, 0.3f, 0.4f, false, ELayer::Creature, NormalizedEighthSeconds() * 0.5f);
	}
}

void FAcMusicRenderer::AddArmoredilloCue(uint64 Bar, int32 Eighth, float GainScale)
{
	// A rolling shell: three slow mbira plucks down (or up) through A, G and D every four bars,
	// and a lone A between. Fourths and fifths only. Danger adds a yarn-mallet brake drum.
	static constexpr int32 Roll[3] = {19, 17, 12};
	const uint32 Span = Variation(Bar / 8);
	const bool bUp = (Span & 1u) != 0;
	if (Bar % 4 == 0 && Eighth % 2 == 0 && Eighth < 6)
	{
		const int32 Index = bUp ? 2 - Eighth / 2 : Eighth / 2;
		AddVoice(ETimbre::Mbira, Roll[Index], (Eighth == 0 ? 0.099f : 0.081f) * GainScale, 1.2f, -0.25f, false,
			ELayer::Creature);
	}
	if (Bar % 4 == 2 && Eighth == 3)
	{
		AddVoice(ETimbre::Mbira, 7, 0.081f * GainScale, 1.2f, 0.25f, false, ELayer::Creature);
	}
	if (bThreatened && Bar % 2 == 1 && Eighth == 0)
	{
		AddVoice(ETimbre::BrakeDrum, 0, 0.054f * GainScale, 0.8f, 0.35f, false, ELayer::Creature);
	}
}

void FAcMusicRenderer::AddRatCue(uint64 Bar, int32 Eighth, float GainScale)
{
	// A skitter: three short, high Italian-harpsichord notes (D, E, G, A, C) at a seeded place
	// every two bars. No third. Danger adds soft snare taps on the next bar.
	static constexpr int32 Tones[5] = {12, 14, 17, 19, 22};
	if (Bar % 2 == 0)
	{
		const uint32 Figure = Variation(Bar / 2);
		const int32 Step = Eighth - static_cast<int32>(Figure % 3u);
		if (Step >= 0 && Step < 3)
		{
			AddVoice(ETimbre::HarpsichordItalian, Tones[((Figure >> (4 + 3 * Step)) & 7u) % 5u],
				(Step == 0 ? 0.048f : 0.038f) * GainScale, 0.3f, Step == 1 ? -0.4f : 0.4f, false, ELayer::Creature);
		}
	}
	if (bThreatened && Bar % 2 == 1 && Eighth >= 3 && Eighth <= 5)
	{
		AddVoice(ETimbre::SnareTap, 0, (Eighth == 3 ? 0.041f : 0.031f) * GainScale, 0.3f, -0.3f, false, ELayer::Creature);
	}
}

void FAcMusicRenderer::AddNiffisCue(uint64 Bar, int32 Eighth, float GainScale)
{
	// A breath: two slow harmonica swells every two bars, drawn from A, D and the A above,
	// one pair per span. No third. Danger adds a quiet cabasa rub (it is very bright).
	static constexpr int32 Pairs[4][2] = {{7, 12}, {12, 19}, {19, 12}, {12, 7}};
	const uint32 Span = Variation(Bar / 8);
	const int32 (&Pair)[2] = Pairs[Span & 3u];
	if (Bar % 2 == 0 && (Eighth == 0 || Eighth == 3))
	{
		AddVoice(ETimbre::Harmonica, Pair[Eighth == 0 ? 0 : 1], (Eighth == 0 ? 0.021f : 0.018f) * GainScale, 1.4f,
			Eighth == 0 ? -0.3f : 0.3f, false, ELayer::Creature, 0.0f, 0.5f);
	}
	if (bThreatened && Bar % 4 == 1 && Eighth == 3)
	{
		AddVoice(ETimbre::Cabasa, 0, 0.010f * GainScale, 0.6f, 0.4f, false, ELayer::Creature);
	}
}

void FAcMusicRenderer::AddReedsharkCue(uint64 Bar, int32 Eighth, float GainScale)
{
	// Piercing jabs, kept under the tune: a solo-violin spiccato stab high on A, C, D or E at a
	// seeded eighth of every four (one group in four rests), some doubled a sixteenth later.
	// No third. Danger stabs in every two eighths, mostly doubled, the first one accented.
	static constexpr int32 Tones[4] = {19, 22, 24, 26};
	const int32 Group = bThreatened ? 2 : 4;
	const uint64 Index = Bar * static_cast<uint64>(NormalizedEighthsPerBar()) + static_cast<uint64>(Eighth);
	const uint32 Figure = Variation(Index / static_cast<uint64>(Group));
	if (static_cast<int32>(Index % static_cast<uint64>(Group)) != static_cast<int32>(Figure % static_cast<uint32>(Group))
		|| (!bThreatened && ((Figure >> 2) & 3u) == 0u))
	{
		return;
	}
	const float Pan = ((Figure >> 4) & 1u) != 0 ? 0.25f : -0.25f;
	const float Accent = bThreatened ? 1.4f : 1.0f;
	AddVoice(ETimbre::SoloViolinSpiccato, Tones[(Figure >> 5) & 3u], 0.080f * Accent * GainScale, 0.12f, Pan, false,
		ELayer::Creature);
	const uint32 Double = (Figure >> 7) % 10u;
	if (Double < (bThreatened ? 7u : 3u))
	{
		AddVoice(ETimbre::SoloViolinSpiccato, Tones[(Figure >> 10) & 3u], 0.066f * GainScale, 0.12f, -Pan * 0.6f, false,
			ELayer::Creature, NormalizedEighthSeconds() * 0.5f);
	}
}

void FAcMusicRenderer::AddUrsuinCue(uint64 Bar, int32 Eighth, float GainScale)
{
	// A lumbering two-step: staccato tuba on the D then the A below every other bar, the
	// second step a beat late on some spans, with the bars between at rest. No third. Danger
	// adds a rope snare with its snares off.
	const uint32 Span = Variation(Bar / 8);
	const int32 Second = (Span & 1u) != 0 ? 4 : 3;
	if (Bar % 2 == 0 && Eighth == 0)
	{
		AddVoice(ETimbre::TubaStaccato, 0, 0.048f * GainScale, 0.6f, -0.1f, false, ELayer::Creature);
	}
	if (Bar % 2 == 0 && Eighth == Second)
	{
		// The staccato tuba's lowest recording is D3 (MIDI 50): where a score's key drops the
		// root, the step goes to the fifth above instead of the fourth below.
		const int32 Step = ScoreParameters.RootMidi - 5 >= 50 - 8 ? -5 : 7;
		AddVoice(ETimbre::TubaStaccato, Step, 0.042f * GainScale, 0.6f, 0.1f, false, ELayer::Creature);
	}
	if (bThreatened && Bar % 2 == 1 && (Eighth == 0 || Eighth == 3))
	{
		AddVoice(ETimbre::RopeSnareOff, 0, (Eighth == 0 ? 0.032f : 0.024f) * GainScale, 0.5f, 0.3f, false, ELayer::Creature);
	}
}

void FAcMusicRenderer::AddGromnieCue(uint64 Bar, int32 Eighth, float GainScale)
{
	// Chirps: two or three staccato piccolo notes on the high A, D and A at a seeded place
	// once in four bars, with lots of space. No third. Danger adds agogo clacks.
	static constexpr int32 Tones[3] = {31, 36, 43};
	const uint32 Figure = Variation(Bar / 4);
	const uint64 ChirpBar = Figure % 4u;
	const int32 Start = static_cast<int32>((Figure >> 2) % 3u);
	const int32 Count = 2 + static_cast<int32>((Figure >> 4) & 1u);
	const int32 Step = Eighth - Start;
	if (Bar % 4 == ChirpBar && Step >= 0 && Step < Count)
	{
		AddVoice(ETimbre::PiccoloStaccato, Tones[((Figure >> (5 + 2 * Step)) & 3u) % 3u],
			(Step == 0 ? 0.042f : 0.034f) * GainScale, 0.3f, Step == 1 ? -0.45f : 0.45f, false, ELayer::Creature);
	}
	if (bThreatened && Bar % 2 == 1 && (Eighth == 0 || Eighth == 2))
	{
		AddVoice(ETimbre::Agogo, 0, (Eighth == 0 ? 0.036f : 0.028f) * GainScale, 0.4f, -0.35f, false, ELayer::Creature);
	}
}

void FAcMusicRenderer::AddShallowsSharkCue(uint64 Bar, int32 Eighth, float GainScale)
{
	// Circling: a viola-pizzicato pulse on D and the A above it, one pair per bar, quickening
	// to four notes a bar under danger, with a brief soft cymbal splash every four bars (a
	// splash, never a swell). No third.
	const bool bPulse = bThreatened ? (Eighth == 0 || Eighth == 2 || Eighth == 3 || Eighth == 5) : (Eighth == 0 || Eighth == 3);
	if (bPulse)
	{
		const int32 Tone = bThreatened ? (Eighth == 0 || Eighth == 3 ? 12 : 19) : (Eighth == 0 ? 12 : 19);
		AddVoice(ETimbre::ViolaPizzicato, Tone, (Eighth == 0 ? 0.040f : 0.032f) * GainScale, 0.5f,
			Eighth < 3 ? -0.3f : 0.3f, false, ELayer::Creature);
	}
	if (bThreatened && Bar % 4 == 3 && Eighth == 0)
	{
		AddVoice(ETimbre::ClashCymbal, 0, 0.016f * GainScale, 0.6f, 0.4f, false, ELayer::Creature);
	}
}

void FAcMusicRenderer::AddSlithisCue(uint64 Bar, int32 Eighth, float GainScale)
{
	// Irregular groups of three or five quick staccato-clarinet notes on D and the A above,
	// at a seeded place every two bars. No third. Danger adds a low, sparse flexatone warble.
	const uint32 Figure = Variation(Bar / 2);
	if (Bar % 2 == 0 && Eighth == static_cast<int32>(Figure % 3u))
	{
		const int32 Count = (Figure & 8u) != 0 ? 5 : 3;
		for (int32 Note = 0; Note < Count; ++Note)
		{
			const int32 Tone = ((Figure >> (4 + Note)) & 1u) != 0 ? 19 : 12;
			AddVoice(ETimbre::ClarinetStaccato, Tone, (Note == 0 ? 0.043f : 0.033f) * GainScale, 0.25f,
				Note % 2 == 0 ? 0.3f : -0.3f, false, ELayer::Creature, NormalizedEighthSeconds() * Note * 0.5f);
		}
	}
	if (bThreatened && Bar % 4 == 3 && Eighth == 3)
	{
		AddVoice(ETimbre::Flexatone, 0, 0.015f * GainScale, 1.2f, -0.4f, false, ELayer::Creature);
	}
}

void FAcMusicRenderer::AddEaterBurst(uint32 Figure, int32 Count, float Gain, bool bAccent)
{
	static constexpr int32 Tones[8] = {12, 14, 17, 19, 22, 24, 26, 31};
	float When = 0.0f;
	for (int32 Stab = 0; Stab < Count; ++Stab)
	{
		const uint32 Touch = Variation(Figure + static_cast<uint32>(Stab) * 977u);
		const bool bLoud = bAccent && Stab == 0;
		// Held 0.15-0.3 s, then the dampers fall.
		const float Hold = 0.15f + 0.15f * static_cast<float>(Touch % 16u) / 15.0f;
		AddVoice(bLoud ? ETimbre::GrandPianoAccent : ETimbre::GrandPianoStaccato, Tones[(Touch >> 4) % 8u],
			Gain * (0.75f + 0.25f * static_cast<float>((Touch >> 8) % 8u) / 7.0f), Hold,
			-0.4f + 0.8f * static_cast<float>((Touch >> 12) % 9u) / 8.0f, false, ELayer::Creature, When);
		When += 0.12f * (0.85f + 0.35f * static_cast<float>((Touch >> 16) % 8u) / 7.0f);
	}
}

void FAcMusicRenderer::AddEaterCue(uint64 Bar, int32 Eighth, float GainScale)
{
	// Frantic jaws, heard as an accent: a burst of two to four grand-piano staccato stabs on
	// D, E, G, A and C (D4-A5) at a seeded eighth every three or four bars, silent between.
	// No third. Danger snaps every second bar, three to five stabs, the first one struck hard.
	const uint32 Cycle = Variation(Bar / 7);
	const uint64 Second = 3 + (Cycle & 1u);
	const bool bBurstBar = bThreatened ? Bar % 2 == 0 : (Bar % 7 == 0 || Bar % 7 == Second);
	const uint32 Figure = Variation(Bar * 31 + 7);
	if (!bBurstBar || Eighth != static_cast<int32>(Figure % 4u))
	{
		return;
	}
	const int32 Count = bThreatened ? 3 + static_cast<int32>((Figure >> 2) % 3u) : 2 + static_cast<int32>((Figure >> 2) % 3u);
	AddEaterBurst(Figure, Count, (bThreatened ? 0.030f : 0.027f) * GainScale, bThreatened);
}

void FAcMusicRenderer::AddMattekarCue(uint64 Bar, int32 Eighth, float GainScale)
{
	// A snarl: an old-trombone fall onto the D, or onto the A below on some spans, every four
	// bars. No third. Danger adds a sparse gong scrape.
	const uint32 Span = Variation(Bar / 8);
	if (Bar % 4 == 0 && Eighth == 0)
	{
		AddVoice(ETimbre::TromboneFall, (Span & 1u) != 0 ? -5 : 0, 0.126f * GainScale, 1.2f, -0.2f, false, ELayer::Creature);
	}
	if (bThreatened && Bar % 4 == 2 && Eighth == 0)
	{
		AddVoice(ETimbre::GongScrape, 0, 0.030f * GainScale, 1.6f, 0.3f, false, ELayer::Creature);
	}
}

void FAcMusicRenderer::AddCarenziCue(uint64 Bar, int32 Eighth, float GainScale)
{
	// Yapping: a quick staccato-oboe pair from D, A and the D above at a seeded place every two
	// bars, answered by a second pair on some figures. No third. Danger adds a tambourine roll.
	static constexpr int32 Tones[3] = {12, 19, 24};
	const uint32 Figure = Variation(Bar / 2);
	const int32 Start = static_cast<int32>(Figure % 3u);
	const bool bAnswer = (Figure & 8u) != 0;
	if (Bar % 2 == 0 && (Eighth == Start || (bAnswer && Eighth == Start + 3)))
	{
		const uint32 Bits = Figure >> (Eighth == Start ? 4 : 10);
		AddVoice(ETimbre::OboeStaccato, Tones[Bits % 3u], 0.050f * GainScale, 0.2f, 0.3f, false, ELayer::Creature);
		AddVoice(ETimbre::OboeStaccato, Tones[(Bits >> 3) % 3u], 0.042f * GainScale, 0.2f, 0.3f, false, ELayer::Creature,
			NormalizedEighthSeconds() * 0.5f);
	}
	if (bThreatened && Bar % 4 == 3 && Eighth == 0)
	{
		AddVoice(ETimbre::TambourineRoll, 0, 0.031f * GainScale, 1.0f, -0.35f, false, ELayer::Creature);
	}
}

void FAcMusicRenderer::AddRemoranCue(uint64 Bar, int32 Eighth, float GainScale)
{
	// A ripple: a dan tranh tremolo of about a second and a half on the D, or the A below it
	// on some spans, every four bars. No third. Danger adds a short, quiet bowed-cymbal
	// shimmer (cut short: never a long wash).
	const uint32 Span = Variation(Bar / 8);
	if (Bar % 4 == 1 && Eighth == 0)
	{
		AddVoice(ETimbre::DanTranhTremolo, (Span & 1u) != 0 ? 7 : 12, 0.060f * GainScale, 1.5f, 0.25f, false,
			ELayer::Creature);
	}
	if (bThreatened && Bar % 4 == 3 && Eighth == 3)
	{
		AddVoice(ETimbre::CymbalBowed, 0, 0.012f * GainScale, 0.8f, -0.3f, false, ELayer::Creature);
	}
}

void FAcMusicRenderer::AddMiteCue(uint64 Bar, int32 Eighth, float GainScale)
{
	// Tiny dry ticks: two or three lute-stop harpsichord notes on D, E and the D above at seeded
	// eighths every two bars. No third. Danger adds a quiet closed hi-hat chatter.
	static constexpr int32 Tones[3] = {12, 14, 24};
	const uint32 Figure = Variation(Bar / 2);
	const int32 Ticks = 2 + static_cast<int32>(Figure & 1u);
	if (Bar % 2 == 0)
	{
		for (int32 Tick = 0; Tick < Ticks; ++Tick)
		{
			const uint32 Place = Figure >> (1 + 5 * Tick);
			if (Eighth == static_cast<int32>(Place % 6u))
			{
				AddVoice(ETimbre::HarpsichordLute, Tones[(Place >> 3) % 3u], 0.060f * GainScale, 0.3f,
					Tick % 2 == 0 ? 0.35f : -0.35f, false, ELayer::Creature);
			}
		}
	}
	if (bThreatened && Bar % 2 == 1 && Eighth % 2 == 1)
	{
		AddVoice(ETimbre::HiHat, 0, 0.014f * GainScale, 0.2f, 0.4f, false, ELayer::Creature);
	}
}

void FAcMusicRenderer::AddChittickCue(uint64 Bar, int32 Eighth, float GainScale)
{
	// Clicks: hard-mallet balafon strikes on D, A and the D above, a quick pair and a lone
	// answer every two bars, the answer's place by span. No third. Danger adds a guiro scrape.
	const uint32 Span = Variation(Bar / 8);
	const int32 Answer = (Span & 1u) != 0 ? 4 : 3;
	if (Bar % 2 == 0 && (Eighth == 0 || Eighth == 1 || Eighth == Answer))
	{
		const int32 Tone = Eighth == 0 ? 12 : Eighth == 1 ? 19 : 24;
		AddVoice(ETimbre::BalafonHard, Tone, (Eighth == 0 ? 0.119f : 0.098f) * GainScale, 0.4f,
			Eighth == 1 ? -0.3f : 0.3f, false, ELayer::Creature);
	}
	if (bThreatened && Bar % 4 == 3 && Eighth == 0)
	{
		AddVoice(ETimbre::GuiroScrape, 0, 0.036f * GainScale, 0.8f, -0.35f, false, ELayer::Creature);
	}
}

void FAcMusicRenderer::AddThrungusCue(uint64 Bar, int32 Eighth, float GainScale)
{
	// Tiptoe: three or four staccato bass-recorder steps up or down through D, E, G and A at a
	// seeded place every two bars. No third. Danger adds Camo's shaker on the off-beats.
	static constexpr int32 Tones[4] = {12, 14, 17, 19};
	const uint32 Figure = Variation(Bar / 2);
	const int32 Start = static_cast<int32>(Figure % 3u);
	const int32 Steps = 3 + static_cast<int32>((Figure >> 2) & 1u);
	const bool bDown = (Figure & 8u) != 0;
	const int32 Step = Eighth - Start;
	if (Bar % 2 == 0 && Step >= 0 && Step < Steps)
	{
		AddVoice(ETimbre::BassRecorderStaccato, Tones[bDown ? 3 - Step : Step], (Step == 0 ? 0.034f : 0.028f) * GainScale,
			0.25f, Step % 2 == 0 ? -0.25f : 0.25f, false, ELayer::Creature);
	}
	if (bThreatened && (Eighth == 2 || Eighth == 5))
	{
		AddVoice(ETimbre::CamoShaker, 0, (Eighth == 2 ? 0.020f : 0.016f) * GainScale, 0.3f, 0.4f, false, ELayer::Creature);
	}
}

void FAcMusicRenderer::AddMukkirCue(uint64 Bar, int32 Eighth, float GainScale)
{
	// A heavy groan: a tuba sustain on the D, or the A below on some spans, swelling in for about
	// two bars once every eight. No third. Danger adds a timpani roll.
	const uint32 Span = Variation(Bar / 8);
	if (Bar % 8 == 0 && Eighth == 0)
	{
		AddVoice(ETimbre::TubaSustain, (Span & 1u) != 0 ? -5 : 0, 0.022f * GainScale, 2 * EighthsPerBar * EighthSeconds(),
			-0.1f, false, ELayer::Creature, 0.0f, 0.6f);
	}
	if (bThreatened && Bar % 4 == 2 && Eighth == 0)
	{
		AddVoice(ETimbre::TimpaniRoll, 0, 0.030f * GainScale, 1.5f, 0.2f, false, ELayer::Creature);
	}
}

void FAcMusicRenderer::AddKnathCue(uint64 Bar, int32 Eighth, float GainScale)
{
	// A jelly cube: soft-marimba notes on the low and high D and the A between, each
	// wobbling as it lands (about 5 Hz, 35-60 cents, settling over about 0.8 s), at lazy,
	// irregular places, now and then a second boing close behind. No third. Danger adds bursts
	// of quick zaps, each its own pitch: it fires spells.
	static constexpr int32 Tones[4] = {12, 7, 19, 0};
	const uint32 Figure = Variation(Bar);
	// About two bars in three carry a boing, at a seeded eighth.
	if (Figure % 3u != 0 && Eighth == static_cast<int32>((Figure >> 2) % 6u))
	{
		const bool bDouble = (Figure >> 5) % 4u == 0;
		for (int32 Boing = 0; Boing < (bDouble ? 2 : 1); ++Boing)
		{
			const uint32 Seed = Figure >> (8 + 6 * Boing);
			FAcMusicPitchWobble Wobble{};
			Wobble.DepthCents = 35.0f + static_cast<float>(Seed % 26u);
			Wobble.RateHz = 4.3f + 0.3f * static_cast<float>((Seed >> 5) % 6u);
			Wobble.DecaySeconds = 0.65f + 0.06f * static_cast<float>((Seed >> 8) % 6u);
			const FHumanTouch Touch = GetHumanTouch(31 + Boing, 0.08f, 0.15f);
			AddVoice(ETimbre::Marimba, Tones[(Seed >> 11) % 4u], (Boing == 0 ? 0.024f : 0.018f) * GainScale * Touch.Lift, 1.2f,
				Boing == 0 ? 0.25f : -0.20f, false, ELayer::Creature,
				Touch.LateSeconds + (Boing == 0 ? 0.0f : 0.28f + 0.02f * static_cast<float>((Seed >> 13) % 8u)), 0.0f, Wobble);
		}
	}
	// A spell burst on some bars under threat: four to seven zaps in quick succession, each
	// bent up to three semitones either way.
	const uint32 Spell = Variation(Bar * 7 + 3);
	if (bThreatened && Bar % 2 == 1 && Spell % 3u != 0 && Eighth == static_cast<int32>((Spell >> 2) % 3u))
	{
		const int32 Zaps = 4 + static_cast<int32>((Spell >> 4) % 4u);
		float Delay = 0.0f;
		for (int32 Zap = 0; Zap < Zaps; ++Zap)
		{
			const uint32 Seed = Variation(Bar * 31 + static_cast<uint64>(Zap));
			FAcMusicPitchWobble Bend{};
			Bend.BendCents = static_cast<float>(static_cast<int32>(Seed % 601u) - 300);
			AddVoice(ETimbre::Zap, 0, (0.020f + 0.006f * static_cast<float>((Seed >> 10) % 3u)) * GainScale, 0.35f,
				((Seed >> 12) % 2u) != 0 ? 0.5f : -0.5f, false, ELayer::Creature, Delay, 0.0f, Bend);
			Delay += 0.07f + 0.01f * static_cast<float>((Seed >> 14) % 5u);
		}
	}
}

void FAcMusicRenderer::AddMargulCue(uint64 Bar, int32 Eighth, float GainScale)
{
	// A snarl: two-bark staccato-saxello bursts, the D then its A, and on some figures the A then
	// the D above, every two bars. No third. Danger adds a soft giant mallet drum.
	const uint32 Figure = Variation(Bar / 2);
	const bool bSecond = (Figure & 2u) != 0;
	if (Bar % 2 == 0 && (Eighth == 0 || (bSecond && Eighth == 3)))
	{
		AddVoice(ETimbre::SaxelloStaccato, Eighth == 0 ? 12 : 19, 0.050f * GainScale, 0.25f, -0.3f, false, ELayer::Creature);
		AddVoice(ETimbre::SaxelloStaccato, Eighth == 0 ? 19 : 24, 0.043f * GainScale, 0.25f, -0.3f, false, ELayer::Creature,
			NormalizedEighthSeconds() * 0.5f);
	}
	if (bThreatened && Bar % 2 == 1 && Eighth == 0)
	{
		AddVoice(ETimbre::GiantMalletDrum, 0, 0.062f * GainScale, 0.8f, 0.25f, false, ELayer::Creature);
	}
}

void FAcMusicRenderer::AddSnowmanCue(uint64 Bar, int32 Eighth, float GainScale)
{
	// A ghostly musical saw: once every eight bars, at a seeded bar and eighth, a near-held saw
	// tone emerges over about two seconds, mostly on the high D (+24), one span in four on the
	// A below it (+19), and plays out its own length. No third. Danger adds a quiet
	// sleigh-bell shake every four bars.
	const uint32 Span = Variation(Bar / 8);
	const float Side = (Span & 64u) != 0 ? 0.3f : -0.3f;
	if (Eighth == static_cast<int32>((Span >> 2) % 4u) && Bar % 8 == Span % 4u)
	{
		AddVoice(ETimbre::MusicalSawHeld, (Span >> 8) % 4u == 0 ? 19 : 24, 0.055f * GainScale, 8.0f, Side, false,
			ELayer::Creature, 0.0f, 1.75f);
	}
	if (bThreatened && Bar % 4 == 2 && Eighth == 0)
	{
		AddVoice(ETimbre::SleighBells, 0, 0.028f * GainScale, 2.0f, -Side, false, ELayer::Creature);
	}
}
