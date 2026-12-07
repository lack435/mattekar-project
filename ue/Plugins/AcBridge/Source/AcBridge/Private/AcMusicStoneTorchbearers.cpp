#include "AcMusicRenderer.h"
#include "AcMusicLandscapePiece.h"

#include "Containers/ArrayView.h"

// Stone below's busier track, "Torchbearers" (Music card 105): the generic dungeon walked by
// torchlight, 6/8 at dotted-quarter = 100 in D Phrygian, dark and a little jazzy. A tenor sax
// carries Stone below's call as an eight-bar sentence, the bigcat cello answers it, and the sax
// takes it up an octave over the cello's long tones. A contrabass pizzicato strides on the dotted
// quarters with a pickup into each phrase's end, over a soft hand drum and a low cello-section bed.
// Ported from the listener-approved clip (card105_alternates.py).

namespace
{
	// What one eight-bar part of a statement plays.
	enum class ETorchbearersPart : uint8 { SaxLow, Cello, SaxHigh, Rest };

	struct FAcTorchbearersStatement
	{
		ETorchbearersPart Parts[3];
		// Only the hand drum's 1, under a lighter statement.
		bool bLightDrum;
		float Energy;
	};
}

// The call as a sentence, in eighths from its part's start, at the sax's octave (D3).
static constexpr FAcLandscapeNote TorchbearersSentence[] =
{
	{0, 0, 2}, {2, 1, 1}, {3, 3, 3}, {6, 5, 2}, {8, 3, 1}, {9, 1, 3},
	{12, 7, 2}, {14, 3, 1}, {15, 1, 3}, {18, 0, 2}, {20, 1, 1}, {21, 0, 3},
	{24, 10, 2}, {26, 7, 1}, {27, 8, 3}, {30, 7, 2}, {32, 5, 1}, {33, 3, 3},
	{36, 1, 2}, {38, 3, 1}, {39, 1, 2}, {41, -2, 1}, {42, 0, 6}
};
// The cello's long tones under the sax's high sentence: the fifth, then the call's own turn.
static constexpr FAcLandscapeNote TorchbearersLongTones[] = {{0, 7, 12}, {12, 3, 12}, {24, 8, 12}, {36, 0, 12}};

// One chord a bar, never a third: the stride's root and fifth, from D3.
enum : int32 { TorchbearersD, TorchbearersEb, TorchbearersC, TorchbearersGm };
static constexpr int32 TorchbearersRoot[4] = {-12, -11, -14, -19};
static constexpr int32 TorchbearersFifth[4] = {-5, -4, -7, -12};
static constexpr int32 TorchbearersHarmony[8] = {TorchbearersD, TorchbearersD, TorchbearersEb, TorchbearersD, TorchbearersC,
	TorchbearersC, TorchbearersGm, TorchbearersD};

// Five statements, each two bars of stride and three eight-bar parts: the sax, the cello and the
// sax up high; the cello first; a lighter interlude with a bar-long breath; the fullest; and the
// closing, the sax low again as it fades.
static constexpr FAcTorchbearersStatement TorchbearersPlan[] =
{
	{{ETorchbearersPart::SaxLow, ETorchbearersPart::Cello, ETorchbearersPart::SaxHigh}, false, 0.92f},
	{{ETorchbearersPart::Cello, ETorchbearersPart::SaxLow, ETorchbearersPart::SaxHigh}, false, 0.96f},
	{{ETorchbearersPart::SaxLow, ETorchbearersPart::Rest, ETorchbearersPart::Cello}, true, 0.84f},
	{{ETorchbearersPart::SaxLow, ETorchbearersPart::Cello, ETorchbearersPart::SaxHigh}, false, 1.00f},
	{{ETorchbearersPart::SaxLow, ETorchbearersPart::Cello, ETorchbearersPart::SaxLow}, false, 0.92f}
};
static_assert(UE_ARRAY_COUNT(TorchbearersPlan) == AcStoneTorchbearersTrack.Statements);

static constexpr float TorchbearersBarDb[6] = {0.0f, -3.0f, -2.0f, -0.8f, -3.0f, -2.2f};
static constexpr float TorchbearersPhraseDb[4] = {0.0f, -1.5f, -0.5f, -2.0f};
static constexpr float TorchbearersClosingFade[4] = {0.85f, 0.72f, 0.60f, 0.50f};

void FAcMusicRenderer::AddStoneTorchbearers(uint64 Bar, int32 Eighth)
{
	const FAcLandscapePosition Position = GetAcLandscapeTrackPosition(Bar, AcStoneTorchbearersTrack);
	if (Position.bResting)
	{
		return;
	}
	const FAcTorchbearersStatement& Plan = TorchbearersPlan[Position.Statement];
	const int32 StatementBar = Position.StatementBar;
	const float Fade = Position.bClosing && StatementBar >= 22 ? TorchbearersClosingFade[StatementBar - 22] : 1.0f;
	const float Shape = FMath::Pow(10.0f, (TorchbearersBarDb[Eighth] + TorchbearersPhraseDb[StatementBar % 4]) / 20.0f);
	const float Level = Plan.Energy * Fade * Shape;
	const float BarSeconds = EighthsPerBar * EighthSeconds();

	// The tune: two bars of stride, then three eight-bar parts.
	if (StatementBar >= 2)
	{
		const int32 PartIndex = (StatementBar - 2) / 8;
		const int32 Step = ((StatementBar - 2) % 8) * 6 + Eighth;
		const ETorchbearersPart Part = Plan.Parts[PartIndex];
		const auto Play = [&](TConstArrayView<FAcLandscapeNote> Notes, ETimbre Timbre, int32 Octave, float Gain, float Legato,
			float Swell, float Pan, uint32 Salt)
		{
			for (const FAcLandscapeNote& Note : Notes)
			{
				if (Note.Step == Step)
				{
					const FHumanTouch Touch = GetHumanTouch(Salt, 0.012f, 0.05f);
					AddVoice(Timbre, Note.Semitones + Octave, Gain * Level * Touch.Lift, Note.Eighths * EighthSeconds() * Legato,
						Pan, true, ELayer::Ambient, Touch.LateSeconds, Swell);
					return;
				}
			}
		};
		switch (Part)
		{
		case ETorchbearersPart::SaxLow:
			Play(MakeArrayView(TorchbearersSentence), ETimbre::TenorSax, 0, 0.076f, 0.92f, 0.03f, -0.15f, 5);
			break;
		case ETorchbearersPart::Cello:
			Play(MakeArrayView(TorchbearersSentence), ETimbre::BigCatCello, 12, 0.076f, 0.95f, 0.04f, 0.2f, 6);
			break;
		case ETorchbearersPart::SaxHigh:
			Play(MakeArrayView(TorchbearersSentence), ETimbre::TenorSax, 12, 0.068f, 0.92f, 0.03f, -0.15f, 5);
			Play(MakeArrayView(TorchbearersLongTones), ETimbre::BigCatCello, 12, 0.038f, 1.0f, 0.5f, 0.3f, 6);
			break;
		default:
			break;
		}
	}

	// The stride: contrabass pizzicato on the dotted quarters, the root then the fifth, with the
	// next chord's step above as a pickup into each four-bar phrase's end. The closing's last bar
	// keeps only its root.
	const int32 HarmonyBar = StatementBar < 2 ? 0 : (StatementBar - 2) % 8;
	const int32 Chord = TorchbearersHarmony[HarmonyBar];
	const bool bLastBar = Position.bClosing && StatementBar == AcStoneTorchbearersTrack.StatementBars - 1;
	if (Eighth == 0 || (Eighth == 3 && !bLastBar))
	{
		const FHumanTouch Pluck = GetHumanTouch(3, 0.008f, 0.10f);
		AddVoice(ETimbre::ContrabassPizzicato, Eighth == 0 ? TorchbearersRoot[Chord] : TorchbearersFifth[Chord],
			0.036f * (Eighth == 0 ? 1.0f : 0.7f) * Level * Pluck.Lift, 2.0f * EighthSeconds(), 0.05f, true, ELayer::Ambient,
			Pluck.LateSeconds);
	}
	if (Eighth == 5 && StatementBar >= 2 && (StatementBar - 2) % 4 == 3 && StatementBar + 1 < AcStoneTorchbearersTrack.StatementBars)
	{
		const FHumanTouch Pluck = GetHumanTouch(4, 0.008f, 0.10f);
		AddVoice(ETimbre::ContrabassPizzicato, TorchbearersRoot[TorchbearersHarmony[(HarmonyBar + 1) % 8]] + 2,
			0.036f * 0.55f * Level * Pluck.Lift, EighthSeconds(), 0.05f, true, ELayer::Ambient, Pluck.LateSeconds);
	}

	// The low bed: the cello section's D (C under C and G minor) in two-bar holds, stepping aside
	// while a heavy creature owns the low end.
	if (Eighth == 0 && StatementBar % 2 == 0 && !IsAcMusicHeavyCreatureNear(ScoreParameters))
	{
		const bool bLow = Chord == TorchbearersC || Chord == TorchbearersGm;
		const FHumanTouch Low = GetHumanTouch(1, 0.02f, 0.06f);
		AddVoice(ETimbre::Bowed, bLow ? -14 : -12, 0.0325f * 0.45f * Plan.Energy * Fade * Low.Lift, 2.0f * BarSeconds - 0.2f,
			-0.3f, true, ELayer::Ambient, Low.LateSeconds, 1.0f);
	}

	// The soft hand drum on the 1 and the 4, a ghost on the 6; only the 1 in a lighter statement.
	if (StatementBar >= 2 && !bLastBar)
	{
		const float Weight = Eighth == 0 ? 1.0f : Plan.bLightDrum ? 0.0f : Eighth == 3 ? 0.65f : Eighth == 5 ? 0.3f : 0.0f;
		if (Weight > 0.0f)
		{
			const FHumanTouch Hit = GetHumanTouch(10, 0.008f, 0.12f);
			AddVoice(ETimbre::Drum, 0, 0.042f * Weight * Level * Hit.Lift, 0.6f, 0.0f, false, ELayer::Ambient, Hit.LateSeconds);
		}
	}
}
