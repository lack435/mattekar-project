#include "AcMusicRenderer.h"
#include "AcMusicLandscapePiece.h"

#include "Containers/ArrayView.h"

namespace
{
	// One chord of the court and camp: the contrabass's root and two bowed tones above it.
	struct FAcHalaetanChord
	{
		int32 Bass;
		int32 Upper[2];
	};
}

// Written in D, like every score, and sounding a tone higher: the Halaetan Isles play in E
// (GetAcMusicScoreRootOffset), the key of the approved march. So in sounding terms: E Aeolian
// over E minor, C, D, G and B minor. Danger turns it Phrygian on the bar line: the F-sharp falls
// to F in every octave (AcLandscapeDarkPitch), so the D chord turns minor and the B chord
// diminished. The bowed tones sit inside the cello section's recorded roots.
static constexpr FAcHalaetanChord HalaetanChords[] =
{
	{-12, {3, 7}},      // D minor
	{-16, {0, 3}},      // B-flat
	{-14, {2, 5}},      // C
	{-9, {7, 10}},      // F
	{-5, {2, 10}}       // A minor
};
enum : int32 { HalaetanDm, HalaetanBb, HalaetanC, HalaetanF, HalaetanAm };

static constexpr float HalaetanArc[AcLandscapeStatementBars] =
{
	0.78f, 0.82f, 0.86f, 0.88f, 0.92f, 0.95f, 0.97f, 0.98f,
	1.00f, 1.00f, 1.00f, 0.98f, 0.94f, 0.90f, 0.86f, 0.82f
};
static constexpr float HalaetanClosingFade[4] = {0.85f, 0.72f, 0.62f, 0.55f};

void FAcMusicRenderer::AddHalaetanScore(uint64 Bar, int32 Eighth)
{
	// Original "Court and Camp", the Halaetan Isles: the Viamontian exiles' cold, martial court.
	// An old trombone states a march in E Aeolian over a snare and a bass drum, and an English
	// harpsichord answers it an octave up while the trombone holds a counter-line beneath. A
	// string bed (a contrabass root and two bowed tones) follows the moving harmony. In the
	// interlude the roles turn: the harpsichord states, the trombone answers and the drums rest.
	// The contrabass and the bass drum step aside for heavy creatures, whose cues live in the
	// same low register.
	// Each piece plays one of three marches (Music card 83): the approved one or an alternate.
	static constexpr FAcLandscapeNote Theme[] =
	{
		{0, 0, 2}, {2, 0, 1}, {3, 7, 3}, {6, 7, 2}, {8, 8, 1}, {9, 7, 2}, {11, 5, 1}, {12, 3, 3}, {15, 0, 3}, {18, 2, 6},
		{24, 7, 2}, {26, 7, 1}, {27, 12, 3}, {30, 10, 2}, {32, 8, 1}, {33, 7, 3}, {36, 5, 2}, {38, 3, 1}, {39, 2, 3},
		{42, 0, 6}
	};
	// "Court procession": the march from the fifth, a dotted procession down, the leading tone
	// before the close.
	static constexpr FAcLandscapeNote CourtProcession[] =
	{
		{0, 7, 2}, {2, 7, 1}, {3, 12, 3}, {6, 10, 2}, {8, 8, 1}, {9, 7, 3}, {12, 5, 2}, {14, 3, 1}, {15, 2, 3},
		{18, 7, 6}, {24, 0, 2}, {26, 0, 1}, {27, 3, 3}, {30, 7, 2}, {32, 5, 1}, {33, 3, 3}, {36, 2, 2}, {38, 2, 1},
		{39, -2, 3}, {42, 0, 6}
	};
	// "Camp call": a bugle-like arpeggio up to the octave, then the march steps home.
	static constexpr FAcLandscapeNote CampCall[] =
	{
		{0, 0, 1}, {1, 3, 1}, {2, 7, 1}, {3, 12, 3}, {6, 10, 2}, {8, 7, 1}, {9, 8, 3}, {12, 5, 2}, {14, 7, 1},
		{15, 3, 3}, {18, 2, 6}, {24, 3, 2}, {26, 5, 1}, {27, 7, 3}, {30, 8, 2}, {32, 7, 1}, {33, 5, 3}, {36, 3, 2},
		{38, 2, 1}, {39, 2, 3}, {42, 0, 6}
	};
	static const TArrayView<const FAcLandscapeNote> Themes[AcRegionThemes] =
	{
		MakeArrayView(Theme), MakeArrayView(CourtProcession), MakeArrayView(CampCall)
	};
	// The approved march's own variants follow; an alternate keeps its own notes, and its answer
	// statements leave the trombone open on the A over the plain harmony instead.
	// Some statements open from the D above, falling to the A.
	static constexpr FAcLandscapeNote HighOpening[] = {{0, 12, 2}, {2, 10, 1}, {3, 7, 3}};
	// Answer statements turn the trombone's second phrase upward and leave it open on the A.
	static constexpr FAcLandscapeNote Answer[] =
	{
		{24, 7, 2}, {26, 8, 1}, {27, 10, 3}, {30, 12, 2}, {32, 10, 1}, {33, 8, 3}, {36, 10, 2}, {38, 12, 1}, {39, 10, 3},
		{42, 7, 6}
	};
	// The trombone's counter-line under the harpsichord's answer: one chord tone a bar.
	static constexpr FAcLandscapeNote Counter[] =
	{
		{48, 7, 6}, {54, 3, 6}, {60, 0, 6}, {66, 2, 6}, {72, 3, 6}, {78, 7, 6}, {84, 5, 6}, {90, 3, 6}
	};
	// Some statements' counter-line climbs to the C before it falls home instead.
	static constexpr FAcLandscapeNote RisingCounter[] =
	{
		{48, 0, 6}, {54, 3, 6}, {60, 8, 6}, {66, 10, 6}, {72, 7, 6}, {78, 3, 6}, {84, 2, 6}, {90, 0, 6}
	};
	// Some statements' harpsichord closes by stepping down from the A instead of repeating
	// the trombone's close, whichever march plays.
	static constexpr FAcLandscapeNote SteppingRelease[] =
	{
		{24, 7, 3}, {27, 5, 3}, {30, 3, 3}, {33, 0, 3}, {36, 2, 3}, {39, -2, 3}, {42, 0, 6}
	};
	static constexpr int32 Harmony[AcLandscapeStatementBars] = {HalaetanDm, HalaetanDm, HalaetanBb, HalaetanAm,
		HalaetanDm, HalaetanF, HalaetanC, HalaetanDm, HalaetanDm, HalaetanDm, HalaetanBb, HalaetanC, HalaetanDm,
		HalaetanF, HalaetanC, HalaetanDm};
	static constexpr int32 AnswerHarmony[4] = {HalaetanDm, HalaetanBb, HalaetanC, HalaetanAm};
	static constexpr int32 PassageColour[4] = {HalaetanDm, HalaetanF, HalaetanDm, HalaetanC};
	// The march: the bar's two beats, with the eighths before each lighter, or in some
	// statements a dotted step that leans on the second beat.
	static constexpr float March[6] = {1.0f, 0.0f, 0.35f, 0.7f, 0.0f, 0.35f};
	static constexpr float DottedMarch[6] = {1.0f, 0.0f, 0.0f, 0.8f, 0.3f, 0.45f};

	const FAcLandscapePosition Position = GetAcLandscapePosition(Bar);
	if (Position.bResting)
	{
		return;
	}
	const int32 StatementBar = Position.StatementBar;
	const FAcLandscapeStatement& Plan = GetAcLandscapeStatement(Position, Variation(Position.Piece));
	const int32 Step = StatementBar * 6 + Eighth;
	const uint32 Arrangement = Variation(Position.Piece * AcLandscapeStatements + Position.Statement);
	const bool bPassageColour = (Arrangement & 8u) != 0;
	const int32 MarchTheme = RegionTheme(Position.Piece);
	const bool bApprovedMarch = MarchTheme == 0;
	// The answer harmony carries the approved march's answer phrase.
	const auto ChordAt = [&](int32 AtBar)
	{
		return AtBar < 4 && bPassageColour ? PassageColour[AtBar]
			: AtBar >= 4 && AtBar < 8 && Plan.bAnswer && bApprovedMarch ? AnswerHarmony[AtBar - 4] : Harmony[AtBar];
	};
	const FAcHalaetanChord& Chord = HalaetanChords[ChordAt(StatementBar)];
	const float Arc = HalaetanArc[StatementBar] * Plan.Energy
		* (Position.bClosing && StatementBar >= 12 ? HalaetanClosingFade[StatementBar - 12] : 1.0f);
	const float BarSeconds = EighthsPerBar * EighthSeconds();
	const bool bHeavy = IsAcMusicHeavyCreatureNear(ScoreParameters);
	// The march, the counter-line, the court's comps and the drums follow the score's own shaped
	// dynamics (Music card 85), a march's: the 1 and the 4 both strong and the off-eighths low,
	// a four-bar phrase opening strong with a softer answer, the march leaning into its top notes;
	// the held string bed keeps its arc. The make-up holds the score at its approved level.
	static constexpr FAcShapedProfile MarchDynamics{{0.0f, -3.0f, -3.5f, -0.8f, -3.0f, -3.5f}, {0.0f, -1.5f, -0.5f, -2.0f}};
	constexpr float ShapedDepth = 1.0f;
	constexpr float ShapedMakeup = 1.09f;
	const auto Shaped = [&](int32 AtEighth, float AccentDb)
	{
		return ShapedMakeup * GetAcShapedLevel(StatementBar, AtEighth, AccentDb, ShapedDepth, MarchDynamics);
	};

	// The string bed, re-bowed at each chord change and at least every two bars; into a new
	// chord the bow lifts as the bar ends, into the same chord it overlaps.
	if (Eighth == 0 && (StatementBar % 2 == 0 || ChordAt(StatementBar) != ChordAt(StatementBar - 1)))
	{
		const int32 Bars = StatementBar % 2 == 0 && ChordAt(StatementBar + 1) == ChordAt(StatementBar) ? 2 : 1;
		const bool bChordChanges = StatementBar + Bars >= AcLandscapeStatementBars
			|| ChordAt(StatementBar + Bars) != ChordAt(StatementBar);
		const float Seconds = Bars * BarSeconds + (bChordChanges ? -0.35f : 0.1f);
		const float Swell = Position.PieceBar == 0 ? 1.2f : 0.4f;
		if (!bHeavy)
		{
			const FHumanTouch Touch = GetHumanTouch(1, 0.03f, 0.08f);
			AddVoice(ETimbre::Contrabass, AcLandscapeDarkPitch(Chord.Bass, bDarkMode), 0.029f * Arc * Touch.Lift, Seconds,
				-0.20f, true, ELayer::Ambient, Touch.LateSeconds, Swell);
		}
		for (int32 Voice = 0; Voice < 2; ++Voice)
		{
			const FHumanTouch Touch = GetHumanTouch(2 + Voice, 0.03f, 0.08f);
			AddVoice(ETimbre::Bowed, AcLandscapeDarkPitch(Chord.Upper[Voice], bDarkMode), 0.016f * Arc * Touch.Lift, Seconds,
				Voice == 0 ? -0.35f : 0.35f, true, ELayer::Ambient, Touch.LateSeconds + 0.04f * Voice, Swell);
		}
	}

	// The camp's drums: a snare march (lighter in the plainer statements, with a pickup into
	// each phrase in the fuller ones) and a bass drum on the downbeats. They rest in the
	// interlude.
	if (!Plan.bInterlude)
	{
		const bool bFill = Plan.bFull && StatementBar % 8 == 7 && Eighth >= 3;
		const float Weight = bFill ? 0.45f + 0.15f * (Eighth - 3)
			: Plan.bFull ? ((Arrangement & 4u) != 0 ? DottedMarch : March)[Eighth]
			: (Arrangement & 4u) != 0 ? 0.8f * DottedMarch[Eighth]
			: Eighth == 0 ? 0.8f : Eighth == 3 ? 0.55f : Eighth == 5 && StatementBar % 2 == 1 ? 0.25f : 0.0f;
		if (Weight > 0.0f)
		{
			const FHumanTouch Touch = GetHumanTouch(4, 0.010f, 0.15f);
			AddVoice(ETimbre::SnareDrum, 0, 0.044f * Weight * Arc * Shaped(Eighth, 0.0f) * Touch.Lift, 0.4f, 0.15f, false, ELayer::Ambient,
				Touch.LateSeconds);
		}
		if (Eighth == 0 && !bHeavy && (Plan.bFull || StatementBar % 2 == 0))
		{
			const FHumanTouch Touch = GetHumanTouch(5, 0.008f, 0.10f);
			AddVoice(ETimbre::BassDrum, 0, 0.044f * Arc * Shaped(0, 0.0f) * Touch.Lift, 0.8f, -0.05f, false, ELayer::Ambient,
				Touch.LateSeconds);
		}
	}

	// The theme and its answer. The trombone states the first eight bars and the harpsichord
	// answers an octave up, closing on the high D; in the interlude the harpsichord states and
	// the trombone answers.
	const bool bFirstHalf = Step < 48;
	const bool bHarpsichordLeads = Plan.bInterlude ? bFirstHalf : !bFirstHalf;
	const int32 PhraseStep = bFirstHalf ? Step : Step - 48;
	const bool bAnswerPhrase = bFirstHalf && !Plan.bInterlude && Plan.bAnswer && PhraseStep >= 24;
	const TArrayView<const FAcLandscapeNote> Phrase = bFirstHalf && PhraseStep < 6 && (Arrangement & 16u) != 0 && bApprovedMarch
		? TArrayView<const FAcLandscapeNote>(HighOpening)
		: bAnswerPhrase && bApprovedMarch ? TArrayView<const FAcLandscapeNote>(Answer)
		: !bFirstHalf && PhraseStep >= 24 && (Arrangement & 64u) != 0 ? TArrayView<const FAcLandscapeNote>(SteppingRelease)
		: Themes[MarchTheme];
	for (const FAcLandscapeNote& Note : Phrase)
	{
		if (Note.Step == PhraseStep)
		{
			const bool bLast = PhraseStep == 42 && Note.Semitones == 0;
			// An alternate's answer statement leaves the trombone open on the A.
			const int32 Semitones = bAnswerPhrase && !bApprovedMarch && PhraseStep == 42 ? 7 : Note.Semitones;
			// The march leans into its top notes (the C and the octave D).
			const float Level = Shaped(Eighth, Note.Semitones >= 10 ? 1.5f : 0.0f);
			if (bHarpsichordLeads)
			{
				const FHumanTouch Touch = GetHumanTouch(6, 0.012f, 0.10f);
				const int32 Tone = Note.Semitones + 12 + (bLast && !bFirstHalf ? 12 : 0);
				AddVoice(ETimbre::HarpsichordEnglish, AcLandscapeDarkPitch(Tone, bDarkMode), 0.075f * Level * Touch.Lift,
					Note.Eighths * EighthSeconds(), 0.20f, true, ELayer::Ambient, Touch.LateSeconds);
			}
			else
			{
				const FHumanTouch Touch = GetHumanTouch(7, 0.015f, 0.08f);
				AddVoice(ETimbre::OldTrombone, AcLandscapeDarkPitch(Semitones, bDarkMode),
					(StatementBar >= 12 ? 0.061f : 0.070f) * Level * Touch.Lift, Note.Eighths * EighthSeconds() * 0.92f, -0.15f, true,
					ELayer::Ambient, Touch.LateSeconds);
			}
			break;
		}
	}

	// The trombone's counter-line under the harpsichord's answer, in the fuller and descant
	// statements.
	if ((Plan.bFull || Plan.bDescant) && !Plan.bInterlude && !bFirstHalf)
	{
		for (const FAcLandscapeNote& Note : (Arrangement & 128u) != 0 ? TArrayView<const FAcLandscapeNote>(RisingCounter)
			: TArrayView<const FAcLandscapeNote>(Counter))
		{
			if (Note.Step == Step)
			{
				const FHumanTouch Touch = GetHumanTouch(8, 0.02f, 0.10f);
				AddVoice(ETimbre::OldTrombone, AcLandscapeDarkPitch(Note.Semitones, bDarkMode), 0.035f * Arc * Shaped(Eighth, 0.0f) * Touch.Lift,
					Note.Eighths * EighthSeconds() * 0.95f, -0.30f, true, ELayer::Ambient, Touch.LateSeconds);
				break;
			}
		}
	}

	// Under the trombone's statement in the fuller statements (and some descant ones), the
	// harpsichord strikes the chord's bowed tones an octave up on the second beat, or in some
	// statements on the downbeat: the court keeping time with the camp.
	const bool bCourtComps = Plan.bFull || (Plan.bDescant && (Arrangement & 32u) != 0);
	if (bCourtComps && !Plan.bInterlude && bFirstHalf && Eighth == ((Arrangement & 256u) != 0 ? 0 : 3))
	{
		for (int32 Voice = 0; Voice < 2; ++Voice)
		{
			const FHumanTouch Touch = GetHumanTouch(9 + Voice, 0.015f, 0.12f);
			AddVoice(ETimbre::HarpsichordEnglish, AcLandscapeDarkPitch(Chord.Upper[Voice] + 12, bDarkMode),
				0.026f * Arc * Shaped(Eighth, 0.0f) * Touch.Lift, 2.0f * EighthSeconds(), 0.40f, true, ELayer::Ambient,
				Touch.LateSeconds + 0.03f * Voice);
		}
	}
}
