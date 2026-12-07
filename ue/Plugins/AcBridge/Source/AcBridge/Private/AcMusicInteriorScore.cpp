#include "AcMusicRenderer.h"
#include "AcMusicLandscapePiece.h"

#include "Containers/ArrayView.h"

namespace
{
	// One chord under the dungeon's calls: the cello section's root and fifth (never a third)
	// and two tones the contrabass's pizzicato footsteps walk between.
	struct FAcDungeonChord
	{
		int32 Cellos[2];
		int32 Steps[2];
	};
}

// D Phrygian (always dark here): D, E-flat, C and G minor. No chord holds a tone a semitone
// from the call it sounds under: the E-flat calls sit over E-flat or C, and the rising
// answer's B-flat over G minor. The cellos' E-flat chord sits an octave up, where they are
// recorded; every cello note is within two semitones of a recorded root.
static constexpr FAcDungeonChord DungeonChords[] =
{
	{{-12, -5}, {-12, -5}}, // D
	{{1, 8}, {-11, -4}},    // E-flat
	{{-14, -7}, {-14, -7}}, // C
	{{-7, 0}, {-7, -2}}     // G minor
};
enum : int32 { DungeonD, DungeonEb, DungeonC, DungeonGm };

static constexpr float DungeonArc[AcLandscapeStatementBars] =
{
	0.72f, 0.76f, 0.80f, 0.82f, 0.86f, 0.90f, 0.92f, 0.95f,
	1.00f, 1.00f, 1.00f, 0.97f, 0.92f, 0.88f, 0.84f, 0.80f
};
static constexpr float DungeonClosingFade[4] = {0.85f, 0.72f, 0.62f, 0.55f};

void FAcMusicRenderer::AddInteriorScore(uint64 Bar, int32 Eighth)
{
	// Original "Stone below", the generic dungeon: a solo cello calls in its dark middle
	// register across a low cello-section drone, in Phrygian; a viola-section tremolo is the unease
	// under the second call and carries the theme in the interlude; a solo contrabass's
	// pizzicato is the motion, footsteps that quicken through the development.
	static constexpr FAcLandscapeNote Calls[] =
	{
		{0, 12, 5}, {6, 13, 5}, {12, 15, 11},
		{24, 19, 5}, {30, 15, 5}, {36, 13, 11},
		{48, 22, 5}, {54, 19, 5}, {60, 20, 5}, {66, 19, 5},
		{72, 15, 5}, {78, 13, 5}, {84, 12, 11}
	};
	// Some statements open from the fifth; answer statements rise through the second call.
	static constexpr FAcLandscapeNote HighOpening[] = {{0, 19, 5}, {6, 20, 5}};
	static constexpr FAcLandscapeNote RisingCall[] = {{24, 19, 5}, {30, 20, 5}, {36, 22, 11}};
	// The violas' unease: long swells under the second call and through the development.
	static constexpr FAcLandscapeNote Unease[] = {{24, 7, 12}, {36, 5, 12}, {48, 10, 12}, {60, 5, 12}};
	static constexpr int32 Harmony[AcLandscapeStatementBars] = {DungeonD, DungeonEb, DungeonEb, DungeonEb, DungeonD, DungeonD,
		DungeonC, DungeonC, DungeonC, DungeonC, DungeonGm, DungeonGm, DungeonEb, DungeonEb, DungeonD, DungeonD};
	static constexpr int32 RisingHarmony[4] = {DungeonD, DungeonGm, DungeonC, DungeonC};

	const FAcLandscapePosition Position = GetAcLandscapePosition(Bar);
	if (Position.bResting)
	{
		return;
	}
	const int32 StatementBar = Position.StatementBar;
	const FAcLandscapeStatement& Plan = GetAcLandscapeStatement(Position, Variation(Position.Piece));
	const int32 Step = StatementBar * 6 + Eighth;
	const uint32 Arrangement = Variation(Position.Piece * AcLandscapeStatements + Position.Statement);
	const auto ChordAt = [&](int32 AtBar)
	{
		return AtBar >= 4 && AtBar < 8 && Plan.bAnswer ? RisingHarmony[AtBar - 4] : Harmony[AtBar];
	};
	const FAcDungeonChord& Chord = DungeonChords[ChordAt(StatementBar)];
	const float Arc = DungeonArc[StatementBar] * Plan.Energy
		* (Position.bClosing && StatementBar >= 12 ? DungeonClosingFade[StatementBar - 12] : 1.0f);
	const float BarSeconds = EighthsPerBar * EighthSeconds();
	const float Swell = Position.PieceBar == 0 ? 1.0f : 0.3f;

	// The drone holds each chord until the harmony moves or its four-bar phrase ends; it
	// steps aside while a heavy creature owns the low register.
	if (Eighth == 0 && (StatementBar % 4 == 0 || ChordAt(StatementBar) != ChordAt(StatementBar - 1))
		&& !IsAcMusicHeavyCreatureNear(ScoreParameters))
	{
		int32 Bars = 1;
		while ((StatementBar + Bars) % 4 != 0 && ChordAt(StatementBar + Bars) == ChordAt(StatementBar))
		{
			++Bars;
		}
		for (int32 Voice = 0; Voice < 2; ++Voice)
		{
			const FHumanTouch Low = GetHumanTouch(1 + Voice, 0.02f, 0.06f);
			AddVoice(ETimbre::Bowed, Chord.Cellos[Voice], (Voice == 0 ? 0.022f : 0.015f) * Arc * Low.Lift,
				Bars * BarSeconds + 0.25f, Voice == 0 ? -0.15f : 0.25f, true, ELayer::Ambient, Low.LateSeconds, Swell);
		}
	}

	// The calls: the solo cello's, or in the interlude the violas' tremolo until the cello
	// returns for the release.
	const bool bViolaTheme = Plan.bInterlude && Step < 72;
	const TArrayView<const FAcLandscapeNote> Phrase = Step < 12 && (Arrangement & 16u) != 0 ? TArrayView<const FAcLandscapeNote>(HighOpening)
		: Plan.bAnswer && Step >= 24 && Step < 48 ? TArrayView<const FAcLandscapeNote>(RisingCall)
		: TArrayView<const FAcLandscapeNote>(Calls);
	for (const FAcLandscapeNote& Note : Phrase)
	{
		if (Note.Step == Step)
		{
			const FHumanTouch Touch = GetHumanTouch(5, 0.015f, 0.08f);
			AddVoice(bViolaTheme ? ETimbre::ViolaTremolo : ETimbre::BigCatCello, Note.Semitones,
				(bViolaTheme ? 0.030f : StatementBar >= 12 ? 0.056f : 0.066f) * Touch.Lift,
				Note.Eighths * EighthSeconds() + 0.10f, -0.15f, true, ELayer::Ambient, Touch.LateSeconds);
			break;
		}
	}
	if (Plan.bDescant && !Plan.bInterlude)
	{
		for (const FAcLandscapeNote& Note : Unease)
		{
			if (Note.Step == Step)
			{
				const FHumanTouch Touch = GetHumanTouch(6, 0.02f, 0.10f);
				AddVoice(ETimbre::ViolaTremolo, Note.Semitones, 0.014f * Touch.Lift, Note.Eighths * EighthSeconds() + 0.3f,
					0.40f, true, ELayer::Ambient, Touch.LateSeconds, 1.0f);
				break;
			}
		}
	}

	// Footsteps: one every other bar in the opening, two a bar under the second call,
	// dotted-quarter strides through the development (from the start in the fuller
	// statements), one a bar in the release. Some statements step on the off-beat.
	if (Plan.bInterlude)
	{
		return;
	}
	const bool bStriding = (StatementBar >= 8 && StatementBar < 12) || (Plan.bFull && StatementBar < 12);
	const int32 Offbeat = (Arrangement & 32u) != 0 ? 2 : 3;
	const bool bStep = bStriding ? Eighth == 0 || Eighth == Offbeat
		: StatementBar < 4 ? Eighth == 0 && StatementBar % 2 == 0
		: StatementBar < 8 ? Eighth == 0 || Eighth == Offbeat
		: StatementBar < 14 && Eighth == 0;
	if (bStep)
	{
		const FHumanTouch Touch = GetHumanTouch(7, 0.012f, 0.15f);
		AddVoice(ETimbre::ContrabassPizzicato, Chord.Steps[Eighth == 0 ? 0 : 1], (Eighth == 0 ? 0.050f : 0.036f) * Arc * Touch.Lift,
			1.0f, 0.10f, true, ELayer::Ambient, Touch.LateSeconds);
	}
}
