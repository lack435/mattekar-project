#include "AcMusicRenderer.h"

void FAcMusicRenderer::AddShoScore(uint64 Bar, int32 Eighth)
{
	// Original sketch, "Sho courtyard". Recorded Vietnamese dan tranh provides
	// its own identity; this is a fantasy town theme, not a traditional piece.
	// Degrees share the player's five-note palette. Let the plucks ring through
	// the next note instead of cutting each one into a short detached gesture.
	struct FNote
	{
		int32 Step;
		int32 Degree;
		int32 Eighths;
	};
	static constexpr FNote Notes[] =
	{
		{0, 5, 6}, {6, 6, 4}, {10, 8, 5}, {15, 7, 6}, {21, 5, 7},
		{28, 6, 5}, {33, 7, 4}, {37, 9, 6}, {43, 8, 7},
		{50, 7, 4}, {54, 6, 4}, {58, 5, 6}, {65, 3, 6},
		{73, 6, 5}, {78, 7, 4}, {82, 6, 4}, {87, 5, 7}
	};
	const int32 CycleBar = static_cast<int32>(Bar % 24);
	const int32 Step = CycleBar * 6 + Eighth;
	if (CycleBar < 16)
	{
		for (const FNote& Note : Notes)
		{
			if (Note.Step == Step)
			{
				AddVoice(ETimbre::Pluck, DegreeSemitones(Note.Degree),
					CycleBar >= 12 ? 0.064f : 0.078f, Note.Eighths * 0.25f + 0.65f, -0.16f, true);
				break;
			}
		}
		if (CycleBar % 4 == 0 && Eighth == 0)
		{
			AddVoice(ETimbre::Pluck, CycleBar == 8 ? 7 : 0, 0.038f, 3.2f, 0.25f);
		}
		// A single ascending pickup in the answer, rather than constant ornament.
		if (Step == 36)
		{
			AddVoice(ETimbre::Pluck, DegreeSemitones(8), 0.028f, 0.7f, -0.16f, true);
		}
	}
	const float Activity = ScoreParameters.TownActivity * (1.0f - 0.75f * ScoreParameters.Danger);
	if (Activity < 0.001f || CycleBar >= 22)
	{
		return;
	}
	// A lower answering part, woodblock footsteps and a restrained frame drum.
	// These continue into the main theme's rest, then take a two-bar breath.
	static constexpr int32 Replies[4][2] = {{0, 3}, {1, 2}, {3, 1}, {2, 0}};
	if (Eighth == 2 || Eighth == 5)
	{
		// The melody is the town's identity; the answering part rotates its figures each cycle.
		AddVoice(ETimbre::Pluck, DegreeSemitones(Replies[(CycleBar + static_cast<int32>(Bar / 24 % 4)) % 4][Eighth == 2 ? 0 : 1]),
			0.036f * Activity, 1.05f, 0.35f, true);
	}
	if (Eighth == 1 || Eighth == 4)
	{
		AddVoice(ETimbre::Wood, 0, (Eighth == 1 ? 0.018f : 0.011f) * Activity, 0.18f, -0.35f);
	}
	if (Eighth == 0 || (Eighth == 3 && CycleBar % 2 == 1))
	{
		AddVoice(ETimbre::Drum, 0, (Eighth == 0 ? 0.019f : 0.011f) * Activity, 0.45f, 0.1f);
	}
}
