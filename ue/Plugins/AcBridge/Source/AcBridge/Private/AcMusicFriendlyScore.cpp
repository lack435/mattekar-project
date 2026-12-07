#include "AcMusicRenderer.h"
#include "AcMusicLandscapePiece.h"

#include "Containers/ArrayView.h"
#include "Math/UnrealMathUtility.h"

namespace
{
	// One chord of the hall: three quiet organ voices, the piano's bass and its answering
	// tone, and four tones the concert harp rolls through.
	struct FAcFriendlyChord
	{
		int32 Organ[3];
		int32 Bass;
		int32 Answer;
		int32 Harp[4];
		// The guitar's strum, low string to high, every tone on a recorded root.
		int32 Strum[4];
	};
}

// D major, the one major palette: D, G, A, B minor and E minor (over G, where the piano is
// recorded). Every organ and piano-bass note sits within two semitones of a recorded root
// (the quiet pipe organ is recorded every three semitones, the upright piano on C and G).
// No chord holds a tone a semitone from the melody note it sounds under, and the organ leaves
// F-sharp to the tune (D in open fifths, B minor with its seventh): held in the hall, it rubbed
// against the E minor and G that follow.
static constexpr FAcFriendlyChord FriendlyChords[] =
{
	{{0, 7, 12}, -12, 7, {-5, 0, 4, 7}, {0, 7, 12, 16}},     // D
	{{5, 9, 12}, -7, 0, {-7, -3, 0, 5}, {5, 9, 12, 17}},     // G
	{{7, 11, 14}, -5, 7, {-5, -1, 2, 7}, {-5, 2, 7, 11}},    // A
	{{7, 9, 12}, -3, 4, {-3, 0, 4, 9}, {4, 9, 12, 16}},      // B minor
	{{5, 9, 14}, -7, 5, {-10, -7, -3, 2}, {2, 5, 9, 14}}     // E minor over G
};
enum : int32 { FriendlyD, FriendlyG, FriendlyA, FriendlyBm, FriendlyEm };

static constexpr float FriendlyArc[AcLandscapeStatementBars] =
{
	0.74f, 0.78f, 0.82f, 0.84f, 0.88f, 0.90f, 0.92f, 0.95f,
	1.00f, 1.00f, 0.98f, 0.96f, 0.92f, 0.88f, 0.84f, 0.80f
};
static constexpr float FriendlyClosingFade[4] = {0.85f, 0.72f, 0.62f, 0.55f};

// The friendly piece's ten statements keep the shared plan's shape: an opening, an answer,
// a second statement with the descant, the interlude, a return, a second answer, the climax,
// a full return, a settling statement and a closing one that thins into the rest.
static const FAcLandscapeStatement& GetFriendlyStatement(int32 Statement)
{
	static constexpr FAcLandscapeStatement Plan[AcFriendlyStatements] =
	{
		{false, false, false, false, 0.85f},
		{true, false, false, true, 0.92f},
		{false, false, false, true, 0.90f},
		{false, true, false, false, 0.78f},
		{false, false, false, true, 0.95f},
		{true, false, false, false, 0.95f},
		{true, false, true, false, 1.00f},
		{false, false, true, true, 1.00f},
		{false, false, false, false, 0.92f},
		{true, false, false, false, 0.88f}
	};
	return Plan[FMath::Clamp(Statement, 0, AcFriendlyStatements - 1)];
}

// The viola's harmony under a tune note: a third below (or failing that a sixth) that is a
// tone of the chord, so the harmony never rubs against the hall; none when neither fits.
static bool FindFriendlyHarmony(int32 TuneSemitones, const FAcFriendlyChord& Chord, int32& OutSemitones)
{
	const auto IsChordTone = [&Chord](int32 Semitones)
	{
		const int32 PitchClass = (Semitones % 12 + 12) % 12;
		for (const int32 Tone : Chord.Strum)
		{
			if ((Tone % 12 + 12) % 12 == PitchClass)
			{
				return true;
			}
		}
		return false;
	};
	for (const int32 Interval : {3, 4, 8, 9})
	{
		if (IsChordTone(TuneSemitones - Interval))
		{
			OutSemitones = TuneSemitones - Interval;
			return true;
		}
	}
	return false;
}

static int32 FriendlyPitch(int32 Semitones, bool bDark)
{
	// Under threat the hall turns minor: F-sharp, B and C-sharp each drop a semitone.
	const int32 PitchClass = (Semitones % 12 + 12) % 12;
	return Semitones - (bDark && (PitchClass == 4 || PitchClass == 9 || PitchClass == 11) ? 1 : 0);
}

void FAcMusicRenderer::AddFriendlyScore(uint64 Bar, int32 Eighth)
{
	// Original "Lamplight", for friendly interiors (housing, the town network, meeting halls,
	// the Marketplace, and for now taverns and casinos), at the bustle of a town square
	// (dotted-quarter = 108): an upright piano sings a lilting tune over its own gentle bass
	// and a quiet pipe organ; a viola section sings under it in thirds and sixths; a classical
	// guitar strums the chords; the organ's upper voice adds a descant; a concert harp rolls
	// through the development and carries the tune alone in the interlude. The only major
	// palette.
	static constexpr FAcLandscapeNote Tune[] =
	{
		{0, 12, 3}, {3, 16, 2}, {5, 19, 1}, {6, 24, 3}, {9, 21, 3}, {12, 19, 3}, {15, 17, 3}, {18, 16, 6},
		{24, 21, 3}, {27, 19, 2}, {29, 16, 1}, {30, 14, 3}, {33, 17, 3}, {36, 19, 3}, {39, 14, 3}, {42, 23, 6},
		{48, 24, 3}, {51, 21, 3}, {54, 19, 3}, {57, 16, 3}, {60, 17, 3}, {63, 14, 3}, {66, 19, 6},
		{72, 16, 3}, {75, 19, 3}, {78, 17, 3}, {81, 14, 3}, {84, 11, 3}, {87, 14, 3}, {90, 12, 6}
	};
	// Answer statements climb the second phrase to the high F-sharp instead of settling.
	static constexpr FAcLandscapeNote Climb[] = {{24, 24, 3}, {27, 21, 3}, {30, 19, 3}, {33, 17, 3}, {36, 16, 3}, {39, 19, 3}, {42, 28, 6}};
	static constexpr FAcLandscapeNote Descant[] = {{24, 21, 6}, {30, 19, 6}, {36, 21, 6}, {42, 23, 6}};
	static constexpr int32 Harmony[AcLandscapeStatementBars] = {FriendlyD, FriendlyD, FriendlyG, FriendlyD, FriendlyBm, FriendlyEm,
		FriendlyA, FriendlyA, FriendlyG, FriendlyD, FriendlyEm, FriendlyA, FriendlyD, FriendlyG, FriendlyA, FriendlyD};
	static constexpr int32 PassageColour[4] = {FriendlyD, FriendlyBm, FriendlyG, FriendlyD};

	const FAcLandscapePosition Position = GetAcLandscapePosition(Bar, AcLandscapeStatementBars, AcFriendlyRestBars,
		AcFriendlyStatements);
	if (Position.bResting)
	{
		return;
	}
	const int32 StatementBar = Position.StatementBar;
	const FAcLandscapeStatement& Plan = GetFriendlyStatement(Position.Statement);
	const int32 Step = StatementBar * 6 + Eighth;
	const uint32 Arrangement = Variation(Position.Piece * AcFriendlyStatements + Position.Statement);
	const bool bPassageColour = (Arrangement & 8u) != 0;
	const auto ChordAt = [&](int32 AtBar)
	{
		return AtBar < 4 && bPassageColour ? PassageColour[AtBar] : Harmony[AtBar];
	};
	const FAcFriendlyChord& Chord = FriendlyChords[ChordAt(StatementBar)];
	const float Arc = FriendlyArc[StatementBar] * Plan.Energy
		* (Position.bClosing && StatementBar >= 12 ? FriendlyClosingFade[StatementBar - 12] : 1.0f);
	const float BarSeconds = EighthsPerBar * EighthSeconds();
	const float Swell = Position.PieceBar == 0 ? 1.0f : 0.25f;

	if (Eighth == 0 && (StatementBar % 4 == 0 || ChordAt(StatementBar) != ChordAt(StatementBar - 1)))
	{
		int32 Bars = 1;
		while ((StatementBar + Bars) % 4 != 0 && ChordAt(StatementBar + Bars) == ChordAt(StatementBar))
		{
			++Bars;
		}
		// The organ fades out by the bar line (its release is inside the note's length).
		for (int32 Voice = 0; Voice < 3; ++Voice)
		{
			const FHumanTouch Air = GetHumanTouch(1 + Voice, 0.02f, 0.06f);
			AddVoice(ETimbre::Organ, FriendlyPitch(Chord.Organ[Voice], bDarkMode), 0.012f * Arc * Air.Lift,
				Bars * BarSeconds, -0.25f + 0.25f * Voice, true, ELayer::Ambient, Air.LateSeconds, Swell);
		}
	}

	// The tune: the piano's, or in the interlude the harp's until the piano returns for the release.
	const bool bHarpTune = Plan.bInterlude && Step < 72;
	const TArrayView<const FAcLandscapeNote> Phrase = Plan.bAnswer && Step >= 24 && Step < 48
		? TArrayView<const FAcLandscapeNote>(Climb) : TArrayView<const FAcLandscapeNote>(Tune);
	for (const FAcLandscapeNote& Note : Phrase)
	{
		if (Note.Step == Step)
		{
			const FHumanTouch Touch = GetHumanTouch(5, 0.015f, 0.10f);
			AddVoice(bHarpTune ? ETimbre::ConcertHarp : ETimbre::Piano, FriendlyPitch(Note.Semitones, bDarkMode),
				(bHarpTune ? 0.062f : StatementBar >= 12 ? 0.050f : 0.060f) * Touch.Lift,
				Note.Eighths * EighthSeconds() + 0.05f, 0.10f, true, ELayer::Ambient, Touch.LateSeconds);
			// The viola's harmony under the held notes (not the passing ones), never in the
			// piece's first phrase, and in some statements only from the development on.
			int32 Under = 0;
			if (Note.Eighths >= 3 && (Position.Statement > 0 || Step >= 24) && ((Arrangement & 4u) == 0 || Step >= 48)
				&& FindFriendlyHarmony(Note.Semitones, Chord, Under))
			{
				const int32 Tone = FriendlyPitch(Under, bDarkMode);
				const FHumanTouch Viola = GetHumanTouch(9, 0.020f, 0.08f);
				AddVoice(Tone >= 13 ? ETimbre::ViolaHarmony : ETimbre::ViolaSection, Tone, 0.020f * Arc * Viola.Lift,
					Note.Eighths * EighthSeconds() + 0.15f, -0.30f, true, ELayer::Ambient, Viola.LateSeconds, 0.12f);
			}
			break;
		}
	}
	if (Plan.bDescant && !Plan.bAnswer && !Plan.bInterlude)
	{
		for (const FAcLandscapeNote& Note : Descant)
		{
			if (Note.Step == Step)
			{
				const FHumanTouch Touch = GetHumanTouch(6, 0.02f, 0.08f);
				AddVoice(ETimbre::Organ, FriendlyPitch(Note.Semitones, bDarkMode), 0.014f * Touch.Lift,
					Note.Eighths * EighthSeconds() + 0.2f, 0.35f, true, ELayer::Ambient, Touch.LateSeconds, 0.4f);
				break;
			}
		}
	}
	if (Plan.bInterlude)
	{
		return;
	}

	// The piano's left hand: the bass on each downbeat, and its answering chord tone on the
	// second beat through the development and the fuller statements.
	const bool bFuller = (StatementBar >= 8 && StatementBar < 12) || Plan.bFull;
	if (Eighth == 0 || (Eighth == 3 && bFuller && StatementBar < 14))
	{
		const FHumanTouch Touch = GetHumanTouch(8, 0.010f, 0.10f);
		const int32 Tone = Eighth == 0 ? Chord.Bass : Chord.Answer;
		AddVoice(ETimbre::Piano, FriendlyPitch(Tone, bDarkMode), (Eighth == 0 ? 0.042f : 0.028f) * Arc * Touch.Lift,
			Eighth == 0 ? BarSeconds - 0.15f : 0.8f, -0.20f, true, ELayer::Ambient, Touch.LateSeconds);
	}

	// The guitar: a down-strum on the bar and an up-strum on the second beat from the second
	// phrase through the development (from the start in the fuller statements), the bar's
	// downbeat alone in the opening and the release. Low string to high, about 25 ms apart.
	const bool bStrumming = (StatementBar >= 4 && StatementBar < 12) || (Plan.bFull && StatementBar < 12);
	const bool bUpStrum = Eighth == 3 && bStrumming;
	if ((Eighth == 0 && StatementBar < 14) || bUpStrum)
	{
		const FHumanTouch Touch = GetHumanTouch(10, 0.010f, 0.12f);
		for (int32 String = 0; String < 4; ++String)
		{
			// The up-strum takes the top three strings, high to low.
			if (bUpStrum && String == 3)
			{
				break;
			}
			const int32 Tone = Chord.Strum[bUpStrum ? 3 - String : String];
			AddVoice(ETimbre::ClassicalGuitar, FriendlyPitch(Tone, bDarkMode),
				(bUpStrum ? 0.013f : 0.016f) * Arc * Touch.Lift, FMath::Min(1.0f, (EighthsPerBar - Eighth) * EighthSeconds()),
				0.20f - 0.08f * String, true, ELayer::Ambient, Touch.LateSeconds + 0.025f * String);
		}
	}

	// The harp: a single pluck in the opening, two under the second phrase, rolling eighths
	// through the development (and the fuller statements), one in the first half of the release.
	static constexpr int32 RollUp[6] = {0, 0, 1, 2, 3, 2};
	static constexpr int32 RollDown[6] = {3, 3, 2, 1, 0, 1};
	const bool bRolling = (StatementBar >= 8 && StatementBar < 12) || (Plan.bFull && StatementBar < 12);
	const bool bPluck = bRolling ? Eighth != 0
		: StatementBar < 4 ? Eighth == 4
		: StatementBar < 8 ? Eighth == 1 || Eighth == 4
		: StatementBar < 14 && Eighth == 4;
	if (bPluck)
	{
		// Each pluck is damped by its bar line (the release fades inside the note's length), so a
		// chord's third never rings into the next chord.
		const int32 Tone = Chord.Harp[((Arrangement & 32u) != 0 ? RollDown : RollUp)[Eighth]];
		const FHumanTouch Touch = GetHumanTouch(7, 0.010f, 0.15f);
		AddVoice(ETimbre::ConcertHarp, FriendlyPitch(Tone, bDarkMode), 0.030f * Arc * Touch.Lift,
			FMath::Min(1.2f, (EighthsPerBar - Eighth) * EighthSeconds()), 0.35f, true, ELayer::Ambient, Touch.LateSeconds);
	}
}
