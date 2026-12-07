#include "AcMusicRenderer.h"
#include "AcMusicLandscapePiece.h"

#include "Containers/ArrayView.h"

// D Dorian, the key of the approved "MacNiall's Freehold" clip (no root offset). Danger turns it
// Phrygian on the bar line like the other Dorian landscapes (AcLandscapeDarkPitch).

// The theme's bass under each of its eight bars: D D G C D G A D.
static constexpr int32 VesayenBass[8] = {0, 0, 5, -2, 0, 5, -5, 0};
// Dorian's scale, for the tuned tom's chord over each bass.
static constexpr int32 VesayenDorian[7] = {0, 2, 3, 5, 7, 9, 10};

static constexpr float VesayenArc[AcLandscapeStatementBars] =
{
	0.82f, 0.86f, 0.90f, 0.92f, 0.95f, 0.97f, 0.98f, 0.96f,
	0.94f, 0.96f, 1.00f, 1.00f, 0.97f, 0.93f, 0.88f, 0.84f
};
static constexpr float VesayenClosingFade[4] = {0.85f, 0.72f, 0.62f, 0.55f};

// The fiddle's jigs over eight bars of six eighths, at D4: each piece plays one of three (Music
// card 83), the approved one or an alternate.
static constexpr FAcLandscapeNote VesayenTheme[] =
{
	{0, 12, 2}, {2, 12, 1}, {3, 15, 2}, {5, 12, 1}, {6, 19, 3}, {9, 17, 2}, {11, 15, 1}, {12, 14, 2}, {14, 10, 1},
	{15, 14, 2}, {17, 17, 1}, {18, 19, 3}, {21, 15, 3}, {24, 12, 2}, {26, 12, 1}, {27, 15, 2}, {29, 19, 1},
	{30, 24, 3}, {33, 22, 2}, {35, 19, 1}, {36, 17, 2}, {38, 15, 1}, {39, 14, 2}, {41, 10, 1}, {42, 12, 6}
};
// "Capstan": a shanty from the fifth, up to the octave, down in jig pairs.
static constexpr FAcLandscapeNote VesayenCapstan[] =
{
	{0, 19, 2}, {2, 19, 1}, {3, 15, 2}, {5, 19, 1}, {6, 24, 3}, {9, 22, 2}, {11, 19, 1}, {12, 21, 2}, {14, 19, 1},
	{15, 17, 2}, {17, 15, 1}, {18, 14, 3}, {21, 10, 3}, {24, 12, 2}, {26, 15, 1}, {27, 19, 2}, {29, 21, 1}, {30, 19, 3},
	{33, 17, 2}, {35, 15, 1}, {36, 14, 2}, {38, 15, 1}, {39, 14, 2}, {41, 10, 1}, {42, 12, 6}
};
// "Rum and rope": a scale run up the jig, down to the low fifth, and home.
static constexpr FAcLandscapeNote VesayenRumAndRope[] =
{
	{0, 12, 2}, {2, 14, 1}, {3, 15, 2}, {5, 17, 1}, {6, 19, 3}, {9, 19, 2}, {11, 21, 1}, {12, 19, 2}, {14, 17, 1},
	{15, 15, 2}, {17, 14, 1}, {18, 12, 3}, {21, 7, 3}, {24, 12, 2}, {26, 12, 1}, {27, 15, 2}, {29, 19, 1}, {30, 21, 3},
	{33, 19, 2}, {35, 15, 1}, {36, 17, 2}, {38, 14, 1}, {39, 15, 2}, {41, 14, 1}, {42, 12, 6}
};
static const TArrayView<const FAcLandscapeNote> VesayenThemes[AcRegionThemes] =
{
	MakeArrayView(VesayenTheme), MakeArrayView(VesayenCapstan), MakeArrayView(VesayenRumAndRope)
};

// Grace statements snap a grace into each long note.
static bool IsVesayenGraced(const FAcLandscapeNote& Note, bool bGraces)
{
	return bGraces && Note.Eighths >= 3;
}

int32 GetAcVesayenFiddleNotes(int32 Theme, int32 ThemeStep, bool bGraces, bool bInterlude, FAcVesayenFiddleNote (&OutNotes)[2])
{
	// Graces are crisp: the interlude, played smoothly, has none.
	bGraces = bGraces && !bInterlude;
	const TArrayView<const FAcLandscapeNote> Jig = VesayenThemes[FMath::Clamp(Theme, 0, AcRegionThemes - 1)];
	int32 Count = 0;
	for (int32 Index = 0; Index < Jig.Num(); ++Index)
	{
		const FAcLandscapeNote& Note = Jig[Index];
		if (Note.Step == ThemeStep)
		{
			// The note keeps its step; one leading into a grace ends where the grace begins.
			const FAcLandscapeNote* const Next = Index + 1 < Jig.Num() ? &Jig[Index + 1] : nullptr;
			float Length = Note.Eighths * (bInterlude ? 1.0f : 0.85f);
			if (Next && Next->Step == Note.Step + Note.Eighths && IsVesayenGraced(*Next, bGraces))
			{
				Length = FMath::Min(Length, Note.Eighths - 0.5f);
			}
			OutNotes[Count++] = FAcVesayenFiddleNote{Note.Semitones, 0.0f, Length, false};
		}
		else if (Note.Step == ThemeStep + 1 && IsVesayenGraced(Note, bGraces))
		{
			// The grace from the scale step above sounds in the second half of the eighth before.
			const int32 PitchClass = Note.Semitones % 12;
			OutNotes[Count++] = FAcVesayenFiddleNote{Note.Semitones + (PitchClass == 2 || PitchClass == 9 ? 1 : 2), 0.5f, 0.5f, true};
		}
	}
	return Count;
}

void FAcMusicRenderer::AddVesayenScore(uint64 Bar, int32 Eighth)
{
	// Original "MacNiall's Freehold", the Vesayen Isles: a fiddle plays a shanty jig, the same
	// tune twice, over a solo contrabass tremolo creaking on the tonic like a hull and a bowed
	// contrabass on the bass; a bass drum falls on every bar and a low mallet tom stamps the
	// shanty's two beats. The variety is the clip's own material: grace-note snaps into the long
	// notes, a dotted stamp, a tom pickup into the next phrase, and an interlude where the drums
	// rest and the fiddle plays smoothly.
	// The shanty's stamp: the two beats, or in some statements a dotted stamp.
	static constexpr float Stamp[6] = {1.0f, 0.0f, 0.0f, 0.55f, 0.0f, 0.0f};
	static constexpr float DottedStamp[6] = {1.0f, 0.0f, 0.4f, 0.55f, 0.0f, 0.0f};

	const FAcLandscapePosition Position = GetAcLandscapePosition(Bar);
	if (Position.bResting)
	{
		return;
	}
	const int32 StatementBar = Position.StatementBar;
	const FAcLandscapeStatement& Plan = GetAcLandscapeStatement(Position, Variation(Position.Piece));
	const uint32 Arrangement = Variation(Position.Piece * AcLandscapeStatements + Position.Statement);
	const auto BassAt = [](int32 AtBar) { return VesayenBass[AtBar % 8]; };
	const float Arc = VesayenArc[StatementBar] * Plan.Energy
		* (Position.bClosing && StatementBar >= 12 ? VesayenClosingFade[StatementBar - 12] : 1.0f);
	const float BarSeconds = EighthsPerBar * EighthSeconds();
	const bool bHeavy = IsAcMusicHeavyCreatureNear(ScoreParameters);
	// The fiddle and the drums follow the shaped dynamics (the 1 loudest and the bar sliding
	// down, two-bar phrases opening strong, the answer building); the held bed keeps its arc. The
	// make-up keeps the score at its approved level.
	constexpr float ShapedMakeup = 1.21f;
	const auto Shaped = [&](int32 AtEighth, float AccentDb)
	{
		return ShapedMakeup * GetAcShapedLevel(StatementBar, AtEighth, AccentDb);
	};

	if (Eighth == 0 && !bHeavy)
	{
		// The creak: the tremolo holds the tonic, re-bowed every four bars.
		if (StatementBar % 4 == 0)
		{
			const FHumanTouch Touch = GetHumanTouch(1, 0.03f, 0.08f);
			AddVoice(ETimbre::ContrabassTremolo, -12, 0.034f * Arc * Touch.Lift, 4.0f * BarSeconds - 0.3f, -0.25f, true,
				ELayer::Ambient, Touch.LateSeconds, Position.PieceBar == 0 ? 1.0f : 0.4f);
		}
		// The bowed bass on the bass line, re-bowed where it moves and at least every four bars.
		if (StatementBar % 4 == 0 || BassAt(StatementBar) != BassAt(StatementBar - 1))
		{
			int32 Bars = 1;
			while (StatementBar + Bars < AcLandscapeStatementBars && Bars < 4 && (StatementBar + Bars) % 4 != 0
				&& BassAt(StatementBar + Bars) == BassAt(StatementBar))
			{
				++Bars;
			}
			const int32 Tone = -12 + BassAt(StatementBar);
			const FHumanTouch Touch = GetHumanTouch(2, 0.03f, 0.08f);
			AddVoice(ScoreParameters.RootMidi + Tone < 35 ? ETimbre::ContrabassLow : ETimbre::Contrabass, Tone,
				0.029f * Arc * Touch.Lift, Bars * BarSeconds - 0.3f, 0.20f, true, ELayer::Ambient, Touch.LateSeconds,
				Position.PieceBar == 0 ? 1.6f : 0.5f);
		}
	}

	// The drums: the bass drum on every bar and the tom's stamp, resting in the interlude; some
	// statements stamp dotted, and the fuller ones add a tom pickup into each phrase.
	if (!Plan.bInterlude)
	{
		if (Eighth == 0 && !bHeavy)
		{
			const FHumanTouch Touch = GetHumanTouch(3, 0.008f, 0.12f);
			AddVoice(ETimbre::BassDrumLarge, 0, 0.030f * Arc * Shaped(0, 0.0f) * Touch.Lift, 0.9f, -0.05f, false, ELayer::Ambient,
				Touch.LateSeconds);
		}
		const bool bPickup = Plan.bFull && StatementBar % 4 == 3 && Eighth >= 4;
		const float Weight = bPickup ? 0.35f + 0.15f * (Eighth - 4) : ((Arrangement & 4u) != 0 ? DottedStamp : Stamp)[Eighth];
		if (Weight > 0.0f)
		{
			const FHumanTouch Touch = GetHumanTouch(4, 0.010f, 0.15f);
			int32 Triad[3]{};
			GetAcLandscapeTriad(VesayenDorian, BassAt(StatementBar), Triad);
			for (int32& Tone : Triad)
			{
				Tone = AcLandscapeDarkPitch(Tone, bDarkMode);
			}
			AddVoice(ETimbre::TomMalletTuned, GetAcMusicTunedDrumTone(ScoreParameters.RootMidi, Triad, AcMusicTunedTomMidi),
				0.026f * Weight * Arc * Shaped(Eighth, 0.0f) * Touch.Lift, 0.6f, 0.20f, false, ELayer::Ambient,
				Touch.LateSeconds);
		}
	}

	// The fiddle: the jig twice through (bars 0-7 and 8-15), crisp and short; in the interlude
	// smooth. Some statements snap a grace note into the long notes from the note above.
	const int32 ThemeStep = (StatementBar % 8) * 6 + Eighth;
	FAcVesayenFiddleNote Notes[2]{};
	const int32 NoteCount = GetAcVesayenFiddleNotes(RegionTheme(Position.Piece), ThemeStep, (Arrangement & 64u) != 0,
		Plan.bInterlude, Notes);
	for (int32 Index = 0; Index < NoteCount; ++Index)
	{
		const FAcVesayenFiddleNote& Note = Notes[Index];
		const FHumanTouch Touch = GetHumanTouch(Note.bGrace ? 6 : 5, 0.012f, 0.10f);
		const float Gain = Note.bGrace ? 0.050f : (Plan.bInterlude ? 0.084f : 0.077f);
		// The jig leans into its top notes (the high D and above); a grace stays light, even one
		// snapping down into the high D from above it, so the note it leads into keeps the weight.
		const float Accent = !Note.bGrace && Note.Semitones >= 24 ? 1.0f : 0.0f;
		AddVoice(ETimbre::ViolinForte, AcLandscapeDarkPitch(Note.Semitones, bDarkMode), Gain * Shaped(Eighth, Accent) * Touch.Lift,
			Note.LengthEighths * EighthSeconds(), 0.10f, true, ELayer::Ambient,
			Note.DelayEighths * EighthSeconds() + Touch.LateSeconds, Note.bGrace ? 0.0f : (Plan.bInterlude ? 0.05f : 0.02f));
	}
}
