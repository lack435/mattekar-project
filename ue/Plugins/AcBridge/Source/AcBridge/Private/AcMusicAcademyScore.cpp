#include "AcMusicRenderer.h"
#include "AcMusicLandscapePiece.h"

#include "Math/UnrealMathUtility.h"

// The training academy (Music card 89): the first interior a new character sees, five copies
// per starting town. Uncertain but mostly hopeful, as the listener asked, and modal rather than
// cinematic: D Mixolydian over an open-fifth drone on D, no dominant cadence; the lowered C (the
// C chord over the drone) is the uncertainty, and the tune comes home A, C, D. A threat turns
// the mode Phrygian on the bar line (AcademyPitch). Written against the default root (D3) like
// every score.

namespace
{
	// One chord of the academy band: its root (semitones from D3) and its third above the root.
	struct FAcAcademyChord
	{
		int32 Root;
		int32 Third;
	};
}

static constexpr FAcAcademyChord AcademyD{0, 4};
static constexpr FAcAcademyChord AcademyC{-2, 4};
static constexpr FAcAcademyChord AcademyG{5, 4};
static constexpr FAcAcademyChord AcademyAm{7, 3};
// D C G D | D Am C D | D C G D.
static const FAcAcademyChord* const AcademyHarmony[AcAcademyStatementBars] =
{
	&AcademyD, &AcademyC, &AcademyG, &AcademyD, &AcademyD, &AcademyAm, &AcademyC, &AcademyD,
	&AcademyD, &AcademyC, &AcademyG, &AcademyD
};

// The tune over a twelve-bar statement, on eighths at D4: the call (bars 0-3) stops open on the
// A, the middle (bars 4-7) climbs to the high E and settles on the A again, and the call's
// reprise (bars 8-11) comes home A, C, D.
static constexpr FAcLandscapeNote AcademyTune[] =
{
	{0, 12, 1}, {1, 16, 1}, {2, 19, 3}, {5, 21, 1}, {6, 22, 2},
	{8, 24, 2}, {10, 22, 2}, {12, 19, 3}, {15, 17, 1},
	{16, 19, 2}, {18, 21, 1}, {19, 22, 1}, {20, 21, 2}, {22, 19, 2},
	{24, 16, 2}, {26, 17, 1}, {27, 16, 1}, {28, 19, 4},
	{32, 24, 3}, {35, 26, 1}, {36, 24, 2}, {38, 22, 2},
	{40, 21, 3}, {43, 19, 1}, {44, 21, 2}, {46, 24, 2},
	{48, 22, 2}, {50, 24, 2}, {52, 26, 3}, {55, 24, 1},
	{56, 22, 2}, {58, 21, 2}, {60, 19, 4},
	{64, 12, 1}, {65, 16, 1}, {66, 19, 3}, {69, 21, 1}, {70, 22, 2},
	{72, 24, 2}, {74, 22, 2}, {76, 19, 3}, {79, 17, 1},
	{80, 19, 2}, {82, 21, 1}, {83, 22, 1}, {84, 21, 2}, {86, 19, 2},
	{88, 19, 2}, {90, 22, 2}, {92, 24, 4}
};
// The violas' held counter-line under the middle in the descant statements, a tone a bar.
static constexpr int32 AcademyCounter[4] = {9, 12, 7, 9};

// The bar's shape on eighths (the 1 strongest, the third beat next, the off-eighths low) and a
// four-bar phrase opening strong.
static constexpr float AcademyUnitDb[8] = {0.0f, -3.0f, -1.5f, -3.0f, -0.8f, -3.0f, -1.8f, -3.5f};
static constexpr float AcademyPhraseDb[4] = {0.0f, -1.5f, -0.5f, -2.0f};
static constexpr float AcademyClosingFade[4] = {0.85f, 0.72f, 0.62f, 0.55f};

// Six statements. bAnswer has the strumstick pluck the call before the violin takes the middle;
// bInterlude leaves the strumstick alone on the tune over the drone and the bass; bFull has the
// violin and the strumstick play the call together and the hand drum join; bDescant adds the
// violas' counter-line under the middle.
static const FAcLandscapeStatement& GetAcademyStatement(int32 Statement)
{
	static constexpr FAcLandscapeStatement Plan[AcAcademyStatements] =
	{
		{false, false, false, false, 0.85f},
		{true, false, false, false, 0.92f},
		{false, true, false, false, 0.78f},
		{false, false, true, true, 0.97f},
		{true, false, false, true, 0.97f},
		{false, false, false, false, 0.88f}
	};
	return Plan[FMath::Clamp(Statement, 0, AcAcademyStatements - 1)];
}

// A threat turns the mode Phrygian, as the other scores darken: the E, the F-sharp and the B
// (every octave) each fall a semitone, so D, G and C turn minor and A minor diminished. (Only
// lowering the F-sharp, to Dorian, was too slight to hear: the listener heard no change.)
static int32 AcademyPitch(int32 Semitones, bool bDark)
{
	const int32 PitchClass = (Semitones % 12 + 12) % 12;
	return bDark && (PitchClass == 2 || PitchClass == 4 || PitchClass == 9) ? Semitones - 1 : Semitones;
}

void FAcMusicRenderer::AddAcademyScore(uint64 Bar, int32 Eighth)
{
	// Original "First Steps", the training academy: a violin (the plain recordings: the forte
	// fiddle made too much of a statement) sings a D Mixolydian tune, detached, with room between
	// its notes, over a nylon guitar's strum on D, C and G, the bowed open fifth on D, a
	// pizzicato bass, a small frame drum and the hand drum. A strumstick plucks the tune in some
	// statements, re-picking its long notes. 4/4 at quarter = 96.
	const FAcLandscapePosition Position = GetAcLandscapePosition(Bar, AcAcademyStatementBars, AcAcademyRestBars,
		AcAcademyStatements);
	if (Position.bResting)
	{
		return;
	}
	const int32 StatementBar = Position.StatementBar;
	const FAcLandscapeStatement& Plan = GetAcademyStatement(Position.Statement);
	const uint32 Arrangement = Variation(Position.Piece * AcAcademyStatements + Position.Statement);
	const float Closing = Position.bClosing && StatementBar >= 8 ? AcademyClosingFade[StatementBar - 8] : 1.0f;
	const auto Level = [&](int32 AtEighth, float AccentDb)
	{
		const float Section = StatementBar < 4 ? -0.5f : StatementBar < 8 ? 0.5f : 0.25f + 0.5f * FMath::Max(0, StatementBar - 9);
		return FMath::Pow(10.0f, (AcademyUnitDb[AtEighth] + AcademyPhraseDb[StatementBar % 4] + Section + AccentDb) / 20.0f)
			* Plan.Energy * Closing * 1.53f;
	};
	const FAcAcademyChord& Chord = *AcademyHarmony[StatementBar];
	const bool bCall = StatementBar < 4;

	// The tune: the violin's, detached (a note ends early, a phrase's last a little later); the
	// strumstick's in the answers' call and the interlude, both on the call in the fuller ones.
	const int32 TuneStep = StatementBar * 8 + Eighth;
	const bool bViolin = !Plan.bInterlude && (!bCall || !Plan.bAnswer || Plan.bFull);
	const bool bStrumstick = Plan.bInterlude || (bCall && (Plan.bAnswer || Plan.bFull));
	for (const FAcLandscapeNote& Note : AcademyTune)
	{
		if (Note.Step != TuneStep)
		{
			continue;
		}
		const int32 Tone = AcademyPitch(Note.Semitones, bDarkMode);
		const float Together = bViolin && bStrumstick ? 0.8f : 1.0f;
		const float Written = Note.Eighths * EighthSeconds();
		if (bViolin)
		{
			const FHumanTouch Touch = GetHumanTouch(1, 0.010f, 0.08f);
			AddVoice(ETimbre::Violin, Tone, 0.11f * Together * Level(Eighth, 0.0f) * Touch.Lift,
				FMath::Min(Written * 0.8f, Note.Eighths >= 4 ? 1.2f : 0.6f), 0.10f, true, ELayer::Ambient, Touch.LateSeconds, 0.02f);
		}
		if (bStrumstick)
		{
			// A long note is re-picked every eighth, the repeats lighter.
			const int32 Picks = Note.Eighths >= 2 ? Note.Eighths : 1;
			for (int32 Pick = 0; Pick < Picks; ++Pick)
			{
				const FHumanTouch Touch = GetHumanTouch(2 + Pick, 0.008f, 0.10f);
				AddVoice(ETimbre::Strumstick, Tone - (bViolin ? 12 : 0),
					0.070f * Together * (Pick == 0 ? 1.0f : 0.55f) * Level(Eighth, 0.0f) * Touch.Lift, 1.2f * EighthSeconds(), -0.15f,
					true, ELayer::Ambient, Pick * EighthSeconds() + Touch.LateSeconds);
			}
		}
		break;
	}
	if (Plan.bDescant && !bCall && StatementBar < 8 && Eighth == 0)
	{
		const FHumanTouch Touch = GetHumanTouch(10, 0.03f, 0.06f);
		AddVoice(ETimbre::ViolaSection, AcademyPitch(AcademyCounter[StatementBar - 4], bDarkMode), 0.014f * Level(0, 0.0f) * Touch.Lift,
			8 * EighthSeconds() - 0.1f, 0.40f, true, ELayer::Ambient, 0.03f + Touch.LateSeconds, 0.20f);
	}

	// The drone: the bowed open fifth on D, held through each bar.
	if (Eighth == 0)
	{
		const FHumanTouch Touch = GetHumanTouch(11, 0.02f, 0.05f);
		AddVoice(ETimbre::Bowed, 0, 0.016f * Level(0, 0.0f) * Touch.Lift, 8 * EighthSeconds() - 0.05f, -0.25f, true, ELayer::Ambient,
			0.03f + Touch.LateSeconds, 0.25f);
		AddVoice(ETimbre::Bowed, 7, 0.012f * Level(0, 0.0f) * Touch.Lift, 8 * EighthSeconds() - 0.05f, 0.25f, true, ELayer::Ambient,
			0.05f + Touch.LateSeconds, 0.25f);
	}
	// The pizzicato bass: the root on the bar, the fifth on the third beat.
	if (Eighth == 0 || Eighth == 4)
	{
		const FHumanTouch Touch = GetHumanTouch(12, 0.008f, 0.08f);
		AddVoice(ETimbre::ContrabassPizzicato, AcademyPitch(Chord.Root - 12 + (Eighth == 4 ? 7 : 0), bDarkMode),
			0.026f * (Eighth == 0 ? 1.0f : 0.7f) * Level(Eighth, 0.0f) * Touch.Lift, 2.0f * EighthSeconds(), 0.05f, true,
			ELayer::Ambient, Touch.LateSeconds);
	}
	if (Plan.bInterlude)
	{
		return;
	}

	// The guitar's strum: down on the beats, up on the off-eighths before the second and fourth,
	// a light down on the last eighth (in some statements, on the second beat too).
	static constexpr float StrumWeight[8] = {1.0f, 0.0f, 0.0f, 0.5f, 0.8f, 0.0f, 0.5f, 0.4f};
	const float Strum = (Arrangement & 4u) != 0 && Eighth == 2 ? 0.45f : StrumWeight[Eighth];
	if (Strum > 0.0f)
	{
		const bool bDown = Eighth % 2 == 0 || Eighth == 7;
		const int32 Tones[3] = {Chord.Root, Chord.Root + Chord.Third, Chord.Root + 7};
		const FHumanTouch Touch = GetHumanTouch(13, 0.008f, 0.10f);
		for (int32 String = 0; String < 3; ++String)
		{
			// Each chord tone in the guitar's middle (D3 to F4).
			int32 Tone = AcademyPitch(Tones[bDown ? String : 2 - String], bDarkMode);
			while (Tone < 0)
			{
				Tone += 12;
			}
			while (Tone > 15)
			{
				Tone -= 12;
			}
			AddVoice(ETimbre::ClassicalGuitar, Tone, 0.016f * Strum * Level(Eighth, 0.0f) * Touch.Lift, 1.5f * EighthSeconds(), 0.35f,
				true, ELayer::Ambient, Touch.LateSeconds + 0.012f * String);
		}
	}

	// The small frame drum (the 1, a touch on the eighth before the third beat, the third beat
	// and a pickup), the hand drum on the bar in the fuller statements and from the middle on.
	static constexpr float Frame[8] = {1.0f, 0.0f, 0.0f, 0.4f, 0.7f, 0.0f, 0.0f, 0.45f};
	if (Frame[Eighth] > 0.0f)
	{
		const FHumanTouch Touch = GetHumanTouch(14, 0.006f, 0.12f);
		AddVoice(ETimbre::FrameDrumSmall, 0, 0.032f * Frame[Eighth] * Level(Eighth, 0.0f) * Touch.Lift, 0.5f, -0.10f, false,
			ELayer::Ambient, Touch.LateSeconds, 0.0f, FAcMusicPitchWobble{}, 2.0f);
	}
	if (Eighth == 0 && (Plan.bFull || !bCall))
	{
		const FHumanTouch Touch = GetHumanTouch(15, 0.006f, 0.08f);
		AddVoice(ETimbre::GiantHandDrum, 0, 0.024f * Level(0, 0.0f) * Touch.Lift, 0.9f, 0.0f, false, ELayer::Ambient,
			Touch.LateSeconds, 0.0f, FAcMusicPitchWobble{}, 2.0f);
	}
}
