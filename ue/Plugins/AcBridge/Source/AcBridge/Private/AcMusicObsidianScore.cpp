#include "AcMusicRenderer.h"
#include "AcMusicLandscapePiece.h"

#include "Containers/ArrayView.h"

// The pedalled piano's low open fifths (root, fifth and octave) under each chord.
static constexpr int32 ObsidianStrikes[][3] =
{
	{-12, -5, 0},       // D
	{-16, -9, -4},      // B-flat
	{-17, -10, -5},     // A
	{-11, -4, 1}        // E-flat, under threat
};
enum : int32 { ObsidianD, ObsidianBb, ObsidianA, ObsidianEb };

static constexpr float ObsidianArc[AcLandscapeStatementBars] =
{
	0.80f, 0.84f, 0.88f, 0.90f, 0.94f, 0.97f, 0.98f, 0.96f,
	0.94f, 0.96f, 1.00f, 1.00f, 0.97f, 0.93f, 0.88f, 0.84f
};
static constexpr float ObsidianClosingFade[4] = {0.85f, 0.72f, 0.62f, 0.55f};

// D Hungarian minor (D E F G# A Bb C#). Danger recolours the mode on the bar line: the E falls
// to E-flat and the G-sharp to G (D Eb F G A Bb C#, a Neapolitan minor), and the A chord's place
// goes to the Neapolitan E-flat.
static int32 ObsidianDarkPitch(int32 Semitones, bool bDark)
{
	const int32 PitchClass = (Semitones % 12 + 12) % 12;
	return bDark && (PitchClass == 2 || PitchClass == 6) ? Semitones - 1 : Semitones;
}

void FAcMusicRenderer::AddObsidianScore(uint64 Bar, int32 Eighth)
{
	// Original "Scorched Hall", the Obsidian Plains: in a burned-out hall a low piano states an
	// eight-bar lament in D Hungarian minor, the augmented second (F to G-sharp) its alien
	// colour, and struck glass answers with the whole lament in its lowest register, the blue
	// crystals of the array that made the plains. Under both, a cello section holds a static D
	// pedal and the pedalled piano strikes low open fifths every second bar (D, D, B-flat, A)
	// like the crater's columns. The pedal and the strikes step aside for heavy creatures, whose
	// cues live in the same low register.
	// Each piece plays one of three laments (Music card 83): the approved one or an alternate.
	static constexpr FAcLandscapeNote Theme[] =
	{
		{0, 7, 3}, {3, 8, 1}, {4, 7, 2}, {6, 6, 3}, {9, 3, 3}, {12, 2, 2}, {14, 3, 1}, {15, 6, 3}, {18, 7, 6},
		{24, 12, 3}, {27, 11, 1}, {28, 8, 2}, {30, 7, 3}, {33, 6, 3}, {36, 3, 2}, {38, 2, 1}, {39, 3, 3}, {42, 0, 6}
	};
	// "Falling ember": down from the octave, the leading tone below the tonic its last turn.
	static constexpr FAcLandscapeNote FallingEmber[] =
	{
		{0, 12, 3}, {3, 11, 1}, {4, 8, 2}, {6, 7, 3}, {9, 6, 2}, {11, 3, 1}, {12, 2, 3}, {15, 3, 3}, {18, 6, 6},
		{24, 7, 2}, {26, 8, 1}, {27, 7, 3}, {30, 6, 3}, {33, 3, 2}, {35, 2, 1}, {36, 2, 3}, {39, -1, 3}, {42, 0, 6}
	};
	// "Augmented sigh": leaning on the F to G-sharp augmented second, the alien colour.
	static constexpr FAcLandscapeNote AugmentedSigh[] =
	{
		{0, 3, 2}, {2, 6, 1}, {3, 7, 3}, {6, 6, 2}, {8, 3, 1}, {9, 2, 3}, {12, 0, 3}, {15, 3, 3}, {18, 7, 6},
		{24, 8, 3}, {27, 7, 1}, {28, 6, 2}, {30, 3, 3}, {33, 6, 3}, {36, 2, 2}, {38, 3, 1}, {39, 2, 3}, {42, 0, 6}
	};
	static const TArrayView<const FAcLandscapeNote> Themes[AcRegionThemes] =
	{
		MakeArrayView(Theme), MakeArrayView(FallingEmber), MakeArrayView(AugmentedSigh)
	};
	// The theme's bass, bar by bar: D, D, D, D, B-flat, B-flat, A, D.
	static constexpr int32 Harmony[8] = {ObsidianD, ObsidianD, ObsidianD, ObsidianD, ObsidianBb, ObsidianBb, ObsidianA,
		ObsidianD};
	// The glass sounds the theme two octaves above the piano: D5 to D6, its lowest register.
	constexpr int32 GlassOctaves = 24;

	const FAcLandscapePosition Position = GetAcLandscapePosition(Bar);
	if (Position.bResting)
	{
		return;
	}
	const int32 StatementBar = Position.StatementBar;
	const FAcLandscapeStatement& Plan = GetAcLandscapeStatement(Position, Variation(Position.Piece));
	const uint32 Arrangement = Variation(Position.Piece * AcLandscapeStatements + Position.Statement);
	const auto ChordAt = [&](int32 AtBar)
	{
		const int32 Picked = Harmony[AtBar % 8];
		return bDarkMode && Picked == ObsidianA ? ObsidianEb : Picked;
	};
	const int32 Chord = ChordAt(StatementBar);
	const float Arc = ObsidianArc[StatementBar] * Plan.Energy
		* (Position.bClosing && StatementBar >= 12 ? ObsidianClosingFade[StatementBar - 12] : 1.0f);
	const float BarSeconds = EighthsPerBar * EighthSeconds();
	const bool bHeavy = IsAcMusicHeavyCreatureNear(ScoreParameters);
	// The lament, its low doubling and the strikes follow the shaped dynamics (the 1 loudest
	// and the bar sliding down, two-bar phrases opening strong, the answer building), and the
	// lament leans into its high notes; the held pedal keeps its arc. The listener compared the
	// matched depth, 1.75x, an overdone 3x and gentler glass at 3x, and picked 1.75x on every voice;
	// the make-up holds the score near its approved level (about 0.4 dB above, as auditioned).
	constexpr float ShapedDepth = 1.75f;
	constexpr float ShapedMakeup = 1.37f;
	const auto Shaped = [&](int32 AtEighth, float AccentDb)
	{
		return ShapedMakeup * GetAcShapedLevel(StatementBar, AtEighth, AccentDb, ShapedDepth);
	};

	// The pedal: D and the A above, re-bowed at least every two bars. The A gives way while the
	// B-flat chord strikes beneath it, so it never sits against the strike's B-flat, and under
	// threat the whole pedal rests through the E-flat chord. Into a change the bow lifts before
	// the next strike, as the strikes' pedal does. Every statement opens on the D chord, so a
	// pedal that reaches the next statement carries on into it, except into the closing rest.
	const auto PedalVoices = [&](int32 AtBar)
	{
		if (AtBar >= AcLandscapeStatementBars)
		{
			return Position.bClosing ? 0 : 2;
		}
		const int32 Picked = ChordAt(AtBar);
		return Picked == ObsidianEb ? 0 : Picked == ObsidianBb ? 1 : 2;
	};
	const int32 PedalCount = PedalVoices(StatementBar);
	if (Eighth == 0 && !bHeavy && PedalCount > 0 && (StatementBar % 2 == 0 || PedalCount != PedalVoices(StatementBar - 1)))
	{
		const int32 Bars = StatementBar % 2 == 0 && StatementBar + 1 < AcLandscapeStatementBars
			&& PedalVoices(StatementBar + 1) == PedalCount ? 2 : 1;
		const bool bChanges = PedalVoices(StatementBar + Bars) != PedalCount;
		const float Seconds = Bars * BarSeconds + (bChanges ? -0.35f : 0.1f);
		const float Swell = Position.PieceBar == 0 ? 1.5f : 0.5f;
		for (int32 Voice = 0; Voice < PedalCount; ++Voice)
		{
			const FHumanTouch Touch = GetHumanTouch(1 + Voice, 0.03f, 0.08f);
			AddVoice(ETimbre::Bowed, Voice == 0 ? 0 : 7, (Voice == 0 ? 0.015f : 0.010f) * Arc * Touch.Lift, Seconds,
				Voice == 0 ? -0.20f : 0.25f, true, ELayer::Ambient, Touch.LateSeconds, Swell);
		}
	}

	// The strikes: a low pedalled open fifth every second bar, every bar through the climax
	// statements' third phrase, the octave left out under threat (it would sit a semitone from
	// the lowered second). Some statements strike late, on the second beat. Each strike rings
	// until its chord changes, and its pedal lifts just before.
	const bool bStrikeBar = StatementBar % 2 == 0 || (Plan.bFull && StatementBar >= 8 && StatementBar < 12);
	const int32 StrikeEighth = (Arrangement & 4u) != 0 && StatementBar % 4 == 2 ? 3 : 0;
	if (bStrikeBar && Eighth == StrikeEighth && !bHeavy)
	{
		const int32 Bars = StatementBar + 1 < AcLandscapeStatementBars && ChordAt(StatementBar + 1) == Chord ? 2 : 1;
		const float Ring = FMath::Max(0.5f, Bars * BarSeconds - StrikeEighth * EighthSeconds() - 0.5f);
		for (int32 Voice = 0; Voice < (bDarkMode ? 2 : 3); ++Voice)
		{
			const FHumanTouch Touch = GetHumanTouch(3 + Voice, 0.02f, 0.10f);
			AddVoice(ETimbre::OsirisPianoPedal, ObsidianStrikes[Chord][Voice],
				(Voice == 0 ? 0.034f : 0.027f) * Arc * Shaped(StrikeEighth, 0.0f) * Touch.Lift,
				Ring, -0.30f + 0.30f * Voice, true, ELayer::Ambient, Touch.LateSeconds + 0.02f * Voice);
		}
	}

	// The lament: the piano states it (bars 0-7) and the glass answers with all of it (bars
	// 8-15). In the interlude the glass states and the piano answers. Some statements split the
	// answer, the glass taking one phrase and the piano the other; in answer statements the glass,
	// when it has the final phrase, ends open on the A instead of closing on the D.
	const bool bAnswerHalf = StatementBar >= 8;
	const int32 ThemeStep = (StatementBar % 8) * 6 + Eighth;
	const bool bFirstPhrase = ThemeStep < 24;
	bool bGlass = Plan.bInterlude ? !bAnswerHalf : bAnswerHalf;
	if (bAnswerHalf && !Plan.bInterlude)
	{
		if ((Arrangement & 64u) != 0)
		{
			bGlass = bFirstPhrase;
		}
		else if ((Arrangement & 128u) != 0)
		{
			bGlass = !bFirstPhrase;
		}
	}
	for (const FAcLandscapeNote& Note : Themes[RegionTheme(Position.Piece)])
	{
		if (Note.Step != ThemeStep)
		{
			continue;
		}
		const bool bOpenEnding = Plan.bAnswer && bGlass && ThemeStep == 42;
		const int32 Tone = ObsidianDarkPitch(bOpenEnding ? 7 : Note.Semitones, bDarkMode);
		const float Seconds = Note.Eighths * EighthSeconds();
		// The lament leans into its high notes: the leading tone and the octave D.
		const float Level = Shaped(Eighth, Note.Semitones >= 11 ? 1.5f : 0.0f);
		if (bGlass)
		{
			const FHumanTouch Touch = GetHumanTouch(5, 0.015f, 0.10f);
			AddVoice(ETimbre::StruckGlass, Tone + GlassOctaves, (Plan.bInterlude ? 0.052f : 0.046f) * Level * Touch.Lift,
				Seconds, 0.25f, true, ELayer::Ambient, Touch.LateSeconds);
			break;
		}
		const FHumanTouch Touch = GetHumanTouch(6, 0.015f, 0.08f);
		AddVoice(ETimbre::OsirisPiano, Tone, (bAnswerHalf ? 0.052f : 0.056f) * Level * Touch.Lift, Seconds, -0.10f, true,
			ELayer::Ambient, Touch.LateSeconds);
		// In the climax statements the pedalled piano doubles the lament an octave below.
		if (Plan.bFull && !bAnswerHalf && !bHeavy)
		{
			const FHumanTouch Low = GetHumanTouch(7, 0.02f, 0.10f);
			AddVoice(ETimbre::OsirisPianoPedal, Tone - 12, 0.024f * Arc * Shaped(Eighth, 0.0f) * Low.Lift, Seconds, -0.25f, true,
				ELayer::Ambient, Low.LateSeconds + 0.01f);
		}
		break;
	}
}
