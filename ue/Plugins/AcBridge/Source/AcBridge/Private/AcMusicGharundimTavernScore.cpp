#include "AcMusicRenderer.h"
#include "AcMusicVenuePieces.h"

#include "Containers/ArrayView.h"
#include "Math/UnrealMathUtility.h"

// The Gharu'ndim tavern (Music card 84): two pieces in D Hijaz (D E-flat F-sharp G A B-flat C),
// taking turns. Written against the default root (D3) like every score. A venue answers no
// danger, so the band plays full from the first bar and never darkens.

// Hijaz's scale, for the fiddle's grace notes (the scale step above a note).
static constexpr int32 HijazScale[7] = {0, 1, 4, 5, 7, 8, 10};

static int32 GetHijazStepAbove(int32 Semitones)
{
	const int32 PitchClass = (Semitones % 12 + 12) % 12;
	for (const int32 Step : HijazScale)
	{
		if (Step > PitchClass)
		{
			return Semitones + Step - PitchClass;
		}
	}
	return Semitones + 12 - PitchClass;
}

// The chord roots the oud and the bass play: D (Hijaz's own major-coloured tonic), G minor and
// C minor, as semitones from D3. The oud plays the fifth below the root where its recordings
// stop (G2 to C3), the fifth above under G.
static int32 GetOudFifth(int32 Root)
{
	return Root == -7 ? 0 : Root - 5;
}

static int32 GetGharundimBass(int32 Root)
{
	return Root == -7 ? -7 : Root - 12;
}

// ---- The coffee house --------------------------------------------------------------------------

// Each eight-bar statement: the A part (bars 0-3), then the B part (bars 4-7), which climbs to
// the high D. On sixteenths, four bars of sixteen.
static constexpr FAcLandscapeNote CoffeehousePartA[] =
{
	{0, 19, 4}, {4, 20, 2}, {6, 19, 2}, {8, 17, 2}, {10, 16, 2}, {12, 13, 2}, {14, 16, 2},
	{16, 12, 6}, {22, 13, 2}, {24, 16, 4}, {28, 17, 2}, {30, 16, 2},
	{32, 19, 4}, {36, 22, 2}, {38, 20, 2}, {40, 19, 2}, {42, 20, 2}, {44, 19, 2}, {46, 17, 2},
	{48, 16, 4}, {52, 13, 2}, {54, 16, 2}, {56, 12, 8}
};
static constexpr FAcLandscapeNote CoffeehousePartB[] =
{
	{0, 24, 6}, {6, 22, 2}, {8, 20, 2}, {10, 19, 2}, {12, 20, 4},
	{16, 19, 4}, {20, 17, 2}, {22, 19, 2}, {24, 16, 4}, {28, 13, 4},
	{32, 16, 2}, {34, 17, 2}, {36, 19, 4}, {40, 20, 2}, {42, 22, 2}, {44, 24, 4},
	{48, 22, 2}, {50, 20, 2}, {52, 19, 4}, {56, 13, 2}, {58, 12, 6}
};
// D D G D | D G C D, a root a bar.
static constexpr int32 CoffeehouseRoots[8] = {0, 0, -7, 0, 0, -7, -2, 0};
// The flute's held tones over the B part in the descant statements: A, B-flat, C, A.
static constexpr int32 CoffeehouseHeld[4] = {19, 20, 22, 19};
// The bar's shape on sixteenths: the 1 strongest, the third beat next, the off-sixteenths low.
static constexpr float CoffeehouseUnitDb[16] =
{
	0.0f, -3.0f, -2.5f, -3.0f, -1.5f, -3.0f, -2.0f, -3.0f, -0.5f, -3.0f, -2.0f, -3.0f, -1.5f, -3.0f, -2.5f, -3.5f
};
static constexpr float CoffeehousePhraseDb[4] = {0.0f, -1.5f, -0.5f, -2.0f};
// The maqsum on the darbuka (dum tek - tek dum - tek -), and its fill.
static constexpr float Maqsum[16] = {1.0f, 0.0f, 0.55f, 0.0f, 0.0f, 0.0f, 0.6f, 0.0f, 0.85f, 0.0f, 0.0f, 0.0f, 0.6f, 0.0f, 0.0f, 0.0f};
static constexpr float MaqsumFill[16] =
{
	1.0f, 0.0f, 0.5f, 0.0f, 0.55f, 0.0f, 0.6f, 0.0f, 0.8f, 0.0f, 0.5f, 0.45f, 0.6f, 0.5f, 0.65f, 0.75f
};

// Ten statements: who sings the A part and how full the band is. bAnswer gives the A part to
// the flute; bInterlude leaves the flute alone over the oud, the bass, the hand drum and the
// tambourine; bFull has the flute double the fiddle's A part and the darbuka fill every part;
// bDescant adds the flute's held tones over the B part.
static const FAcLandscapeStatement& GetCoffeehouseStatement(int32 Statement)
{
	static constexpr FAcLandscapeStatement Plan[10] =
	{
		{false, false, false, false, 0.88f},
		{true, false, false, false, 0.92f},
		{false, false, false, true, 0.92f},
		{false, true, false, false, 0.80f},
		{false, false, false, true, 0.95f},
		{true, false, false, false, 0.95f},
		{false, false, true, true, 1.00f},
		{true, false, true, false, 1.00f},
		{false, false, false, false, 0.92f},
		{true, false, false, false, 0.90f}
	};
	return Plan[FMath::Clamp(Statement, 0, 9)];
}

// ---- The dancers' hall -------------------------------------------------------------------------

// Each sixteen-bar statement: the A part (bars 0-3), the A part again with its other close
// (bars 4-7), the B part (bars 8-11) and the A part again (bars 12-15). On eighths, 2+2+2+3.
static constexpr FAcLandscapeNote KarsilamaPartA[] =
{
	{0, 12, 2}, {2, 13, 1}, {3, 16, 1}, {4, 17, 2}, {6, 16, 3},
	{9, 13, 2}, {11, 16, 1}, {12, 13, 1}, {13, 12, 2}, {15, 10, 3},
	{18, 7, 2}, {20, 12, 2}, {22, 13, 1}, {23, 16, 1}, {24, 17, 3},
	{27, 16, 2}, {29, 13, 1}, {30, 12, 1}, {31, 13, 2}, {33, 12, 3}
};
static constexpr FAcLandscapeNote KarsilamaPartAClose[] =
{
	{0, 12, 2}, {2, 13, 1}, {3, 16, 1}, {4, 17, 2}, {6, 16, 3},
	{9, 13, 2}, {11, 16, 1}, {12, 13, 1}, {13, 12, 2}, {15, 10, 3},
	{18, 7, 2}, {20, 12, 2}, {22, 13, 1}, {23, 16, 1}, {24, 17, 3},
	{27, 16, 1}, {28, 17, 1}, {29, 16, 1}, {30, 13, 1}, {31, 12, 5}
};
static constexpr FAcLandscapeNote KarsilamaPartB[] =
{
	{0, 17, 2}, {2, 17, 1}, {3, 16, 1}, {4, 17, 2}, {6, 16, 1}, {7, 13, 2},
	{9, 12, 2}, {11, 13, 2}, {13, 16, 2}, {15, 17, 3},
	{18, 17, 1}, {19, 16, 1}, {20, 13, 2}, {22, 12, 2}, {24, 10, 3},
	{27, 8, 2}, {29, 7, 2}, {31, 10, 2}, {33, 12, 3}
};
// D D C D, and G G C D under the B part.
static constexpr int32 KarsilamaRoots[16] = {0, 0, -2, 0, 0, 0, -2, 0, -7, -7, -2, 0, 0, 0, -2, 0};
static constexpr float KarsilamaUnitDb[9] = {0.0f, -3.5f, -1.5f, -3.5f, -1.0f, -3.5f, -0.5f, -3.0f, -3.5f};
static constexpr float KarsilamaPhraseDb[4] = {0.0f, -1.5f, -0.5f, -2.0f};
static constexpr float KarsilamaStrokes[9] = {1.0f, 0.0f, 0.5f, 0.0f, 0.85f, 0.0f, 0.6f, 0.5f, 0.55f};

// Seven statements. bAnswer gives the first A part to the fiddle, an octave up, before the saz
// answers; bInterlude leaves the saz over the oud and the hand drum alone; bFull has the fiddle
// double the saz an octave up through the B part and the last A part; bDescant claps every bar.
static const FAcLandscapeStatement& GetKarsilamaStatement(int32 Statement)
{
	static constexpr FAcLandscapeStatement Plan[7] =
	{
		{false, false, false, false, 0.88f},
		{true, false, false, true, 0.92f},
		{false, true, false, false, 0.80f},
		{false, false, false, true, 0.95f},
		{true, false, true, false, 1.00f},
		{false, false, true, true, 1.00f},
		{true, false, false, false, 0.90f}
	};
	return Plan[FMath::Clamp(Statement, 0, 6)];
}

static constexpr float VenueClosingFade[4] = {0.85f, 0.72f, 0.62f, 0.55f};

void FAcMusicRenderer::AddGharundimTavernScore(uint64 Bar, int32 Unit)
{
	if (GetForcedVenuePiece() == 0)
	{
		AddGharundimCoffeehouse(Bar, Unit);
	}
	else
	{
		AddGharundimKarsilama(Bar, Unit);
	}
}

void FAcMusicRenderer::AddGharundimCoffeehouse(uint64 Bar, int32 Unit)
{
	// Original "The Copper Pot", a Gharu'ndim coffee house: a fiddle (the forte violin) sings a
	// D Hijaz tune over the oud's low ostinato and a pizzicato bass, the darbuka on the maqsum
	// with a tambourine as the riq and a finger cymbal every second bar, the hand drum under the
	// beats. The concert flute, the Gharu'ndim towns' own lead, takes the A part in the answers
	// and holds long tones over the B part in the descants. 4/4 at quarter = 104 on sixteenths.
	const FAcVenuePiece& Piece = AcGharundimCoffeehousePiece;
	const FAcLandscapePosition Position = GetAcVenuePosition(Bar, Piece);
	if (Position.bResting)
	{
		return;
	}
	const int32 StatementBar = Position.StatementBar;
	const FAcLandscapeStatement& Plan = GetCoffeehouseStatement(Position.Statement);
	const uint32 Arrangement = Variation(static_cast<uint64>(VenueRound) * 64u + Position.Statement);
	const bool bPartB = StatementBar >= 4;
	const float Closing = Position.bClosing && StatementBar >= 4 ? VenueClosingFade[StatementBar - 4] : 1.0f;
	const auto Level = [&](int32 AtUnit, float AccentDb)
	{
		return FMath::Pow(10.0f, (GetAcVenueLevelDb(CoffeehouseUnitDb, CoffeehousePhraseDb, AtUnit, StatementBar, Piece.StatementBars)
			+ AccentDb) / 20.0f) * Plan.Energy * Closing * 0.73f;
	};
	constexpr float DrumSend = 3.0f;
	const int32 Root = CoffeehouseRoots[StatementBar];

	// The tune. The fiddle sings it (the flute takes the A part in the answers, both in the fuller
	// statements, the flute alone in the interlude), leaning into its top notes; some statements
	// grace the long notes from the scale step above.
	const int32 TuneStep = (StatementBar % 4) * 16 + Unit;
	const TArrayView<const FAcLandscapeNote> Part = bPartB ? TArrayView<const FAcLandscapeNote>(CoffeehousePartB)
		: TArrayView<const FAcLandscapeNote>(CoffeehousePartA);
	const bool bGraced = (Arrangement & 4u) != 0;
	for (const FAcLandscapeNote& Note : Part)
	{
		if (Note.Step != TuneStep)
		{
			continue;
		}
		// Answer statements leave the B part open on the A, until the closing.
		const bool bOpen = bPartB && Plan.bAnswer && !Position.bClosing && Note.Step == 58;
		const int32 Tone = bOpen ? 19 : Note.Semitones;
		const float Accent = Tone >= 22 ? 1.5f : 0.0f;
		const bool bFiddle = !Plan.bInterlude && (bPartB || !Plan.bAnswer || Plan.bFull);
		const bool bFlute = Plan.bInterlude || (!bPartB && (Plan.bAnswer || Plan.bFull));
		const float Together = bFiddle && bFlute ? 0.8f : 1.0f;
		const float Seconds = Note.Eighths * EighthSeconds();
		if (bFiddle)
		{
			const FHumanTouch Touch = GetHumanTouch(1, 0.010f, 0.08f);
			float Delay = Touch.LateSeconds;
			if (bGraced && Note.Eighths >= 4)
			{
				AddVoice(ETimbre::ViolinForte, GetHijazStepAbove(Tone), 0.08f * Together * Level(Unit, Accent) * Touch.Lift, 0.07f,
					-0.10f, true, ELayer::Ambient, Delay);
				Delay += 0.07f;
			}
			AddVoice(ETimbre::ViolinForte, Tone, 0.13f * Together * Level(Unit, Accent) * Touch.Lift, Seconds * 0.85f, -0.10f, true,
				ELayer::Ambient, Delay, 0.02f);
		}
		if (bFlute)
		{
			const FHumanTouch Touch = GetHumanTouch(2, 0.012f, 0.08f);
			AddVoice(ETimbre::ConcertFlute, Tone, 0.10f * Together * Level(Unit, Accent) * Touch.Lift, Seconds * 0.85f, 0.25f, true,
				ELayer::Ambient, Touch.LateSeconds);
		}
		break;
	}
	if (Plan.bDescant && bPartB && Unit == 0)
	{
		const FHumanTouch Touch = GetHumanTouch(3, 0.03f, 0.06f);
		AddVoice(ETimbre::ConcertFlute, CoffeehouseHeld[StatementBar - 4], 0.028f * Level(0, 0.0f) * Touch.Lift,
			16 * EighthSeconds() - 0.1f, 0.35f, true, ELayer::Ambient, 0.03f + Touch.LateSeconds, 0.12f);
	}

	// The oud's ostinato: the root on the bar and the off-beat before the third beat, the fifth on
	// the third beat, the root again on the fourth and a turn down a tone into the next bar.
	{
		const int32 OudTone = Unit == 0 || Unit == 6 || Unit == 12 ? Root : Unit == 8 ? GetOudFifth(Root) : Unit == 14 ? Root - 2 : 99;
		if (OudTone != 99)
		{
			static constexpr float OudWeight[16] = {1.0f, 0, 0, 0, 0, 0, 0.6f, 0, 0.75f, 0, 0, 0, 0.6f, 0, 0.45f, 0};
			const FHumanTouch Touch = GetHumanTouch(4, 0.008f, 0.10f);
			AddVoice(ETimbre::Oud, OudTone, 0.060f * OudWeight[Unit] * Level(Unit, 0.0f) * Touch.Lift, 2.0f * EighthSeconds(), -0.30f,
				true, ELayer::Ambient, Touch.LateSeconds);
		}
	}
	// The pizzicato bass on the first and third beats.
	if (Unit == 0 || Unit == 8)
	{
		const FHumanTouch Touch = GetHumanTouch(5, 0.008f, 0.08f);
		AddVoice(ETimbre::ContrabassPizzicato, GetGharundimBass(Root), 0.045f * (Unit == 0 ? 1.0f : 0.7f) * Level(Unit, 0.0f) * Touch.Lift,
			4.0f * EighthSeconds(), 0.05f, true, ELayer::Ambient, Touch.LateSeconds);
	}

	// The drums: the hand drum under the first and third beats, the darbuka's maqsum (a fill into
	// each part in the fuller statements, into the next statement in the others), the tambourine
	// on the eighths and a finger cymbal every second bar. The interlude keeps the hand drum and
	// the tambourine.
	if (Unit == 0 || Unit == 8)
	{
		const FHumanTouch Touch = GetHumanTouch(6, 0.008f, 0.08f);
		AddVoice(ETimbre::GiantHandDrum, 0, (Unit == 0 ? 0.060f : 0.048f) * Level(0, 0.0f) * Touch.Lift, 1.0f, 0.0f, false,
			ELayer::Ambient, Touch.LateSeconds, 0.0f, FAcMusicPitchWobble{}, DrumSend);
	}
	if (Unit % 2 == 0)
	{
		const FHumanTouch Touch = GetHumanTouch(7, 0.006f, 0.15f);
		AddVoice(ETimbre::Tambourine, 0, 0.014f * (Unit % 4 == 0 ? 0.9f : 0.6f) * Level(Unit, 0.0f) * Touch.Lift, 0.25f, -0.35f, false,
			ELayer::Ambient, Touch.LateSeconds, 0.0f, FAcMusicPitchWobble{}, DrumSend);
	}
	if (Plan.bInterlude)
	{
		return;
	}
	if (Unit == 0 && StatementBar % 2 == 1)
	{
		AddVoice(ETimbre::FingerCymbal, 0, 0.013f * Level(0, 0.0f), 1.2f, 0.45f, false, ELayer::Ambient, 0.0f, 0.0f,
			FAcMusicPitchWobble{}, DrumSend);
	}
	const bool bFill = StatementBar == 7 ? !Position.bClosing : StatementBar == 3 && (Plan.bFull || (Arrangement & 16u) != 0);
	const float Stroke = (bFill ? MaqsumFill : Maqsum)[Unit];
	if (Stroke > 0.0f)
	{
		const FHumanTouch Touch = GetHumanTouch(8, 0.006f, 0.10f);
		// The strokes take the beat's level, not the off-sixteenths': they are the groove.
		AddVoice(ETimbre::Darbuka, 0, 0.034f * Stroke * Level(Unit - Unit % 4, 0.0f) * Touch.Lift, 0.35f, 0.20f, false,
			ELayer::Ambient, Touch.LateSeconds, 0.0f, FAcMusicPitchWobble{}, DrumSend);
	}
}

void FAcMusicRenderer::AddGharundimKarsilama(uint64 Bar, int32 Unit)
{
	// Original "Sand Wheel", a Gharu'ndim dancers' hall: a saz-like plucked lead (the
	// strumstick, sustaining its long notes by re-picking) plays a D Hijaz karsilama in 9/8
	// (2+2+2+3) over the oud on the beats, a pizzicato bass, the hand drum, the darbuka's
	// karsilama pattern with a tambourine, and a clap on the long beat. The fiddle answers the
	// first A part in some statements and doubles the lead an octave up in the fuller ones.
	const FAcVenuePiece& Piece = AcGharundimKarsilamaPiece;
	const FAcLandscapePosition Position = GetAcVenuePosition(Bar, Piece);
	if (Position.bResting)
	{
		return;
	}
	const int32 StatementBar = Position.StatementBar;
	const FAcLandscapeStatement& Plan = GetKarsilamaStatement(Position.Statement);
	const uint32 Arrangement = Variation(static_cast<uint64>(VenueRound) * 64u + Position.Statement);
	const float Closing = Position.bClosing && StatementBar >= 12 ? VenueClosingFade[StatementBar - 12] : 1.0f;
	const auto Level = [&](int32 AtUnit, float AccentDb)
	{
		return FMath::Pow(10.0f, (GetAcVenueLevelDb(KarsilamaUnitDb, KarsilamaPhraseDb, AtUnit, StatementBar, Piece.StatementBars)
			+ AccentDb) / 20.0f) * Plan.Energy * Closing * 0.77f;
	};
	constexpr float DrumSend = 3.0f;
	const int32 Root = KarsilamaRoots[StatementBar];
	const int32 Section = StatementBar / 4;

	// The tune: A, A with its other close, B, A with its other close.
	const int32 TuneStep = (StatementBar % 4) * 9 + Unit;
	const TArrayView<const FAcLandscapeNote> Part = Section == 0 ? TArrayView<const FAcLandscapeNote>(KarsilamaPartA)
		: Section == 2 ? TArrayView<const FAcLandscapeNote>(KarsilamaPartB) : TArrayView<const FAcLandscapeNote>(KarsilamaPartAClose);
	for (const FAcLandscapeNote& Note : Part)
	{
		if (Note.Step != TuneStep)
		{
			continue;
		}
		const float Accent = Note.Semitones >= 17 ? 1.5f : 0.0f;
		const bool bFiddleLeads = Plan.bAnswer && Section == 0;
		const bool bFiddleDoubles = Plan.bFull && Section >= 2;
		if (!bFiddleLeads)
		{
			// The saz sustains a long note by re-picking it every unit, the repeats lighter.
			const int32 Picks = Note.Eighths >= 2 ? Note.Eighths : 1;
			for (int32 Pick = 0; Pick < Picks; ++Pick)
			{
				const FHumanTouch Touch = GetHumanTouch(10 + Pick, 0.008f, 0.10f);
				AddVoice(ETimbre::Strumstick, Note.Semitones, 0.075f * (Pick == 0 ? 1.0f : 0.55f) * Level(Unit, Accent) * Touch.Lift,
					1.3f * EighthSeconds(), 0.15f, true, ELayer::Ambient, Pick * EighthSeconds() + Touch.LateSeconds);
			}
		}
		if (bFiddleLeads || bFiddleDoubles)
		{
			// The fiddle bows detached: every note ends early, with room before the next.
			const FHumanTouch Touch = GetHumanTouch(2, 0.010f, 0.08f);
			AddVoice(ETimbre::ViolinForte, Note.Semitones + 12, (bFiddleLeads ? 0.11f : 0.065f) * Level(Unit, Accent) * Touch.Lift,
				FMath::Min(Note.Eighths * EighthSeconds() * 0.65f, 0.4f), -0.20f, true, ELayer::Ambient, Touch.LateSeconds, 0.02f);
		}
		break;
	}

	// The oud on the 2+2+2+3: the root on the beats, the fifth on the off ones.
	static constexpr float OudWeight[9] = {1.0f, 0.0f, 0.55f, 0.0f, 0.8f, 0.0f, 0.7f, 0.0f, 0.45f};
	if (OudWeight[Unit] > 0.0f)
	{
		const int32 OudTone = Unit == 2 || Unit == 6 ? GetOudFifth(Root) : Root;
		const FHumanTouch Touch = GetHumanTouch(4, 0.008f, 0.10f);
		AddVoice(ETimbre::Oud, OudTone, 0.060f * OudWeight[Unit] * Level(Unit, 0.0f) * Touch.Lift, 1.5f * EighthSeconds(), -0.30f, true,
			ELayer::Ambient, Touch.LateSeconds);
	}
	if (Unit == 0 || Unit == 6)
	{
		const FHumanTouch Touch = GetHumanTouch(5, 0.008f, 0.08f);
		AddVoice(ETimbre::ContrabassPizzicato, GetGharundimBass(Root), 0.045f * (Unit == 0 ? 1.0f : 0.8f) * Level(Unit, 0.0f) * Touch.Lift,
			3.0f * EighthSeconds(), 0.05f, true, ELayer::Ambient, Touch.LateSeconds);
	}

	// The drums: the hand drum on the first and third beats; the darbuka's karsilama pattern,
	// rising into a doubled fill at the end of each part; the tambourine on the beats; the clap
	// on the long beat every second bar (every bar in the descants). The interlude keeps the hand
	// drum.
	if (Unit == 0 || Unit == 4)
	{
		const FHumanTouch Touch = GetHumanTouch(6, 0.008f, 0.08f);
		AddVoice(ETimbre::GiantHandDrum, 0, (Unit == 0 ? 0.060f : 0.042f) * Level(0, 0.0f) * Touch.Lift, 1.0f, 0.0f, false,
			ELayer::Ambient, Touch.LateSeconds, 0.0f, FAcMusicPitchWobble{}, DrumSend);
	}
	if (Plan.bInterlude)
	{
		return;
	}
	if (Unit == 0 || Unit == 2 || Unit == 4 || Unit == 6)
	{
		const FHumanTouch Touch = GetHumanTouch(7, 0.006f, 0.15f);
		AddVoice(ETimbre::Tambourine, 0, 0.016f * (Unit == 0 ? 0.9f : Unit == 2 ? 0.5f : 0.7f) * Level(Unit, 0.0f) * Touch.Lift, 0.25f,
			-0.35f, false, ELayer::Ambient, Touch.LateSeconds, 0.0f, FAcMusicPitchWobble{}, DrumSend);
	}
	if (Unit == 6 && (Plan.bDescant || StatementBar % 2 == 1))
	{
		const FHumanTouch Touch = GetHumanTouch(9, 0.006f, 0.10f);
		AddVoice(ETimbre::Claves, 0, 0.012f * Level(6, 0.0f) * Touch.Lift, 0.2f, 0.40f, false, ELayer::Ambient, Touch.LateSeconds,
			0.0f, FAcMusicPitchWobble{}, DrumSend);
	}
	const bool bFill = StatementBar % 4 == 3 && (StatementBar != 15 || !Position.bClosing)
		&& (StatementBar == 15 || Plan.bFull || ((Arrangement >> StatementBar) & 1u) != 0);
	const float Stroke = bFill ? 0.45f + 0.06f * Unit : KarsilamaStrokes[Unit];
	if (Stroke > 0.0f)
	{
		const FHumanTouch Touch = GetHumanTouch(8, 0.006f, 0.10f);
		const float Gain = 0.034f * Stroke * Level(0, 0.0f) * Touch.Lift;
		AddVoice(ETimbre::Darbuka, 0, Gain, 0.35f, 0.20f, false, ELayer::Ambient, Touch.LateSeconds, 0.0f, FAcMusicPitchWobble{},
			DrumSend);
		if (bFill && Unit >= 7)
		{
			AddVoice(ETimbre::Darbuka, 0, Gain * 1.05f, 0.30f, 0.20f, false, ELayer::Ambient,
				Touch.LateSeconds + 0.5f * EighthSeconds(), 0.0f, FAcMusicPitchWobble{}, DrumSend);
		}
	}
}
