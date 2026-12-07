#include "AcMusicRenderer.h"

static int32 GharundimPitch(int32 Semitones, bool bDark)
{
	// Danger lowers the second; the raised seventh stays as the settlement's color.
	const int32 PitchClass = (Semitones % 12 + 12) % 12;
	return Semitones - (bDark && PitchClass == 2 ? 1 : 0);
}

void FAcMusicRenderer::AddGharundimScore(uint64 Bar, int32 Eighth)
{
	// Original "Market of the dunes": quarter = 88 in 4/4, grouped 3+3+2. A breathy
	// concert-flute lead and plucked psaltery answers over low oud, in harmonic minor
	// on the tonic. It is a fantasy settlement theme, not a traditional maqam piece,
	// and stays apart from the desert terrain's Hijaz-colored oud score.
	struct FNote
	{
		int32 Step;
		int32 Semitones;
		int32 Eighths;
		bool bAnswer;
	};
	static constexpr FNote Notes[] =
	{
		{16, 12, 3, false}, {19, 15, 3, false}, {22, 14, 2, false},
		{24, 12, 2, false}, {26, 11, 1, false}, {27, 12, 5, false},
		{32, 19, 2, true}, {34, 17, 1, true}, {35, 15, 2, true}, {37, 14, 3, true},
		{40, 19, 3, false}, {43, 20, 3, false}, {46, 19, 2, false},
		{48, 17, 2, false}, {50, 15, 1, false}, {51, 14, 2, false}, {53, 15, 3, false},
		{56, 24, 2, true}, {58, 23, 1, true}, {59, 20, 2, true}, {61, 19, 3, true},
		{64, 24, 3, false}, {67, 26, 2, false}, {69, 27, 3, false},
		{72, 26, 2, false}, {74, 24, 1, false}, {75, 23, 2, false}, {77, 24, 3, false},
		{80, 20, 3, false}, {83, 19, 3, false}, {86, 17, 2, false}, {88, 15, 2, false},
		{90, 14, 2, false}, {92, 12, 1, false}, {93, 7, 3, false}
	};
	static constexpr float EighthSeconds = 60.0f / 176.0f;
	const int32 CycleBar = static_cast<int32>(Bar % 16);
	const int32 Step = CycleBar * 8 + Eighth;
	for (const FNote& Note : Notes)
	{
		if (Note.Step == Step)
		{
			const int32 Semitones = GharundimPitch(Note.Semitones, bDarkMode);
			if (Note.bAnswer)
			{
				AddVoice(ETimbre::Psaltery, Semitones, 0.056f, Note.Eighths * EighthSeconds + 0.9f, 0.3f, true);
			}
			else
			{
				// Overlap within a phrase so the breathy lead connects instead of tonguing each note.
				AddVoice(ETimbre::ConcertFlute, Semitones, CycleBar >= 10 ? 0.052f : 0.062f,
					Note.Eighths * EighthSeconds + 0.12f, -0.14f, true);
			}
			break;
		}
	}

	const float Activity = ScoreParameters.TownActivity * (1.0f - 0.75f * ScoreParameters.Danger);
	// Low oud roots: the tonic, then the sixth, fourth and fifth under the answers.
	static constexpr int32 BassRoots[12] = {-12, -12, -12, -12, -12, -4, -7, -5, -12, -5, -4, -12};
	const bool bAnswerCycle = IsAnswerCycle(Bar, 16);
	if (CycleBar < 12)
	{
		const int32 Root = BassRoots[CycleBar];
		if (Eighth == 0)
		{
			AddVoice(ETimbre::Pluck, Root, 0.040f, 1.6f, -0.3f);
		}
		else if (Eighth == 3 || Eighth == 6)
		{
			// The melody is the town's identity; the accompaniment varies. Odd cycles close
			// each bar on the fifth instead of the root.
			const float Gain = (Eighth == 3 ? 0.026f : 0.022f) * (0.4f + 0.6f * Activity);
			AddVoice(ETimbre::Pluck, Eighth == 3 || bAnswerCycle ? Root + 7 : Root, Gain, 1.0f, -0.3f);
		}
		// Outside town a few soft strokes keep the 3+3+2 grouping audible.
		if (Activity < 0.001f && Eighth == 0 && CycleBar % 4 == 2)
		{
			AddVoice(ETimbre::Drum, 0, 0.012f, 0.4f, 0.1f);
		}
	}
	// The town keeps its groove through three bars of the rest, then breathes for one.
	if (Activity < 0.001f || CycleBar >= 15)
	{
		return;
	}
	if (CycleBar >= 12 && (Eighth == 0 || Eighth == 3))
	{
		AddVoice(ETimbre::Pluck, Eighth == 0 ? -12 : -5, 0.024f * Activity, 1.0f, -0.3f);
	}
	if (Eighth == 0 || Eighth == 3)
	{
		AddVoice(ETimbre::Drum, 0, (Eighth == 0 ? 0.024f : 0.016f) * Activity, 0.4f, 0.1f);
	}
	if (Eighth == 6)
	{
		AddVoice(ETimbre::Tambourine, 0, 0.020f * Activity, 0.5f, 0.35f);
	}
	else if (CycleBar % 2 == static_cast<int32>(Variation(Bar / 16) & 1u) && (Eighth == 2 || Eighth == 5 || Eighth == 7))
	{
		AddVoice(ETimbre::Tambourine, 0, 0.008f * Activity, 0.4f, 0.4f);
	}
	if ((bAnswerCycle ? CycleBar == 4 || CycleBar == 12 : CycleBar == 0 || CycleBar == 8) && Eighth == 0)
	{
		AddVoice(ETimbre::FingerCymbal, 0, 0.012f * Activity, 2.5f, -0.45f);
	}
}
