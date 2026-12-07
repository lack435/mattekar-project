#include "AcMusicRenderer.h"

static int32 AluvianPitch(int32 Semitones, bool bDark)
{
	const int32 PitchClass = (Semitones % 12 + 12) % 12;
	return Semitones - (bDark && (PitchClass == 2 || PitchClass == 9) ? 1 : 0);
}

void FAcMusicRenderer::AddAluvianScore(uint64 Bar, int32 Eighth)
{
	// Original "Holtburg market": four walking quarter notes at 96 BPM.
	// Dorian fiddle suspensions sit over open fifths instead of major cadences.
	// Town activity supplies motion; unease is present even without danger.
	struct FNote
	{
		int32 Step;
		int32 Semitones;
		int32 Eighths;
	};
	static constexpr FNote Notes[] =
	{
		{0,12,6}, {6,14,2}, {8,15,5}, {13,14,3},
		{16,19,3}, {19,17,3}, {22,14,3}, {25,12,4}, {29,10,2},
		{32,14,6}, {38,15,2}, {40,12,5}, {45,7,3},
		{48,10,3}, {51,12,3}, {54,14,2}, {56,17,5}, {61,14,2},
		{64,19,5}, {69,22,3}, {72,21,4}, {76,19,3},
		{80,17,4}, {84,15,3}, {88,14,7}
	};
	const int32 CycleBar = static_cast<int32>(Bar % 16);
	const int32 Step = CycleBar * 8 + Eighth;
	for (const FNote& Note : Notes)
	{
		if (Note.Step == Step)
		{
			AddVoice(ETimbre::Violin, AluvianPitch(Note.Semitones, bDarkMode),
				CycleBar >= 10 ? 0.059f : 0.073f, Note.Eighths * 0.3125f + 0.12f, -0.18f, true);
			break;
		}
	}
	const float Activity = ScoreParameters.TownActivity * (1.0f - 0.7f * ScoreParameters.Danger);
	static constexpr int32 BassRoots[8] = {-12, -12, -12, -12, -14, -14, -12, -12};
	if (CycleBar < 12 && CycleBar % 4 == 0 && Eighth == 0)
	{
		AddVoice(ETimbre::Bowed, BassRoots[CycleBar % 8], 0.013f, 4.3f, -0.05f);
	}
	if (CycleBar < 12 && Eighth == 0)
	{
		AddVoice(ETimbre::PizzicatoCello, BassRoots[CycleBar % 8], 0.030f, 0.8f, 0.20f);
	}
	if (Activity < 0.001f || CycleBar >= 15)
	{
		return;
	}
	// The melody is the town's identity; only the accompaniment varies between cycles.
	// Odd cycles walk the bass up to the octave on the last beat instead of the fifth.
	const bool bAnswerCycle = IsAnswerCycle(Bar, 16);
	if (Eighth % 2 == 0 && (CycleBar >= 12 || Eighth != 0))
	{
		const int32 Bass = BassRoots[CycleBar % 8] + (Eighth == 6 && bAnswerCycle ? 12 : Eighth == 2 || Eighth == 6 ? 7 : 0);
		AddVoice(ETimbre::PizzicatoCello, Bass, 0.023f * Activity, 0.65f, 0.2f);
	}
	static constexpr int32 Fills[3][2] = {{17, 14}, {19, 17}, {14, 12}};
	if ((CycleBar == 5 || CycleBar == 9) && (Eighth == 5 || Eighth == 7))
	{
		const int32 (&Fill)[2] = Fills[Variation(Bar / 16) % 3];
		AddVoice(ETimbre::Flute, AluvianPitch(Fill[Eighth == 5 ? 0 : 1], bDarkMode), 0.030f * Activity,
			Eighth == 5 ? 0.745f : 0.8f, 0.3f, true);
	}
	if (Eighth == 2 || Eighth == 6)
	{
		AddVoice(ETimbre::Wood, 0, 0.012f * Activity, 0.18f, -0.35f);
	}
	if (Eighth == 0 && CycleBar % 2 == 0)
	{
		AddVoice(ETimbre::Drum, 0, 0.009f * Activity, 0.4f, 0.0f);
	}
}
