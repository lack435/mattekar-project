#include "AcMusicRenderer.h"
#include "AcMusicLandscapePiece.h"

#include "Containers/ArrayView.h"

// Grassland's calm track, "Long grass" (Music card 104): the same land as "Weathered road" at a
// slower hour. A solo violin sings the road theme's head (D-A-C-A-F-E-D) as an air in 3/4 at
// quarter = 69, then climbs to the D above and settles, over a fingerpicked classical guitar and
// a low bowed bed; the oboe, Grassland's own voice, takes the head in some statements and the
// violin answers. No drums. Ported from the listener-approved clip (card104_tracks.py).

namespace
{
	// One chord of the air: the guitar's four strings (the bass first), the bowed bed's root and
	// the viola section's pad (third and fifth), in semitones from D. Every guitar and pad note
	// sits within two semitones of a recorded root.
	struct FAcLongGrassChord
	{
		int32 Guitar[4];
		int32 Bed;
		int32 Pad[2];
	};

	enum class ELongGrassVoice : uint8 { Violin, Oboe, Guitar };

	// What a statement does: who sings the head and the climb, whether the climb reaches the F
	// above, how the guitar picks and whether the violas hold the harmony.
	struct FAcLongGrassStatement
	{
		ELongGrassVoice Head;
		ELongGrassVoice Climb;
		bool bHighClimb;
		bool bFlowing;
		bool bPad;
		float Energy;
	};
}

enum : int32 { LongGrassDm, LongGrassF, LongGrassC, LongGrassG };
static constexpr FAcLongGrassChord LongGrassChords[] =
{
	{{0, 7, 12, 15}, -12, {3, 7}},
	{{3, 7, 10, 15}, -9, {7, 10}},
	{{-2, 5, 10, 14}, -14, {2, 5}},
	{{-7, 0, 5, 9}, -7, {9, 12}}
};

// The head (bars 0-3) and the climb (bars 4-7), from the approved clip, at D4. The high climb
// reaches the F above in the answering statements.
static constexpr FAcLandscapeNote LongGrassHead[] =
{
	{0, 12, 4}, {4, 19, 2}, {6, 22, 3}, {9, 19, 1}, {10, 15, 2}, {12, 14, 2}, {14, 12, 8}, {22, 14, 1}, {23, 15, 1}
};
static constexpr FAcLandscapeNote LongGrassClimb[] =
{
	{24, 17, 3}, {27, 19, 1}, {28, 22, 2}, {30, 24, 4}, {34, 22, 2}, {36, 21, 2}, {38, 19, 1}, {39, 17, 1}, {40, 15, 2},
	{42, 14, 2}, {44, 12, 4}
};
static constexpr FAcLandscapeNote LongGrassHighClimb[] =
{
	{24, 17, 3}, {27, 19, 1}, {28, 22, 2}, {30, 24, 2}, {32, 26, 2}, {34, 27, 4}, {38, 26, 1}, {39, 24, 1}, {40, 22, 2},
	{42, 19, 2}, {44, 12, 4}
};
static constexpr int32 LongGrassHeadHarmony[4] = {LongGrassDm, LongGrassF, LongGrassC, LongGrassDm};
static constexpr int32 LongGrassClimbHarmony[4] = {LongGrassG, LongGrassC, LongGrassG, LongGrassDm};
// The high climb's D-E-F sits over D minor, its held F leaning into C.
static constexpr int32 LongGrassHighClimbHarmony[4] = {LongGrassG, LongGrassDm, LongGrassC, LongGrassDm};

// Eight statements: the opening, the oboe's head, the interlude (the guitar alone sings the air),
// the return with the violas, two answering statements that climb to the F, a quieter statement
// and the closing. Some pieces swap the interlude and the return.
static constexpr FAcLongGrassStatement LongGrassPlan[] =
{
	{ELongGrassVoice::Violin, ELongGrassVoice::Violin, false, false, false, 0.85f},
	{ELongGrassVoice::Oboe, ELongGrassVoice::Violin, false, true, false, 0.90f},
	{ELongGrassVoice::Guitar, ELongGrassVoice::Guitar, false, false, false, 0.78f},
	{ELongGrassVoice::Violin, ELongGrassVoice::Violin, false, true, true, 0.95f},
	{ELongGrassVoice::Violin, ELongGrassVoice::Violin, true, true, true, 1.00f},
	{ELongGrassVoice::Oboe, ELongGrassVoice::Violin, true, true, true, 1.00f},
	{ELongGrassVoice::Violin, ELongGrassVoice::Violin, false, false, false, 0.90f},
	{ELongGrassVoice::Oboe, ELongGrassVoice::Violin, false, false, false, 0.85f}
};
static_assert(UE_ARRAY_COUNT(LongGrassPlan) == AcGrasslandLongGrassTrack.Statements);

static constexpr float LongGrassArc[8] = {0.80f, 0.85f, 0.90f, 0.88f, 0.92f, 1.00f, 0.96f, 0.86f};
static constexpr float LongGrassClosingFade[3] = {0.85f, 0.70f, 0.60f};

void FAcMusicRenderer::AddGrasslandLongGrass(uint64 Bar, int32 Eighth)
{
	const FAcLandscapePosition Position = GetAcLandscapeTrackPosition(Bar, AcGrasslandLongGrassTrack);
	if (Position.bResting)
	{
		return;
	}
	const bool bSwap = (Variation(Position.Piece) & 1u) != 0 && (Position.Statement == 2 || Position.Statement == 3);
	const FAcLongGrassStatement& Plan = LongGrassPlan[bSwap ? 5 - Position.Statement : Position.Statement];
	const uint32 Arrangement = Variation(Position.Piece * AcGrasslandLongGrassTrack.Statements + Position.Statement);
	const bool bInterlude = Plan.Head == ELongGrassVoice::Guitar;
	const int32 StatementBar = Position.StatementBar;
	const int32 Step = StatementBar * 6 + Eighth;
	const bool bClimbHalf = StatementBar >= 4;
	const auto ChordAt = [&](int32 AtBar)
	{
		return AtBar < 4 ? LongGrassHeadHarmony[AtBar]
			: (Plan.bHighClimb ? LongGrassHighClimbHarmony : LongGrassClimbHarmony)[AtBar - 4];
	};
	const FAcLongGrassChord& Chord = LongGrassChords[ChordAt(StatementBar)];
	const float Arc = LongGrassArc[StatementBar] * Plan.Energy
		* (Position.bClosing && StatementBar >= 5 ? LongGrassClosingFade[StatementBar - 5] : 1.0f);
	const float BarSeconds = EighthsPerBar * EighthSeconds();

	if (Eighth == 0)
	{
		// The bowed bed holds each chord's root until the harmony moves or two bars pass.
		if (StatementBar % 2 == 0 || ChordAt(StatementBar) != ChordAt(StatementBar - 1))
		{
			const int32 Bars = StatementBar % 2 == 0 && StatementBar + 1 < 8 && ChordAt(StatementBar + 1) == ChordAt(StatementBar)
				? 2 : 1;
			const FHumanTouch Bed = GetHumanTouch(1, 0.02f, 0.06f);
			AddVoice(ETimbre::Bowed, AcLandscapeDarkPitch(Chord.Bed, bDarkMode), 0.036f * Arc * Bed.Lift, Bars * BarSeconds - 0.2f,
				-0.2f, true, ELayer::Ambient, Bed.LateSeconds, Position.PieceBar == 0 ? 1.2f : 0.5f);
		}
		// The violas hold the chord's third and fifth in the fuller statements.
		if (Plan.bPad && !bInterlude)
		{
			for (int32 Voice = 0; Voice < 2; ++Voice)
			{
				const FHumanTouch Pad = GetHumanTouch(2 + Voice, 0.03f, 0.08f);
				AddVoice(ETimbre::ViolaSection, AcLandscapeDarkPitch(Chord.Pad[Voice], bDarkMode), 0.018f * Arc * Pad.Lift,
					BarSeconds + 0.15f, Voice == 0 ? -0.35f : -0.15f, true, ELayer::Ambient, Pad.LateSeconds, 0.4f);
			}
		}
	}

	// The air: the violin or the oboe at D4, or in the interlude the guitar an octave down.
	const ELongGrassVoice Lead = bClimbHalf ? Plan.Climb : Plan.Head;
	const TArrayView<const FAcLandscapeNote> Phrase = !bClimbHalf ? MakeArrayView(LongGrassHead)
		: Plan.bHighClimb ? MakeArrayView(LongGrassHighClimb) : MakeArrayView(LongGrassClimb);
	for (const FAcLandscapeNote& Note : Phrase)
	{
		if (Note.Step != Step)
		{
			continue;
		}
		const FHumanTouch Touch = GetHumanTouch(5, 0.015f, 0.08f);
		if (Lead == ELongGrassVoice::Guitar)
		{
			AddVoice(ETimbre::ClassicalGuitar, AcLandscapeDarkPitch(Note.Semitones - 12, bDarkMode), 0.078f * Arc * Touch.Lift,
				Note.Eighths * EighthSeconds() + 0.6f, 0.15f, true, ELayer::Ambient, Touch.LateSeconds);
		}
		else
		{
			const bool bViolin = Lead == ELongGrassVoice::Violin;
			AddVoice(bViolin ? ETimbre::Violin : ETimbre::Oboe, AcLandscapeDarkPitch(Note.Semitones, bDarkMode),
				(bViolin ? 0.075f : 0.066f) * (0.6f + 0.4f * Arc) * Touch.Lift, Note.Eighths * EighthSeconds() + 0.12f,
				bViolin ? -0.1f : 0.15f, true, ELayer::Ambient, Touch.LateSeconds);
		}
		break;
	}

	// The guitar's fingerpicking: the bass and three strings rising, every eighth in the flowing
	// statements, under the interlude only its bass. The closing statement's last bar rolls the
	// chord once and lets it ring.
	static constexpr int32 Sparse[6] = {0, -1, 2, 3, 1, -1};
	static constexpr int32 Flowing[6] = {0, 1, 2, 3, 2, 1};
	static constexpr float Weight[6] = {0.70f, 0.42f, 0.55f, 0.50f, 0.45f, 0.40f};
	if (Position.bClosing && StatementBar == 7)
	{
		if (Eighth == 0)
		{
			for (int32 String = 0; String < 4; ++String)
			{
				const FHumanTouch Roll = GetHumanTouch(7 + String, 0.008f, 0.10f);
				AddVoice(ETimbre::ClassicalGuitar, AcLandscapeDarkPitch(Chord.Guitar[String], bDarkMode),
					0.045f * (1.0f - 0.12f * String) * Arc * Roll.Lift, 3.0f * BarSeconds, 0.25f, true, ELayer::Ambient,
					0.07f * String + Roll.LateSeconds);
			}
		}
		return;
	}
	const bool bFlowing = Plan.bFlowing || (!bInterlude && (Arrangement & 4u) != 0 && StatementBar >= 4);
	const int32 String = bInterlude ? (Eighth == 0 ? 0 : -1) : (bFlowing ? Flowing : Sparse)[Eighth];
	if (String >= 0)
	{
		const FHumanTouch Pick = GetHumanTouch(7, 0.010f, 0.15f);
		AddVoice(ETimbre::ClassicalGuitar, AcLandscapeDarkPitch(Chord.Guitar[String], bDarkMode),
			0.045f * Weight[Eighth] * Arc * Pick.Lift, 3.0f * EighthSeconds(), 0.25f, true, ELayer::Ambient, Pick.LateSeconds);
	}
}
