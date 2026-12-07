#include "AcMusicRenderer.h"
#include "AcMusicLandscapePiece.h"

#include "Containers/ArrayView.h"

// Stone below's still track, "Sunken hall" (Music card 105): the generic dungeon at its quietest,
// 3/4 at quarter = 56 in D Phrygian. A trombone and the bigcat cello (Stone below's own voice)
// share the call theme as a duet: one states the call's first half low and slow, the other answers
// with its second half, then the first takes up the head while the other holds the fifth above and
// turns down to the D with it. Deep struck grand-piano octaves ring every two bars over the
// cello-section drone; no drums. Ported from the listener-approved clip (card105_alternates.py).

namespace
{
	enum class ESunkenHallVoice : uint8 { Trombone, Cello, Piano };

	// Who states the call (and then the head) and who answers (and then holds above it).
	struct FAcSunkenHallStatement
	{
		ESunkenHallVoice Call;
		ESunkenHallVoice Answer;
		bool bDuet;
		float Energy;
	};
}

// Two-bar chords, never a third: the piano's deep octave and the drone's root and fifth, from D3.
enum : int32 { SunkenHallD, SunkenHallEb, SunkenHallC, SunkenHallGm };
static constexpr int32 SunkenHallPiano[4][2] = {{-24, -12}, {-23, -11}, {-26, -14}, {-19, -7}};
static constexpr int32 SunkenHallDrone[4][2] = {{-12, -5}, {1, 8}, {-14, -7}, {-7, 0}};
static constexpr int32 SunkenHallHarmony[7] = {SunkenHallD, SunkenHallEb, SunkenHallD, SunkenHallC, SunkenHallGm, SunkenHallD,
	SunkenHallD};

// The call (from bar 1), its answer (from bar 5) and the duet's head and held line (from bar 9),
// in eighths from each section's start, at the trombone's octave (D3).
static constexpr int32 SunkenHallCallStep = 6;
static constexpr int32 SunkenHallAnswerStep = 30;
static constexpr int32 SunkenHallDuetStep = 54;
static constexpr FAcLandscapeNote SunkenHallCall[] = {{0, 0, 4}, {4, 1, 2}, {6, 3, 6}, {12, 7, 4}, {16, 3, 2}, {18, 1, 6}};
static constexpr FAcLandscapeNote SunkenHallAnswer[] = {{0, 10, 4}, {4, 7, 2}, {6, 8, 3}, {9, 7, 3}, {12, 3, 4}, {16, 1, 2}, {18, 0, 6}};
static constexpr FAcLandscapeNote SunkenHallHead[] = {{0, 0, 4}, {4, 1, 2}, {6, 3, 4}, {10, 1, 2}, {12, 0, 10}};
static constexpr FAcLandscapeNote SunkenHallHold[] = {{0, 7, 8}, {8, 3, 4}, {12, 1, 4}, {16, 0, 4}};

// Four statements: the trombone calls and the cello answers; the cello calls and the trombone
// answers; an interlude where the piano murmurs the call an octave down and the cello answers
// alone; and the closing, as the opening.
static constexpr FAcSunkenHallStatement SunkenHallPlan[] =
{
	{ESunkenHallVoice::Trombone, ESunkenHallVoice::Cello, true, 0.92f},
	{ESunkenHallVoice::Cello, ESunkenHallVoice::Trombone, true, 1.00f},
	{ESunkenHallVoice::Piano, ESunkenHallVoice::Cello, false, 0.82f},
	{ESunkenHallVoice::Trombone, ESunkenHallVoice::Cello, true, 0.92f}
};
static_assert(UE_ARRAY_COUNT(SunkenHallPlan) == AcStoneSunkenHallTrack.Statements);

// The approved clip's dynamics: in dB at each eighth of the bar and each bar of four.
static constexpr float SunkenHallBarDb[6] = {0.0f, -2.0f, -1.0f, -2.5f, -1.5f, -3.0f};
static constexpr float SunkenHallPhraseDb[4] = {0.0f, -1.5f, -0.5f, -2.0f};
static constexpr float SunkenHallClosingFade[4] = {0.85f, 0.72f, 0.60f, 0.50f};

void FAcMusicRenderer::AddStoneSunkenHall(uint64 Bar, int32 Eighth)
{
	const FAcLandscapePosition Position = GetAcLandscapeTrackPosition(Bar, AcStoneSunkenHallTrack);
	if (Position.bResting)
	{
		return;
	}
	const FAcSunkenHallStatement& Plan = SunkenHallPlan[Position.Statement];
	const int32 StatementBar = Position.StatementBar;
	const int32 Step = StatementBar * 6 + Eighth;
	const float Fade = Position.bClosing && StatementBar >= 10 ? SunkenHallClosingFade[StatementBar - 10] : 1.0f;
	const float Level = Plan.Energy * Fade
		* FMath::Pow(10.0f, (SunkenHallBarDb[Eighth] + SunkenHallPhraseDb[StatementBar % 4]) / 20.0f);
	const float BarSeconds = EighthsPerBar * EighthSeconds();
	const bool bHeavy = IsAcMusicHeavyCreatureNear(ScoreParameters);

	// A section of the tune on one voice: the trombone at D3, the cello an octave up, the piano an
	// octave down. Attacks swell in as the clip's did; the notes ring their full length.
	const auto Play = [&](TConstArrayView<FAcLandscapeNote> Notes, int32 From, ESunkenHallVoice Voice, float Gain, float Pan)
	{
		for (const FAcLandscapeNote& Note : Notes)
		{
			if (From + Note.Step != Step)
			{
				continue;
			}
			const FHumanTouch Touch = GetHumanTouch(Voice == ESunkenHallVoice::Trombone ? 5 : 6, 0.015f, 0.05f);
			const ETimbre Timbre = Voice == ESunkenHallVoice::Trombone ? ETimbre::Trombone
				: Voice == ESunkenHallVoice::Cello ? ETimbre::BigCatCello : ETimbre::GrandPiano;
			const int32 Octave = Voice == ESunkenHallVoice::Cello ? 12 : Voice == ESunkenHallVoice::Piano ? -12 : 0;
			const float Swell = Voice == ESunkenHallVoice::Piano ? 0.0f : Voice == ESunkenHallVoice::Trombone ? 0.09f : 0.07f;
			AddVoice(Timbre, Note.Semitones + Octave, Gain * Level * Touch.Lift,
				Note.Eighths * EighthSeconds() + (Voice == ESunkenHallVoice::Piano ? 1.5f : 0.1f), Pan, true, ELayer::Ambient,
				Touch.LateSeconds, Swell);
			return;
		}
	};
	const auto Pan = [](ESunkenHallVoice Voice) { return Voice == ESunkenHallVoice::Cello ? 0.2f : -0.2f; };
	// Each voice at the clip's level for its own section.
	const auto Gain = [](ESunkenHallVoice Voice)
	{
		return Voice == ESunkenHallVoice::Trombone ? 0.070f : Voice == ESunkenHallVoice::Cello ? 0.081f : 0.031f;
	};
	Play(MakeArrayView(SunkenHallCall), SunkenHallCallStep, Plan.Call, Gain(Plan.Call), Pan(Plan.Call));
	Play(MakeArrayView(SunkenHallAnswer), SunkenHallAnswerStep, Plan.Answer, Gain(Plan.Answer), Pan(Plan.Answer));
	if (Plan.bDuet)
	{
		Play(MakeArrayView(SunkenHallHead), SunkenHallDuetStep, Plan.Call, 0.75f * Gain(Plan.Call), Pan(Plan.Call));
		Play(MakeArrayView(SunkenHallHold), SunkenHallDuetStep, Plan.Answer, 0.60f * Gain(Plan.Answer), Pan(Plan.Answer) + 0.05f);
	}

	// Every two bars the piano strikes the chord root's deep octave and lets it ring, and the cello
	// section holds its root and fifth; both step aside while a heavy creature owns the low end.
	if (Eighth != 0 || StatementBar % 2 != 0 || bHeavy)
	{
		return;
	}
	const int32 Chord = SunkenHallHarmony[StatementBar / 2];
	const float Strike = Fade * FMath::Pow(10.0f, SunkenHallPhraseDb[StatementBar % 4] / 20.0f);
	for (int32 Voice = 0; Voice < 2; ++Voice)
	{
		const FHumanTouch Touch = GetHumanTouch(7 + Voice, 0.01f, 0.08f);
		AddVoice(ETimbre::GrandPiano, SunkenHallPiano[Chord][Voice], (Voice == 0 ? 0.044f : 0.031f) * Strike * Touch.Lift,
			2.0f * BarSeconds, -0.05f, true, ELayer::Ambient, 0.08f * Voice * EighthSeconds() + Touch.LateSeconds);
		const FHumanTouch Low = GetHumanTouch(9 + Voice, 0.02f, 0.06f);
		AddVoice(ETimbre::Bowed, SunkenHallDrone[Chord][Voice], (Voice == 0 ? 0.019f : 0.013f) * Fade * Low.Lift,
			2.0f * BarSeconds - 0.2f, Voice == 0 ? -0.15f : 0.25f, true, ELayer::Ambient, Low.LateSeconds,
			Voice == 0 ? 1.0f : 1.2f);
	}
}
