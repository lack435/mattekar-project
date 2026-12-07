#include "AcMusicRenderer.h"
#include "AcMusicLandscapePiece.h"

#include "Containers/ArrayView.h"

// The Gharu'ndim towns' livelier track, "Spice Road" (Music card 109): an ayoub in 2/4 at quarter =
// 132, stepping sixteenths, in D harmonic minor. The concert flute and the psaltery state the A
// part in unison; the psaltery leads the B part, re-picking its long notes, with the flute an
// octave below. An oud on the dum; the town brings the darbuka's ayoub (a fill closing each
// phrase), the giant hand drum, a tambourine and a finger cymbal. Ported from the
// listener-approved clip (card109_tracks.py), whose bars held two of these.

namespace
{
	struct FAcSpiceRoadStatement
	{
		// The other voice doubles the lead (the psaltery in A, the flute in B).
		bool bDoubled;
		// A lighter statement: no tambourine, no fills.
		bool bLight;
		float Energy;
	};
}

// The A and B parts, in sixteenths from their part's start, from D3.
static constexpr FAcLandscapeNote SpiceRoadPartA[] =
{
	{0, 24, 2}, {2, 26, 2}, {4, 27, 4}, {8, 26, 2}, {10, 24, 2}, {12, 23, 4}, {16, 24, 2}, {18, 27, 2}, {20, 31, 4},
	{24, 29, 2}, {26, 27, 2}, {28, 26, 4}, {32, 27, 2}, {34, 29, 2}, {36, 31, 4}, {40, 32, 2}, {42, 31, 2}, {44, 29, 4},
	{48, 27, 2}, {50, 26, 2}, {52, 24, 6}, {58, 23, 2}, {60, 24, 4}, {64, 31, 2}, {66, 32, 2}, {68, 31, 4}, {72, 29, 2},
	{74, 27, 2}, {76, 29, 4}, {80, 31, 4}, {84, 32, 2}, {86, 31, 2}, {88, 29, 4}, {92, 27, 4}, {96, 26, 2}, {98, 27, 2},
	{100, 29, 2}, {102, 27, 2}, {104, 26, 4}, {108, 24, 2}, {110, 23, 2}, {112, 24, 8}
};
static constexpr FAcLandscapeNote SpiceRoadPartB[] =
{
	{0, 36, 4}, {4, 35, 2}, {6, 32, 2}, {8, 31, 8}, {16, 32, 2}, {18, 31, 2}, {20, 29, 2}, {22, 31, 2}, {24, 32, 4},
	{28, 31, 4}, {32, 29, 4}, {36, 27, 2}, {38, 29, 2}, {40, 31, 8}, {48, 29, 2}, {50, 27, 2}, {52, 26, 2}, {54, 27, 2},
	{56, 26, 4}, {60, 23, 4}, {64, 24, 2}, {66, 27, 2}, {68, 31, 2}, {70, 36, 2}, {72, 35, 4}, {76, 32, 4}, {80, 31, 2},
	{82, 32, 2}, {84, 35, 2}, {86, 36, 2}, {88, 36, 8}, {96, 35, 2}, {98, 32, 2}, {100, 31, 2}, {102, 29, 2}, {104, 27, 4},
	{108, 26, 4}, {112, 24, 8}
};

// The oud's roots, a pair of bars each: the A part D D G A D G A D, the B part D G G A D B-flat A D.
static constexpr int32 SpiceRoadRoots[2][8] = {{0, 0, -7, -5, 0, -7, -5, 0}, {0, -7, -7, -5, 0, -4, -5, 0}};

// Six statements: the unison opening and answer, a lighter one with each voice alone, the
// fullest two and the closing.
static constexpr FAcSpiceRoadStatement SpiceRoadPlan[] =
{
	{true, false, 0.9f},
	{true, false, 0.95f},
	{false, true, 0.82f},
	{true, false, 1.00f},
	{true, false, 1.00f},
	{true, false, 0.9f}
};
static_assert(UE_ARRAY_COUNT(SpiceRoadPlan) == AcGharundimSpiceRoadTrack.Statements);

// The level of each sixteenth of a bar and of each bar of a four-bar phrase, in dB.
static constexpr float SpiceRoadUnitDb[8] = {0.0f, -3.0f, -2.0f, -2.5f, -0.5f, -3.0f, -1.5f, -3.0f};
static constexpr float SpiceRoadPhraseDb[4] = {0.0f, -1.0f, -0.5f, -1.5f};
static constexpr float SpiceRoadClosingFade[8] = {0.92f, 0.86f, 0.8f, 0.74f, 0.68f, 0.62f, 0.56f, 0.5f};

void FAcMusicRenderer::AddGharundimSpiceRoad(uint64 Bar, int32 Unit)
{
	const FAcLandscapePosition Position = GetAcLandscapeTrackPosition(Bar, AcGharundimSpiceRoadTrack);
	if (Position.bResting)
	{
		return;
	}
	const FAcSpiceRoadStatement& Plan = SpiceRoadPlan[Position.Statement];
	const int32 StatementBar = Position.StatementBar;
	const float Fade = Position.bClosing && StatementBar >= 24 ? SpiceRoadClosingFade[StatementBar - 24] : 1.0f;
	const float Shape = FMath::Pow(10.0f, (SpiceRoadUnitDb[Unit] + SpiceRoadPhraseDb[(StatementBar / 2) % 4]) / 20.0f);
	const float Level = Plan.Energy * Fade * Shape;
	const bool bPartB = StatementBar >= 16;
	const int32 PartBar = StatementBar % 16;
	const int32 Step = PartBar * 8 + Unit;

	const auto Play = [&](TConstArrayView<FAcLandscapeNote> Notes, ETimbre Timbre, int32 Octave, float Gain, float Pan,
		int32 RepickUnits, uint32 Salt)
	{
		for (const FAcLandscapeNote& Note : Notes)
		{
			if (Note.Step == Step)
			{
				const int32 Pitch = GetAcTownDarkPitch(EAcMusicRegion::Gharundim, Note.Semitones, bDarkMode) + Octave;
				const FHumanTouch Touch = GetHumanTouch(Salt, 0.008f, 0.06f);
				const float Accent = Note.Semitones >= 31 ? 1.19f : 1.0f;
				if (RepickUnits > 0 && Note.Eighths >= 2 * RepickUnits)
				{
					// A plucked lead sustains by re-picking, softer after the first stroke.
					for (int32 Repick = 0; Repick < Note.Eighths / RepickUnits; ++Repick)
					{
						AddVoice(Timbre, Pitch, Gain * Accent * Level * Touch.Lift * (Repick == 0 ? 1.0f : 0.55f),
							RepickUnits * EighthSeconds() * 1.2f, Pan, true, ELayer::Ambient,
							Touch.LateSeconds + Repick * RepickUnits * EighthSeconds());
					}
				}
				else
				{
					AddVoice(Timbre, Pitch, Gain * Accent * Level * Touch.Lift, Note.Eighths * EighthSeconds() * (RepickUnits > 0 ? 1.1f : 0.9f),
						Pan, true, ELayer::Ambient, Touch.LateSeconds, RepickUnits > 0 ? 0.0f : 0.01f);
				}
				return;
			}
		}
	};
	if (!bPartB)
	{
		Play(MakeArrayView(SpiceRoadPartA), ETimbre::ConcertFlute, 0, 0.060f, -0.15f, 0, 5);
		if (Plan.bDoubled)
		{
			Play(MakeArrayView(SpiceRoadPartA), ETimbre::Psaltery, 0, 0.038f, 0.25f, 0, 6);
		}
	}
	else
	{
		Play(MakeArrayView(SpiceRoadPartB), ETimbre::Psaltery, 0, 0.060f, 0.25f, 2, 6);
		if (Plan.bDoubled)
		{
			Play(MakeArrayView(SpiceRoadPartB), ETimbre::ConcertFlute, -12, 0.035f, -0.15f, 0, 5);
		}
	}

	// The oud on the dum and the tek of each bar; the closing's last bar keeps only its 1.
	const int32 Root = SpiceRoadRoots[bPartB ? 1 : 0][PartBar / 2];
	const bool bLastBar = Position.bClosing && StatementBar == AcGharundimSpiceRoadTrack.StatementBars - 1;
	if (Unit == 0 || (Unit == 4 && !bLastBar))
	{
		const float Weight = Unit == 4 ? 0.6f : PartBar % 2 == 0 ? 1.0f : 0.85f;
		const FHumanTouch Pluck = GetHumanTouch(3, 0.006f, 0.1f);
		AddVoice(ETimbre::Oud, Root, 0.060f * Weight * Level * Pluck.Lift, 4.0f * EighthSeconds(), -0.3f, true,
			ELayer::Ambient, Pluck.LateSeconds);
	}

	// The town's drums: the ayoub (dum - - tek dum - tek -), a fill through each phrase's last two
	// bars, the hand drum on the 1, the tambourine's off-beats and a finger cymbal every eight bars.
	const float Activity = GetTownTrackActivity();
	if (Activity < 0.001f || bLastBar)
	{
		return;
	}
	const bool bFill = !Plan.bLight && PartBar % 8 >= 6;
	static constexpr float Ayoub[2][8] = {{1.0f, 0.0f, 0.0f, 0.5f, 0.8f, 0.0f, 0.55f, 0.0f}, {0.9f, 0.0f, 0.0f, 0.5f, 0.75f, 0.0f, 0.6f, 0.0f}};
	const float Darbuka = bFill ? 0.45f + 0.03f * ((PartBar % 2) * 8 + Unit) : Ayoub[PartBar % 2][Unit];
	if (Darbuka > 0.0f)
	{
		const FHumanTouch Hit = GetHumanTouch(20, 0.005f, 0.12f);
		AddVoice(ETimbre::Darbuka, 0, 0.034f * Darbuka * Activity * Level * Hit.Lift, 0.5f, 0.2f, false, ELayer::Ambient,
			Hit.LateSeconds);
	}
	if (Unit == 0)
	{
		const FHumanTouch Hit = GetHumanTouch(21, 0.005f, 0.12f);
		AddVoice(ETimbre::GiantHandDrum, 0, 0.040f * (PartBar % 2 == 0 ? 1.0f : 0.75f) * Activity * Level * Hit.Lift, 0.6f, 0.0f,
			false, ELayer::Ambient, Hit.LateSeconds);
	}
	if (Unit % 2 == 0 && !(Unit == 0 && PartBar % 2 == 0) && !Plan.bLight)
	{
		const FHumanTouch Hit = GetHumanTouch(22, 0.005f, 0.12f);
		AddVoice(ETimbre::Tambourine, 0, 0.010f * (Unit % 4 == 2 ? 0.7f : 0.4f) * Activity * Level * Hit.Lift, 0.2f, -0.35f, false,
			ELayer::Ambient, Hit.LateSeconds);
	}
	if (Unit == 0 && PartBar % 8 == 0)
	{
		AddVoice(ETimbre::FingerCymbal, 0, 0.008f * Activity * Plan.Energy, 1.2f, 0.45f);
	}
}
