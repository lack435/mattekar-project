#include "AcMusicRenderer.h"
#include "AcMusicVenuePieces.h"

#include "Containers/ArrayView.h"
#include "Math/UnrealMathUtility.h"

// The Gharu'ndim meeting hall (Music card 86): two pieces taking turns, a court sama'i in D Kurd
// and a mehter march in D Nahawand, statelier than the tavern's coffee house and dancers. Written
// against the default root (D3) like every score. A venue answers no danger, so the hall never
// darkens.

static constexpr float GharundimHallClosingFade[4] = {0.85f, 0.72f, 0.62f, 0.55f};

// ---- The sama'i --------------------------------------------------------------------------------

// Each eight-bar statement on eighths of 10/8: the hane (bars 0-3), then the teslim, the refrain
// (bars 4-7).
static constexpr FAcLandscapeNote GharundimSamaiHane[] =
{
	{0, 19, 3}, {3, 20, 2}, {5, 19, 1}, {6, 17, 2}, {8, 15, 2},
	{10, 17, 3}, {13, 15, 2}, {15, 13, 2}, {17, 12, 3},
	{20, 15, 3}, {23, 17, 2}, {25, 19, 3}, {28, 22, 2},
	{30, 20, 3}, {33, 19, 2}, {35, 17, 2}, {37, 19, 3}
};
static constexpr FAcLandscapeNote GharundimSamaiTeslim[] =
{
	{0, 24, 3}, {3, 22, 2}, {5, 20, 2}, {7, 19, 3},
	{10, 20, 3}, {13, 19, 2}, {15, 17, 3}, {18, 15, 2},
	{20, 17, 3}, {23, 19, 2}, {25, 20, 2}, {27, 17, 3},
	{30, 13, 3}, {33, 15, 2}, {35, 13, 2}, {37, 12, 3}
};
// The oud's root a bar: D D C D | B-flat G C D. Its fifth falls below the root, except over G.
static constexpr int32 GharundimSamaiRoots[8] = {0, 0, -2, 0, -4, -7, -2, 0};
static constexpr float GharundimSamaiUnitDb[10] = {0.0f, -3.5f, -3.0f, -1.5f, -3.5f, -1.0f, -1.5f, -2.0f, -3.5f, -4.0f};
static constexpr float GharundimSamaiPhraseDb[4] = {0.0f, -1.5f, -0.5f, -2.0f};
// Sama'i thaqil: the frame drum's dums (1, 6, 7) and the darbuka's teks (4, 8).
static constexpr float GharundimSamaiDum[10] = {1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.75f, 0.7f, 0.0f, 0.0f, 0.0f};
static constexpr float GharundimSamaiTek[10] = {0.0f, 0.0f, 0.0f, 0.8f, 0.0f, 0.0f, 0.0f, 0.7f, 0.0f, 0.0f};
static constexpr float GharundimSamaiRiq[10] = {0.8f, 0.0f, 0.0f, 0.5f, 0.0f, 0.6f, 0.0f, 0.5f, 0.0f, 0.0f};

// Nine statements. bAnswer gives the hane to the harp (the qanun) and the teslim to the violin
// alone; bInterlude leaves the harp alone with the tune; bFull has violin and harp play both parts
// together; bDescant has the harp lead the teslim with the violin holding its long notes beneath.
static const FAcLandscapeStatement& GetGharundimSamaiStatement(int32 Statement)
{
	static constexpr FAcLandscapeStatement Plan[9] =
	{
		{false, false, false, false, 0.88f},
		{true, false, false, false, 0.92f},
		{false, false, false, true, 0.95f},
		{false, true, false, false, 0.80f},
		{false, false, true, false, 0.95f},
		{true, false, false, true, 0.95f},
		{false, false, false, false, 0.92f},
		{false, false, true, true, 1.00f},
		{false, false, false, false, 0.90f}
	};
	return Plan[FMath::Clamp(Statement, 0, 8)];
}

// ---- The mehter --------------------------------------------------------------------------------

// Each ten-bar statement on eighths: the A part (bars 0-3), then the B part (bars 4-9), which
// climbs home to the high D.
static constexpr FAcLandscapeNote GharundimMehterPartA[] =
{
	{0, 12, 2}, {2, 14, 2}, {4, 15, 2}, {6, 17, 2},
	{8, 19, 4}, {12, 17, 2}, {14, 15, 2},
	{16, 14, 2}, {18, 15, 2}, {20, 17, 2}, {22, 19, 1}, {23, 20, 1},
	{24, 19, 4}, {28, 19, 2}, {30, 17, 2}
};
static constexpr FAcLandscapeNote GharundimMehterPartB[] =
{
	{0, 24, 2}, {2, 23, 2}, {4, 24, 2}, {6, 20, 2},
	{8, 19, 4}, {12, 20, 2}, {14, 19, 2},
	{16, 17, 2}, {18, 15, 2}, {20, 14, 2}, {22, 15, 2},
	{24, 14, 2}, {26, 11, 2}, {28, 12, 4},
	{32, 12, 2}, {34, 15, 2}, {36, 19, 2}, {38, 24, 2},
	{40, 24, 6}
};
static constexpr float GharundimMehterUnitDb[8] = {0.0f, -3.0f, -2.0f, -1.5f, -0.8f, -3.0f, -1.5f, -3.5f};
static constexpr float GharundimMehterPhraseDb[4] = {0.0f, -1.5f, -0.5f, -2.0f};
// The duyek: the davul's strokes on 1 and 3, the frame drum's teks between.
static constexpr float GharundimMehterDavul[8] = {1.0f, 0.0f, 0.0f, 0.0f, 0.85f, 0.0f, 0.0f, 0.0f};
static constexpr float GharundimMehterTek[8] = {0.0f, 0.45f, 0.0f, 0.5f, 0.0f, 0.0f, 0.5f, 0.0f};

// Seven statements. bAnswer gives the A part to the horn alone; bInterlude leaves the horn alone
// over the davul; bFull has a trombone join two octaves below; bDescant strikes the cymbal every bar.
static const FAcLandscapeStatement& GetGharundimMehterStatement(int32 Statement)
{
	static constexpr FAcLandscapeStatement Plan[7] =
	{
		{false, false, false, false, 0.90f},
		{true, false, false, false, 0.92f},
		{false, true, false, false, 0.82f},
		{false, false, true, false, 0.97f},
		{true, false, false, true, 0.95f},
		{false, false, true, true, 1.00f},
		{false, false, false, false, 0.90f}
	};
	return Plan[FMath::Clamp(Statement, 0, 6)];
}

void FAcMusicRenderer::AddGharundimHallScore(uint64 Bar, int32 Unit)
{
	if (GetForcedVenuePiece() == 0)
	{
		AddGharundimSamai(Bar, Unit);
	}
	else
	{
		AddGharundimMehter(Bar, Unit);
	}
}

void FAcMusicRenderer::AddGharundimSamai(uint64 Bar, int32 Unit)
{
	// Original "The Vizier's Court", a sama'i in 10/8: the plain violin plays the hane in D Kurd
	// over the oud on the dums and a pizzicato bass; a concert harp, the qanun, joins the teslim,
	// re-picking its long notes. The frame drum's dums, the darbuka's teks, a light tambourine and a
	// finger cymbal every second bar. An eighth of 0.24 s.
	const FAcVenuePiece& Piece = AcGharundimSamaiPiece;
	const FAcLandscapePosition Position = GetAcVenuePosition(Bar, Piece);
	if (Position.bResting)
	{
		return;
	}
	const int32 StatementBar = Position.StatementBar;
	const FAcLandscapeStatement& Plan = GetGharundimSamaiStatement(Position.Statement);
	const bool bTeslim = StatementBar >= 4;
	const float Closing = Position.bClosing && StatementBar >= 4 ? GharundimHallClosingFade[StatementBar - 4] : 1.0f;
	const auto Level = [&](int32 AtUnit, float AccentDb)
	{
		return FMath::Pow(10.0f, (GetAcVenueLevelDb(GharundimSamaiUnitDb, GharundimSamaiPhraseDb, AtUnit, StatementBar,
			Piece.StatementBars) + AccentDb) / 20.0f) * Plan.Energy * Closing * 1.27f;
	};
	constexpr float DrumSend = 2.5f;

	// Who plays: the violin the hane, violin and harp the teslim; the harp leads the hane in the
	// answers (the violin alone answering the teslim) and the teslim in the descants (the violin
	// holding beneath); both throughout in the fuller statements; the harp alone in the interlude.
	const bool bViolin = !Plan.bInterlude && (bTeslim ? true : !Plan.bAnswer || Plan.bFull);
	const bool bViolinHolds = bTeslim && Plan.bDescant && !Plan.bFull;
	const bool bHarp = Plan.bInterlude || Plan.bFull || (bTeslim ? !Plan.bAnswer : Plan.bAnswer);
	const bool bHarpLeads = Plan.bInterlude || Plan.bFull || (bTeslim ? Plan.bDescant : Plan.bAnswer);
	const int32 TuneStep = (StatementBar % 4) * 10 + Unit;
	for (const FAcLandscapeNote& Note : bTeslim ? TConstArrayView<FAcLandscapeNote>(GharundimSamaiTeslim)
		: TConstArrayView<FAcLandscapeNote>(GharundimSamaiHane))
	{
		if (Note.Step != TuneStep)
		{
			continue;
		}
		const float Accent = Note.Semitones >= 22 ? 1.5f : 0.0f;
		if (bViolin && (!bViolinHolds || Note.Eighths >= 3))
		{
			const float Weight = bViolinHolds ? 0.5f : bHarpLeads ? 0.85f : 1.0f;
			const FHumanTouch Touch = GetHumanTouch(1, 0.010f, 0.08f);
			AddVoice(ETimbre::Violin, Note.Semitones, 0.090f * Weight * Level(Unit, Accent) * Touch.Lift,
				FMath::Min(Note.Eighths * EighthSeconds() * 0.85f, 0.7f), 0.25f, true, ELayer::Ambient, Touch.LateSeconds, 0.03f);
		}
		if (bHarp)
		{
			// The qanun sustains a long note by re-picking it every eighth, the repeats softer.
			const float Weight = bHarpLeads ? 1.0f : 0.55f;
			const int32 Picks = Note.Eighths >= 2 ? Note.Eighths : 1;
			for (int32 Pick = 0; Pick < Picks; ++Pick)
			{
				const FHumanTouch Touch = GetHumanTouch(2 + Pick, 0.006f, 0.10f);
				AddVoice(ETimbre::ConcertHarp, Note.Semitones, 0.075f * Weight * (Pick == 0 ? 1.0f : 0.55f) * Level(Unit, Accent)
					* Touch.Lift, 1.2f * EighthSeconds(), -0.25f, true, ELayer::Ambient, Pick * EighthSeconds() + Touch.LateSeconds);
			}
		}
		break;
	}

	// The oud on the dums: the root on 1 and 6, its fifth on 7 (below the root, but above G).
	const int32 Root = GharundimSamaiRoots[StatementBar];
	if (Unit == 0 || Unit == 5 || Unit == 6)
	{
		const int32 Tone = Unit == 6 ? (Root == -7 ? 0 : Root - 5) : Root;
		const float Weight = Unit == 0 ? 1.0f : Unit == 5 ? 0.7f : 0.55f;
		const FHumanTouch Touch = GetHumanTouch(10, 0.008f, 0.10f);
		AddVoice(ETimbre::Oud, Tone, 0.050f * Weight * Level(Unit, 0.0f) * Touch.Lift, 2.0f * EighthSeconds(), -0.30f, true,
			ELayer::Ambient, Touch.LateSeconds);
	}
	if (Unit == 0 || Unit == 5)
	{
		const FHumanTouch Touch = GetHumanTouch(11, 0.008f, 0.08f);
		AddVoice(ETimbre::ContrabassPizzicato, Root >= -2 ? Root - 12 : Root, 0.026f * (Unit == 0 ? 1.0f : 0.7f) * Level(Unit, 0.0f)
			* Touch.Lift, 3.0f * EighthSeconds(), 0.05f, true, ELayer::Ambient, Touch.LateSeconds);
	}

	// The usul: frame-drum dums, darbuka teks, the tambourine as the riq, a finger cymbal every
	// second bar.
	if (GharundimSamaiDum[Unit] > 0.0f)
	{
		const FHumanTouch Touch = GetHumanTouch(12, 0.006f, 0.10f);
		AddVoice(ETimbre::FrameDrumSmall, 0, 0.034f * GharundimSamaiDum[Unit] * Level(Unit, 0.0f) * Touch.Lift, 0.5f, 0.0f, false,
			ELayer::Ambient, Touch.LateSeconds, 0.0f, FAcMusicPitchWobble{}, DrumSend);
	}
	if (GharundimSamaiTek[Unit] > 0.0f)
	{
		const FHumanTouch Touch = GetHumanTouch(13, 0.006f, 0.10f);
		AddVoice(ETimbre::Darbuka, 0, 0.026f * GharundimSamaiTek[Unit] * Level(Unit, 0.0f) * Touch.Lift, 0.3f, 0.20f, false,
			ELayer::Ambient, Touch.LateSeconds, 0.0f, FAcMusicPitchWobble{}, DrumSend);
	}
	if (GharundimSamaiRiq[Unit] > 0.0f && !Plan.bInterlude)
	{
		const FHumanTouch Touch = GetHumanTouch(14, 0.004f, 0.15f);
		AddVoice(ETimbre::Tambourine, 0, 0.010f * GharundimSamaiRiq[Unit] * Level(Unit, 0.0f) * Touch.Lift, 0.25f, -0.35f, false,
			ELayer::Ambient, Touch.LateSeconds, 0.0f, FAcMusicPitchWobble{}, DrumSend);
	}
	if (Unit == 0 && StatementBar % 2 == 1)
	{
		AddVoice(ETimbre::FingerCymbal, 0, 0.010f * Level(0, 0.0f), 1.2f, 0.45f, false, ELayer::Ambient, 0.0f, 0.0f,
			FAcMusicPitchWobble{}, DrumSend);
	}
}

void FAcMusicRenderer::AddGharundimMehter(uint64 Bar, int32 Unit)
{
	// Original "The Sultan's Gate", a mehter march in D Nahawand: a tongued oboe (the zurna) and a
	// horn (the boru) an octave below in unison, no chords, as the mehter band plays; the davul
	// and a frame drum on the duyek, the kos (timpani) opening each phrase and the zil (a clash
	// cymbal) every second bar. 4/4 at quarter = 92 on eighths (the listener asked for it a sixth
	// quicker than the clip's 80).
	const FAcVenuePiece& Piece = AcGharundimMehterPiece;
	const FAcLandscapePosition Position = GetAcVenuePosition(Bar, Piece);
	if (Position.bResting)
	{
		return;
	}
	const int32 StatementBar = Position.StatementBar;
	const FAcLandscapeStatement& Plan = GetGharundimMehterStatement(Position.Statement);
	const bool bPartB = StatementBar >= 4;
	const float Closing = Position.bClosing && StatementBar >= 6 ? GharundimHallClosingFade[StatementBar - 6] : 1.0f;
	const auto Level = [&](int32 AtUnit, float AccentDb)
	{
		return FMath::Pow(10.0f, (GetAcVenueLevelDb(GharundimMehterUnitDb, GharundimMehterPhraseDb, AtUnit, StatementBar,
			Piece.StatementBars) + AccentDb) / 20.0f) * Plan.Energy * Closing * 0.94f;
	};
	constexpr float DrumSend = 2.0f;
	// Tongued: every note ends early, a phrase's last held a little longer.
	const auto Tongued = [this](int32 Eighths)
	{
		return FMath::Min(Eighths * EighthSeconds() * 0.6f, Eighths >= 6 ? 0.72f : 0.36f);
	};

	// Who plays: oboe and horn in unison; the horn alone states A in the answers and plays
	// throughout the interlude; a trombone joins two octaves below in the fuller statements.
	const bool bOboe = !Plan.bInterlude && (bPartB || !Plan.bAnswer);
	const int32 TuneStep = bPartB ? (StatementBar - 4) * 8 + Unit : StatementBar * 8 + Unit;
	for (const FAcLandscapeNote& Note : bPartB ? TConstArrayView<FAcLandscapeNote>(GharundimMehterPartB)
		: TConstArrayView<FAcLandscapeNote>(GharundimMehterPartA))
	{
		if (Note.Step != TuneStep)
		{
			continue;
		}
		const float Accent = Note.Semitones >= 23 ? 1.5f : 0.0f;
		if (bOboe)
		{
			const FHumanTouch Touch = GetHumanTouch(1, 0.008f, 0.08f);
			AddVoice(ETimbre::Oboe, Note.Semitones, 0.070f * Level(Unit, Accent) * Touch.Lift, Tongued(Note.Eighths), 0.15f, true,
				ELayer::Ambient, Touch.LateSeconds);
		}
		{
			const FHumanTouch Touch = GetHumanTouch(2, 0.010f, 0.08f);
			AddVoice(ETimbre::Horn, Note.Semitones - 12, 0.060f * (bOboe ? 0.7f : 1.0f) * Level(Unit, Accent) * Touch.Lift,
				Tongued(Note.Eighths), -0.25f, true, ELayer::Ambient, Touch.LateSeconds);
		}
		if (Plan.bFull)
		{
			const FHumanTouch Touch = GetHumanTouch(3, 0.010f, 0.08f);
			AddVoice(ETimbre::Trombone, Note.Semitones - 24, 0.040f * Level(Unit, 0.0f) * Touch.Lift, Tongued(Note.Eighths), -0.10f,
				true, ELayer::Ambient, Touch.LateSeconds);
		}
		break;
	}

	// The davul on 1 and 3 and the frame drum's teks between (the interlude keeps only the davul);
	// the kos opens each phrase; the zil every second bar (every bar in the descants).
	if (GharundimMehterDavul[Unit] > 0.0f)
	{
		const FHumanTouch Touch = GetHumanTouch(4, 0.006f, 0.08f);
		AddVoice(ETimbre::GiantHandDrum, 0, 0.160f * GharundimMehterDavul[Unit] * Level(Unit, 0.0f) * Touch.Lift, 0.8f, 0.0f, false,
			ELayer::Ambient, Touch.LateSeconds, 0.0f, FAcMusicPitchWobble{}, DrumSend);
	}
	if (Plan.bInterlude)
	{
		return;
	}
	if (GharundimMehterTek[Unit] > 0.0f)
	{
		const FHumanTouch Touch = GetHumanTouch(5, 0.006f, 0.12f);
		AddVoice(ETimbre::FrameDrumSmall, 0, 0.085f * GharundimMehterTek[Unit] * Level(Unit, 0.0f) * Touch.Lift, 0.4f, 0.20f, false,
			ELayer::Ambient, Touch.LateSeconds, 0.0f, FAcMusicPitchWobble{}, DrumSend);
	}
	if (Unit == 0 && (StatementBar == 0 || StatementBar == 4 || StatementBar == 8))
	{
		AddVoice(ETimbre::Timpani, 0, 0.150f * Level(0, 0.0f), 1.6f, 0.0f, false, ELayer::Ambient, 0.0f, 0.0f,
			FAcMusicPitchWobble{}, DrumSend);
	}
	if (Unit == 0 && (StatementBar % 2 == 1 || Plan.bDescant))
	{
		AddVoice(ETimbre::ClashCymbal, 0, 0.016f * Level(0, 0.0f), 1.5f, -0.30f, false, ELayer::Ambient, 0.0f, 0.0f,
			FAcMusicPitchWobble{}, DrumSend);
	}
}
