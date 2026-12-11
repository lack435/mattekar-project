// Creature cues for the folk: tribes and peoples that walk, speak and fight in bands
// (Tumeroks, Monougas, Buruns, Mosswarts, Sclavus, Moarsmen, Ruschk, Fiun, Siraluun, the
// Viamontian knights, outlaws, the Anekshay and the Gurogs). A new humanoid tribe's cue goes here. The dispatch and the servant
// accents stay in AcMusicCreatureCues.cpp.

#include "AcMusicRenderer.h"

void FAcMusicRenderer::AddTumerokCue(uint64 Bar, int32 Eighth, float GainScale)
{
	// A war drum: a low tom on the first and fourth eighths, with a pickup on odd bars, and a
	// staccato trumpet call A then D every four bars. No third. Danger drives the tom on four
	// eighths of every bar and repeats the call a bar later.
	const uint32 Span = Variation(Bar / 8);
	const bool bTom = bThreatened ? (Eighth == 0 || Eighth == 2 || Eighth == 3 || Eighth == 5)
		: (Eighth == 0 || Eighth == 3 || (Bar % 2 == 1 && Eighth == 4));
	if (bTom)
	{
		AddVoice(ETimbre::Tom, 0, (Eighth == 0 ? 0.060f : 0.040f) * GainScale, 0.6f, -0.2f, false, ELayer::Creature);
	}
	// The answer lands one or two eighths after the call, by span.
	const int32 Answer = (Span & 1u) != 0 ? 2 : 1;
	if (Bar % 4 == 2 || (bThreatened && Bar % 4 == 3))
	{
		if (Eighth == 0)
		{
			AddVoice(ETimbre::TrumpetStaccato, 7, 0.030f * GainScale, 0.4f, 0.3f, false, ELayer::Creature);
		}
		if (Eighth == Answer)
		{
			AddVoice(ETimbre::TrumpetStaccato, 12, 0.032f * GainScale, 0.5f, 0.3f, false, ELayer::Creature);
		}
	}
}

void FAcMusicRenderer::AddMonougaCue(uint64 Bar, int32 Eighth, float GainScale)
{
	// A brute's double thump: heavy contrabass spiccato on the low D twice in a row every two
	// bars, limping onto the third eighth on some spans. Danger adds conga hits on the fourth
	// and sixth eighths and a thump on the A below in the bars between.
	const uint32 Span = Variation(Bar / 8);
	const int32 Second = (Span & 1u) != 0 ? 2 : 1;
	if (Bar % 2 == 0 && (Eighth == 0 || Eighth == Second))
	{
		AddVoice(ETimbre::ContrabassSpiccato, -12, (Eighth == 0 ? 0.048f : 0.037f) * GainScale, 0.6f, -0.1f,
			false, ELayer::Creature);
	}
	if (bThreatened && (Eighth == 3 || Eighth == 5))
	{
		AddVoice(ETimbre::Conga, 0, (Eighth == 3 ? 0.032f : 0.024f) * GainScale, 0.4f, 0.35f, false, ELayer::Creature);
	}
	if (bThreatened && Bar % 2 == 1 && Eighth == 0)
	{
		AddVoice(ETimbre::ContrabassSpiccato, -5, 0.037f * GainScale, 0.6f, 0.1f, false, ELayer::Creature);
	}
}

void FAcMusicRenderer::AddBurunCue(uint64 Bar, int32 Eighth, float GainScale)
{
	// A hooting call: ocarina A then the E above every four bars, starting in the first or the
	// third bar by span, over claves on alternate bars. No third. Danger knocks the claves every
	// bar and answers the call two bars later.
	const uint32 Span = Variation(Bar / 8);
	const uint64 CallBar = (Span & 1u) != 0 ? 2 : 0;
	const bool bCall = Bar % 4 == CallBar || (bThreatened && Bar % 4 == (CallBar + 2) % 4);
	if (bCall && Eighth == 0)
	{
		AddVoice(ETimbre::Ocarina, 19, 0.024f * GainScale, 0.9f, -0.35f, false, ELayer::Creature);
	}
	if (bCall && Eighth == 3)
	{
		AddVoice(ETimbre::Ocarina, 26, 0.026f * GainScale, 1.2f, -0.35f, false, ELayer::Creature);
	}
	if ((bThreatened || Bar % 2 == 1) && (Eighth == 0 || Eighth == 3))
	{
		AddVoice(ETimbre::Claves, 0, (Eighth == 0 ? 0.045f : 0.033f) * GainScale, 0.3f, 0.4f, false, ELayer::Creature);
	}
}

void FAcMusicRenderer::AddMosswartCue(uint64 Bar, int32 Eighth, float GainScale)
{
	// A croak: staccato bassoon on the low D then the A above every two bars, the second note
	// one or two eighths late by span. No third. Danger adds a slit-drum knock on the fourth eighth.
	const uint32 Span = Variation(Bar / 8);
	const int32 Second = (Span & 1u) != 0 ? 2 : 1;
	if (Bar % 2 == 0 && Eighth == 0)
	{
		AddVoice(ETimbre::BassoonStaccato, -12, 0.052f * GainScale, 0.4f, 0.2f, false, ELayer::Creature);
	}
	if (Bar % 2 == 0 && Eighth == Second)
	{
		AddVoice(ETimbre::BassoonStaccato, -5, 0.042f * GainScale, 0.4f, 0.2f, false, ELayer::Creature);
	}
	if (bThreatened && Eighth == 3)
	{
		AddVoice(ETimbre::SlitDrum, 0, 0.040f * GainScale, 0.5f, -0.3f, false, ELayer::Creature);
	}
}

void FAcMusicRenderer::AddSclavusCue(uint64 Bar, int32 Eighth, float GainScale)
{
	// A didgeridoo on the low D in short swells under a second long, one every four bars (a second two
	// bars later on some spans), so it never sits on the low strings. Danger adds maraca shakes.
	const uint32 Span = Variation(Bar / 8);
	const bool bSwell = Bar % 4 == 0 || ((Span & 1u) != 0 && Bar % 4 == 2);
	if (bSwell && Eighth == 0)
	{
		AddVoice(ETimbre::Didgeridoo, -12, 0.070f * GainScale, 0.9f, 0.0f, false, ELayer::Creature, 0.0f, 0.25f);
	}
	if (bThreatened && (Eighth == 2 || Eighth == 5))
	{
		AddVoice(ETimbre::Maraca, 0, (Eighth == 2 ? 0.042f : 0.031f) * GainScale, 0.3f, 0.4f, false, ELayer::Creature);
	}
}

void FAcMusicRenderer::AddMoarsmanCue(uint64 Bar, int32 Eighth, float GainScale)
{
	// A grunt: a low non-vibrato tenor-sax swell on the D every four bars, answered on the A
	// below two bars later on some spans. No third. Danger adds a bubbling wash.
	const uint32 Span = Variation(Bar / 8);
	if (Bar % 4 == 0 && Eighth == 0)
	{
		AddVoice(ETimbre::TenorSax, 0, 0.034f * GainScale, 1.4f, -0.2f, false, ELayer::Creature, 0.0f, 0.35f);
	}
	if ((Span & 1u) != 0 && Bar % 4 == 2 && Eighth == 0)
	{
		AddVoice(ETimbre::TenorSax, -5, 0.029f * GainScale, 1.2f, -0.2f, false, ELayer::Creature, 0.0f, 0.35f);
	}
	if (bThreatened && Bar % 4 == 1 && Eighth == 3)
	{
		AddVoice(ETimbre::Bubbles, 0, 0.029f * GainScale, 2.0f, 0.4f, false, ELayer::Creature);
	}
}

void FAcMusicRenderer::AddViamontianKnightCue(uint64 Bar, int32 Eighth, float GainScale)
{
	// A herald: a dotted staccato-horn call, D, A, then the D above, every four bars, in the
	// first or the third bar by span. No third. Danger adds a short drum-corps roll on the
	// rope snare (snares on) leading into the call.
	const uint32 Span = Variation(Bar / 8);
	const uint64 CallBar = (Span & 1u) != 0 ? 2 : 0;
	if (Bar % 4 == CallBar && (Eighth == 0 || Eighth == 3 || Eighth == 4))
	{
		const int32 Tone = Eighth == 0 ? 0 : Eighth == 3 ? 7 : 12;
		AddVoice(ETimbre::HornStaccato, Tone, (Eighth == 3 ? 0.030f : 0.038f) * GainScale, Eighth == 3 ? 0.3f : 0.6f,
			0.2f, false, ELayer::Creature);
	}
	if (bThreatened && Bar % 4 == (CallBar + 3) % 4 && Eighth == 5)
	{
		for (int32 Tap = 0; Tap < 4; ++Tap)
		{
			AddVoice(ETimbre::RopeSnareOn, 0, (0.020f + 0.004f * Tap) * GainScale, 0.3f, -0.3f, false, ELayer::Creature,
				NormalizedEighthSeconds() * Tap / 4.0f);
		}
	}
}

void FAcMusicRenderer::AddRuschkCue(uint64 Bar, int32 Eighth, float GainScale)
{
	// A war band: blunt dotted staccato-sax jabs, D then A, every two bars, with a pickup on
	// the D on some spans. No third. Danger adds giant stick-drum hits over a bass-drum downbeat.
	const uint32 Span = Variation(Bar / 8);
	if (Bar % 2 == 0 && (Eighth == 0 || Eighth == 3))
	{
		AddVoice(ETimbre::TenorSaxStaccato, Eighth == 0 ? 12 : 7, (Eighth == 0 ? 0.053f : 0.045f) * GainScale,
			Eighth == 0 ? 0.45f : 0.25f, -0.25f, false, ELayer::Creature);
	}
	if ((Span & 1u) != 0 && Bar % 2 == 1 && Eighth == 5)
	{
		AddVoice(ETimbre::TenorSaxStaccato, 12, 0.035f * GainScale, 0.2f, -0.25f, false, ELayer::Creature);
	}
	if (bThreatened && Bar % 2 == 1 && (Eighth == 0 || Eighth == 3))
	{
		AddVoice(ETimbre::GiantStickDrum, 0, (Eighth == 0 ? 0.053f : 0.040f) * GainScale, 0.6f, 0.3f, false,
			ELayer::Creature);
	}
	if (bThreatened && Bar % 2 == 1 && Eighth == 0)
	{
		AddVoice(ETimbre::BassDrumLarge, 0, 0.053f * GainScale, 1.0f, 0.0f, false, ELayer::Creature);
	}
}

void FAcMusicRenderer::AddFiunCue(uint64 Bar, int32 Eighth, float GainScale)
{
	// Manic but sparse: a burst of two or three short solo-violin tremolo notes on A, D and the A
	// above, at a seeded bar and eighth in each two bars. No third. Danger adds a short bowed
	// small cymbal.
	static constexpr int32 Tones[3] = {7, 12, 19};
	const uint32 Figure = Variation(Bar / 2);
	if (Bar % 2 == (Figure & 1u) && Eighth == static_cast<int32>((Figure >> 1) % 5u))
	{
		const int32 Notes = 2 + static_cast<int32>((Figure >> 4) & 1u);
		for (int32 Note = 0; Note < Notes; ++Note)
		{
			AddVoice(ETimbre::SoloViolinTremolo, Tones[((Figure >> (6 + 2 * Note)) & 3u) % 3u],
				(Note == 0 ? 0.119f : 0.098f) * GainScale, 0.35f, Note % 2 == 0 ? 0.4f : -0.4f, false,
				ELayer::Creature, NormalizedEighthSeconds() * 0.5f * Note);
		}
	}
	if (bThreatened && Bar % 4 == 1 && Eighth == 3)
	{
		AddVoice(ETimbre::CymbalBowedSmall, 0, 0.014f * GainScale, 0.6f, -0.3f, false, ELayer::Creature);
	}
}

void FAcMusicRenderer::AddSiraluunCue(uint64 Bar, int32 Eighth, float GainScale)
{
	// Birdsong: a quick tenor-recorder chirp, D-E-D, at a seeded eighth every two bars, and an
	// occasional high D on some spans. No third. Danger adds a ball whistle.
	const uint32 Figure = Variation(Bar / 2);
	const uint32 Span = Variation(Bar / 8);
	if (Bar % 2 == 0 && Eighth == static_cast<int32>(Figure % 4u))
	{
		static constexpr int32 Chirp[3] = {12, 14, 12};
		for (int32 Note = 0; Note < 3; ++Note)
		{
			AddVoice(ETimbre::TenorRecorderStaccato, Chirp[Note], (Note == 1 ? 0.054f : 0.065f) * GainScale, 0.2f, 0.35f,
				false, ELayer::Creature, NormalizedEighthSeconds() * 0.25f * Note);
		}
	}
	if ((Span & 1u) != 0 && Bar % 8 == 5 && Eighth == 3)
	{
		AddVoice(ETimbre::TenorRecorderStaccato, 24, 0.054f * GainScale, 0.25f, -0.35f, false, ELayer::Creature);
	}
	if (bThreatened && Bar % 4 == 2 && Eighth == 3)
	{
		AddVoice(ETimbre::BallWhistle, 0, 0.024f * GainScale, 0.8f, -0.3f, false, ELayer::Creature);
	}
}

void FAcMusicRenderer::AddOutlawCue(uint64 Bar, int32 Eighth, float GainScale)
{
	// A prowl: a quiet pizzicato bass walks down D, C, then the A below over two bars of every
	// four, and the bear sax growls a short low D that falls to the C (to the A on some spans)
	// in the third bar, with a wood-click snap on the fourth eighth of odd bars. No third.
	// Danger snaps every bar and growls the fall again a bar later.
	const uint32 Span = Variation(Bar / 8);
	const uint64 Phase = Bar % 4;
	if ((Phase == 0 && (Eighth == 0 || Eighth == 3)) || (Phase == 1 && Eighth == 0))
	{
		const int32 Tone = Phase == 1 ? -17 : Eighth == 0 ? -12 : -14;
		AddVoice(ETimbre::SneakyBass, Tone, (Eighth == 0 ? 0.028f : 0.023f) * GainScale, 0.7f, -0.15f, false,
			ELayer::Creature);
	}
	const bool bGrowl = Phase == 2 || (bThreatened && Phase == 3);
	if (bGrowl && Eighth == 0)
	{
		AddVoice(ETimbre::BaritoneSax, 0, 0.090f * GainScale, 0.55f, 0.25f, false, ELayer::Creature, 0.0f, 0.08f);
	}
	if (bGrowl && Eighth == 2)
	{
		AddVoice(ETimbre::BaritoneSax, (Span & 1u) != 0 ? -5 : -2, 0.080f * GainScale, 0.8f, 0.25f, false,
			ELayer::Creature, 0.0f, 0.12f);
	}
	if (Eighth == 3 && (Bar % 2 == 1 || bThreatened))
	{
		AddVoice(ETimbre::WoodClick, 0, 0.036f * GainScale, 0.2f, -0.35f, false, ELayer::Creature);
	}
}

void FAcMusicRenderer::AddAnekshayCue(uint64 Bar, int32 Eighth, float GainScale)
{
	// A temple zither: every four bars, at a seeded bar and eighth, the dan tranh falls from the
	// high D through the A to the D below, an eighth apart, and a finger cymbal rings on the
	// first of every eight bars. No third. Danger adds a restless pluck on the low A, twice a bar.
	const uint32 Figure = Variation(Bar / 4);
	if (Bar % 4 == (Figure & 1u) && Eighth == static_cast<int32>((Figure >> 1) % 3u))
	{
		static constexpr int32 Fall[3] = {24, 19, 12};
		for (int32 Note = 0; Note < 3; ++Note)
		{
			AddVoice(ETimbre::DanTranh, Fall[Note], (Note == 0 ? 0.079f : 0.065f) * GainScale, 0.9f, 0.3f, false,
				ELayer::Creature, NormalizedEighthSeconds() * Note);
		}
	}
	if (Bar % 8 == 0 && Eighth == 0)
	{
		AddVoice(ETimbre::FingerCymbal, 0, 0.016f * GainScale, 1.5f, -0.35f, false, ELayer::Creature);
	}
	if (bThreatened && (Eighth == 1 || Eighth == 4))
	{
		AddVoice(ETimbre::DanTranh, 7, 0.050f * GainScale, 0.35f, -0.2f, false, ELayer::Creature);
	}
}

void FAcMusicRenderer::AddGurogCue(uint64 Bar, int32 Eighth, float GainScale)
{
	// A lumbering stomp: a war-tuba staccato on the low D every two bars and a mallet-tom step on
	// its fourth eighth, the tuba answering on the A above in the bar between on some spans. No
	// third. Danger stomps every bar and cracks a slapstick with the step every other bar. The
	// war tuba's takes are sustained notes that reach half level about 50-80 ms in, so each tuba
	// note starts on the eighth before its beat and lands TubaLead early: played on the beat it
	// spoke behind the tom (the listener heard the stomp as off the beat). A downbeat stomp is
	// started from the bar's last eighth, by the next bar's parity and threat, and only while
	// the same family keeps the cue across the bar line.
	constexpr float TubaLead = 0.07f;
	const float TubaDelay = FMath::Max(0.0f, NormalizedEighthSeconds() - TubaLead);
	const uint32 Span = Variation(Bar / 8);
	const bool bStompNext = (Bar + 1) % 2 == 0 || IsThreatenedNextBar();
	if (Eighth == NormalizedEighthsPerBar() - 1 && bStompNext && Parameters.Creature == ScoreParameters.Creature)
	{
		AddVoice(ETimbre::WarTubaStaccato, -12, 0.058f * GainScale, 0.35f, 0.1f, false, ELayer::Creature, TubaDelay);
	}
	if ((Span & 1u) != 0 && Bar % 4 == 1 && Eighth == 2)
	{
		AddVoice(ETimbre::WarTubaStaccato, -5, 0.044f * GainScale, 0.3f, 0.1f, false, ELayer::Creature, TubaDelay);
	}
	if ((Bar % 2 == 0 || bThreatened) && Eighth == 3)
	{
		AddVoice(ETimbre::TomMallet, 0, 0.040f * GainScale, 0.6f, -0.25f, false, ELayer::Creature);
	}
	if (bThreatened && Bar % 2 == 1 && Eighth == 3)
	{
		AddVoice(ETimbre::Slapstick, 0, 0.034f * GainScale, 0.3f, 0.35f, false, ELayer::Creature);
	}
}
