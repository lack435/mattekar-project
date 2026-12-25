#if WITH_DEV_AUTOMATION_TESTS
#include "AcMusicLandscapePiece.h"
#include "AcMusicRenderer.h"
#include "AcMusicSampleBank.h"
#include "AcMusicTestBank.h"
#include "Async/ParallelFor.h"
#include "Containers/Array.h"
#include "Misc/AutomationTest.h"

// Grassland's and Highlands' pieces take turns between their approved score and two alternate
// tracks, Marsh's between its approved score and three alternates, Forest's, Desert's and Snow's
// between their approved score and four alternates (Music card 104), the generic dungeon's and
// the hive's between three tracks, Citadel's and Cavern's between four, Delve's and Ancient's
// between five (Music card 105), and the three town cultures' between their approved theme and
// three more (Music card 109).
namespace
{
	struct FAcRotatingScore
	{
		EAcMusicBiome Biome;
		EAcMusicInterior Interior;
		EAcMusicRotation Rotation;
		EAcMusicRegion Region;
	};
}

static constexpr FAcRotatingScore AcRotatingScores[] =
{
	{EAcMusicBiome::Grassland, EAcMusicInterior::Dungeon, EAcMusicRotation::Grassland, EAcMusicRegion::Biome},
	{EAcMusicBiome::Highlands, EAcMusicInterior::Dungeon, EAcMusicRotation::Highlands, EAcMusicRegion::Biome},
	{EAcMusicBiome::Forest, EAcMusicInterior::Dungeon, EAcMusicRotation::Forest, EAcMusicRegion::Biome},
	{EAcMusicBiome::Desert, EAcMusicInterior::Dungeon, EAcMusicRotation::Desert, EAcMusicRegion::Biome},
	{EAcMusicBiome::Snow, EAcMusicInterior::Dungeon, EAcMusicRotation::Snow, EAcMusicRegion::Biome},
	{EAcMusicBiome::Marsh, EAcMusicInterior::Dungeon, EAcMusicRotation::Marsh, EAcMusicRegion::Biome},
	{EAcMusicBiome::Interior, EAcMusicInterior::Dungeon, EAcMusicRotation::StoneBelow, EAcMusicRegion::Biome},
	{EAcMusicBiome::Interior, EAcMusicInterior::Hive, EAcMusicRotation::ResinDark, EAcMusicRegion::Biome},
	{EAcMusicBiome::Interior, EAcMusicInterior::Citadel, EAcMusicRotation::Citadel, EAcMusicRegion::Biome},
	{EAcMusicBiome::Interior, EAcMusicInterior::Cavern, EAcMusicRotation::Cavern, EAcMusicRegion::Biome},
	{EAcMusicBiome::Interior, EAcMusicInterior::Delve, EAcMusicRotation::Delve, EAcMusicRegion::Biome},
	{EAcMusicBiome::Interior, EAcMusicInterior::Ancient, EAcMusicRotation::Ancient, EAcMusicRegion::Biome},
	{EAcMusicBiome::Grassland, EAcMusicInterior::Dungeon, EAcMusicRotation::Aluvian, EAcMusicRegion::Aluvian},
	{EAcMusicBiome::Grassland, EAcMusicInterior::Dungeon, EAcMusicRotation::Sho, EAcMusicRegion::Sho},
	{EAcMusicBiome::Desert, EAcMusicInterior::Dungeon, EAcMusicRotation::Gharundim, EAcMusicRegion::Gharundim}
};

// A town's score plays in the busy town, its groove in, so every voice is heard.
static FAcMusicParameters MakeAcLandscapeTrackScore(EAcMusicBiome Biome, int32 ForcedTrack,
	EAcMusicInterior Interior = EAcMusicInterior::Dungeon, EAcMusicRegion Region = EAcMusicRegion::Biome)
{
	FAcMusicParameters Score{};
	Score.bActive = true;
	Score.Biome = Biome;
	Score.Interior = Interior;
	Score.Region = Region;
	Score.TownActivity = Region == EAcMusicRegion::Biome ? 0.0f : 1.0f;
	Score.ForcedTheme = ForcedTrack;
	return Score;
}

// Renders Seconds in 0.1 s chunks at 8 kHz, calling Inspect after each chunk.
template <typename InspectType>
static void RenderAcLandscapeTrack(FAcMusicRenderer& Renderer, float Seconds, InspectType&& Inspect)
{
	float Buffer[1600]{};
	for (int32 Chunk = 0; Chunk < FMath::RoundToInt(Seconds * 10.0f); ++Chunk)
	{
		Renderer.Render(Buffer, 800);
		Inspect(Renderer.GetDiagnostics());
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicLandscapeTrackTurnsTest,
	"Mattekar.Audio.Music.LandscapeTracksTakeTurns",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicLandscapeTrackTurnsTest::RunTest(const FString&)
{
	for (const int32 Count : {AcRegionThemes, 4, AcMaxRotationTracks})
	{
		for (const uint32 Seed : {1u, 7u, 123456789u})
		{
			TestEqual(FString::Printf(TEXT("%d tracks, seed %u: a session's first piece plays the approved score"), Count, Seed),
				GetAcLandscapeTrackTurn(0, Seed, Count), 0);
			int32 Repeats = 0;
			int32 IncompleteRounds = 0;
			int32 Last = -1;
			for (uint64 Piece = 0; Piece < 3000; Piece += Count)
			{
				bool bSeen[AcMaxRotationTracks]{};
				int32 Seen = 0;
				for (uint64 Turn = Piece; Turn < Piece + Count; ++Turn)
				{
					const int32 Track = GetAcLandscapeTrackTurn(Turn, Seed, Count);
					Repeats += Track == Last ? 1 : 0;
					Seen += Track >= 0 && Track < Count && !bSeen[Track] ? 1 : 0;
					bSeen[FMath::Clamp(Track, 0, Count - 1)] = true;
					Last = Track;
				}
				IncompleteRounds += Seen == Count ? 0 : 1;
			}
			TestEqual(FString::Printf(TEXT("%d tracks, seed %u: never a track twice in a row"), Count, Seed), Repeats, 0);
			TestEqual(FString::Printf(TEXT("%d tracks, seed %u: every track in each round"), Count, Seed), IncompleteRounds, 0);
		}
	}

	// A real stay: the renderer moves to the next track when a piece and its rest are over, and each
	// piece lasts its own track's length (pieces of different tracks differ in bars and tempo).
	struct FStay
	{
		TArray<int32> Tracks;
		TArray<float> Starts;
	};
	FStay Stays[UE_ARRAY_COUNT(AcRotatingScores)];
	ParallelFor(UE_ARRAY_COUNT(AcRotatingScores), [&Stays](int32 Index)
	{
		const FAcRotatingScore& Rotating = AcRotatingScores[Index];
		TArray<int32>& Tracks = Stays[Index].Tracks;
		TArray<float>& Starts = Stays[Index].Starts;
		const int32 Count = GetAcRotationTrackCount(Rotating.Rotation);
		FAcMusicRenderer Renderer(8000);
		Renderer.SetParameters(MakeAcLandscapeTrackScore(Rotating.Biome, -1, Rotating.Interior, Rotating.Region));
		float Now = 0.0f;
		RenderAcLandscapeTrack(Renderer, 200.0f * Count, [&](const FAcMusicDiagnostics& State)
		{
			Now += 0.1f;
			if (Tracks.IsEmpty() || State.Theme != Tracks.Last())
			{
				Tracks.Add(State.Theme);
				Starts.Add(Now);
			}
		});
	}, EParallelForFlags::Unbalanced);
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(AcRotatingScores); ++Index)
	{
		const FAcRotatingScore& Rotating = AcRotatingScores[Index];
		const TArray<int32>& Tracks = Stays[Index].Tracks;
		const TArray<float>& Starts = Stays[Index].Starts;
		const int32 Count = GetAcRotationTrackCount(Rotating.Rotation);
		const FString Context = FString::Printf(TEXT("Rotation %d"), static_cast<int32>(Rotating.Rotation));
		if (!TestTrue(Context + TEXT(" plays a piece of every track"), Tracks.Num() >= Count))
		{
			continue;
		}
		for (int32 Piece = 0; Piece < Tracks.Num(); ++Piece)
		{
			TestEqual(Context + FString::Printf(TEXT(" piece %d plays its turn"), Piece), Tracks[Piece],
				GetAcLandscapeTrackTurn(static_cast<uint64>(Piece), 1u, Count));
		}
		for (int32 Piece = 0; Piece + 1 < Tracks.Num(); ++Piece)
		{
			const float PieceSeconds = GetAcTrackPieceSeconds(GetAcRotationTrack(Rotating.Rotation, Tracks[Piece]));
			TestTrue(Context + FString::Printf(TEXT(" piece %d lasts its track's %.1f s"), Piece, PieceSeconds),
				FMath::Abs(Starts[Piece + 1] - Starts[Piece] - PieceSeconds) < 1.0f);
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicLandscapeTrackGridTest,
	"Mattekar.Audio.Music.LandscapeTracksPlayTheirOwnGridAndKey",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicLandscapeTrackGridTest::RunTest(const FString&)
{
	struct FExpected
	{
		EAcMusicBiome Biome;
		EAcMusicInterior Interior;
		EAcMusicRegion Region;
		int32 Track;
		int32 Numerator;
		int32 Denominator;
		int32 BeatsPerMinute;
		int32 RootMidi;
	};
	static constexpr EAcMusicInterior Dungeon = EAcMusicInterior::Dungeon;
	static constexpr EAcMusicRegion NoTown = EAcMusicRegion::Biome;
	static constexpr FExpected Expected[] =
	{
		{EAcMusicBiome::Grassland, Dungeon, NoTown, 0, 6, 8, 80, 50},
		{EAcMusicBiome::Grassland, Dungeon, NoTown, 1, 3, 4, 69, 50},
		{EAcMusicBiome::Grassland, Dungeon, NoTown, 2, 6, 8, 96, 50},
		{EAcMusicBiome::Highlands, Dungeon, NoTown, 0, 6, 8, 80, 50},
		{EAcMusicBiome::Highlands, Dungeon, NoTown, 1, 6, 8, 56, 55},
		{EAcMusicBiome::Highlands, Dungeon, NoTown, 2, 6, 8, 92, 50},
		{EAcMusicBiome::Forest, Dungeon, NoTown, 0, 6, 8, 80, 50},
		{EAcMusicBiome::Forest, Dungeon, NoTown, 1, 3, 4, 60, 55},
		{EAcMusicBiome::Forest, Dungeon, NoTown, 2, 4, 4, 62, 50},
		{EAcMusicBiome::Forest, Dungeon, NoTown, 3, 4, 4, 104, 50},
		{EAcMusicBiome::Forest, Dungeon, NoTown, 4, 6, 8, 96, 50},
		{EAcMusicBiome::Desert, Dungeon, NoTown, 0, 6, 8, 80, 50},
		{EAcMusicBiome::Desert, Dungeon, NoTown, 1, 4, 4, 62, 50},
		{EAcMusicBiome::Desert, Dungeon, NoTown, 2, 4, 4, 94, 50},
		{EAcMusicBiome::Desert, Dungeon, NoTown, 3, 3, 4, 68, 50},
		{EAcMusicBiome::Desert, Dungeon, NoTown, 4, 6, 8, 100, 50},
		{EAcMusicBiome::Snow, Dungeon, NoTown, 0, 6, 8, 80, 50},
		{EAcMusicBiome::Snow, Dungeon, NoTown, 1, 4, 4, 62, 50},
		{EAcMusicBiome::Snow, Dungeon, NoTown, 2, 3, 4, 66, 50},
		{EAcMusicBiome::Snow, Dungeon, NoTown, 3, 4, 4, 96, 50},
		{EAcMusicBiome::Snow, Dungeon, NoTown, 4, 6, 8, 98, 50},
		{EAcMusicBiome::Marsh, Dungeon, NoTown, 0, 9, 8, 50, 50},
		{EAcMusicBiome::Marsh, Dungeon, NoTown, 1, 3, 4, 62, 50},
		{EAcMusicBiome::Marsh, Dungeon, NoTown, 2, 4, 4, 84, 50},
		{EAcMusicBiome::Marsh, Dungeon, NoTown, 3, 6, 8, 94, 55},
		{EAcMusicBiome::Interior, Dungeon, NoTown, 0, 6, 8, 80, 50},
		{EAcMusicBiome::Interior, Dungeon, NoTown, 1, 3, 4, 56, 50},
		{EAcMusicBiome::Interior, Dungeon, NoTown, 2, 6, 8, 100, 50},
		{EAcMusicBiome::Interior, EAcMusicInterior::Hive, NoTown, 0, 6, 8, 80, 50},
		{EAcMusicBiome::Interior, EAcMusicInterior::Hive, NoTown, 1, 6, 8, 60, 50},
		{EAcMusicBiome::Interior, EAcMusicInterior::Hive, NoTown, 2, 6, 8, 96, 50},
		{EAcMusicBiome::Interior, EAcMusicInterior::Citadel, NoTown, 0, 6, 8, 96, 50},
		{EAcMusicBiome::Interior, EAcMusicInterior::Citadel, NoTown, 1, 3, 4, 60, 50},
		{EAcMusicBiome::Interior, EAcMusicInterior::Citadel, NoTown, 2, 4, 4, 78, 50},
		{EAcMusicBiome::Interior, EAcMusicInterior::Citadel, NoTown, 3, 4, 4, 108, 50},
		{EAcMusicBiome::Interior, EAcMusicInterior::Cavern, NoTown, 0, 6, 8, 96, 50},
		{EAcMusicBiome::Interior, EAcMusicInterior::Cavern, NoTown, 1, 4, 4, 66, 50},
		{EAcMusicBiome::Interior, EAcMusicInterior::Cavern, NoTown, 2, 4, 4, 74, 50},
		{EAcMusicBiome::Interior, EAcMusicInterior::Cavern, NoTown, 3, 4, 4, 96, 50},
		{EAcMusicBiome::Interior, EAcMusicInterior::Delve, NoTown, 0, 6, 8, 96, 50},
		{EAcMusicBiome::Interior, EAcMusicInterior::Delve, NoTown, 1, 3, 4, 68, 50},
		{EAcMusicBiome::Interior, EAcMusicInterior::Delve, NoTown, 2, 4, 4, 90, 50},
		{EAcMusicBiome::Interior, EAcMusicInterior::Delve, NoTown, 3, 4, 4, 64, 55},
		{EAcMusicBiome::Interior, EAcMusicInterior::Delve, NoTown, 4, 4, 4, 106, 50},
		{EAcMusicBiome::Interior, EAcMusicInterior::Ancient, NoTown, 0, 6, 8, 96, 50},
		{EAcMusicBiome::Interior, EAcMusicInterior::Ancient, NoTown, 1, 3, 4, 66, 50},
		{EAcMusicBiome::Interior, EAcMusicInterior::Ancient, NoTown, 2, 4, 4, 74, 50},
		{EAcMusicBiome::Interior, EAcMusicInterior::Ancient, NoTown, 3, 4, 4, 82, 50},
		{EAcMusicBiome::Interior, EAcMusicInterior::Ancient, NoTown, 4, 6, 8, 86, 52},
		// The towns' approved themes keep their own loops; the new tracks walk their own grids.
		{EAcMusicBiome::Grassland, Dungeon, EAcMusicRegion::Aluvian, 0, 4, 4, 96, 50},
		{EAcMusicBiome::Grassland, Dungeon, EAcMusicRegion::Aluvian, 1, 4, 4, 66, 50},
		{EAcMusicBiome::Grassland, Dungeon, EAcMusicRegion::Aluvian, 2, 4, 4, 120, 50},
		{EAcMusicBiome::Grassland, Dungeon, EAcMusicRegion::Aluvian, 3, 6, 8, 80, 50},
		{EAcMusicBiome::Grassland, Dungeon, EAcMusicRegion::Sho, 0, 6, 8, 80, 50},
		{EAcMusicBiome::Grassland, Dungeon, EAcMusicRegion::Sho, 1, 4, 4, 56, 50},
		{EAcMusicBiome::Grassland, Dungeon, EAcMusicRegion::Sho, 2, 4, 4, 112, 50},
		{EAcMusicBiome::Grassland, Dungeon, EAcMusicRegion::Sho, 3, 3, 4, 92, 50},
		{EAcMusicBiome::Desert, Dungeon, EAcMusicRegion::Gharundim, 0, 4, 4, 88, 50},
		{EAcMusicBiome::Desert, Dungeon, EAcMusicRegion::Gharundim, 1, 4, 4, 66, 50},
		{EAcMusicBiome::Desert, Dungeon, EAcMusicRegion::Gharundim, 2, 2, 4, 132, 50},
		{EAcMusicBiome::Desert, Dungeon, EAcMusicRegion::Gharundim, 3, 7, 8, 270, 50}
	};
	TArray<float> Openings[UE_ARRAY_COUNT(Expected)];
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(Expected); ++Index)
	{
		const FExpected& Case = Expected[Index];
		FAcMusicRenderer Renderer(8000);
		Renderer.SetParameters(MakeAcLandscapeTrackScore(Case.Biome, Case.Track, Case.Interior, Case.Region));
		Openings[Index].SetNumZeroed(8000 * 12 * 2);
		for (int32 Frame = 0; Frame < 8000 * 12; Frame += 800)
		{
			Renderer.Render(Openings[Index].GetData() + Frame * 2, 800);
		}
		const FAcMusicDiagnostics State = Renderer.GetDiagnostics();
		const FString Context = FString::Printf(TEXT("Biome %d interior %d region %d track %d"), static_cast<int32>(Case.Biome),
			static_cast<int32>(Case.Interior), static_cast<int32>(Case.Region), Case.Track);
		TestEqual(Context + TEXT(" reports its track"), State.Theme, Case.Track);
		TestEqual(Context + TEXT(" meter"), FString::Printf(TEXT("%d/%d"), State.MeterNumerator, State.MeterDenominator),
			FString::Printf(TEXT("%d/%d"), Case.Numerator, Case.Denominator));
		TestEqual(Context + TEXT(" tempo"), State.BeatsPerMinute, Case.BeatsPerMinute);
		TestEqual(Context + TEXT(" key"), State.RootMidi, Case.RootMidi);
	}
	// Each score's tracks (the cases sharing a biome, interior and region) play their own music.
	for (int32 First = 0; First < UE_ARRAY_COUNT(Expected); ++First)
	{
		for (int32 Second = First + 1; Second < UE_ARRAY_COUNT(Expected); ++Second)
		{
			const FExpected& A = Expected[First];
			const FExpected& B = Expected[Second];
			if (A.Biome == B.Biome && A.Interior == B.Interior && A.Region == B.Region)
			{
				TestTrue(FString::Printf(TEXT("Region %d biome %d: track %d differs from track %d"), static_cast<int32>(A.Region),
					static_cast<int32>(A.Biome), B.Track, A.Track), Openings[First] != Openings[Second]);
			}
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicLandscapeTrackResumeTest,
	"Mattekar.Audio.Music.LandscapeTrackResumesAfterAnotherBiome",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicLandscapeTrackResumeTest::RunTest(const FString&)
{
	// Walking through a forest and back picks Grassland's piece up where it was, not from its top:
	// otherwise every patch of forest would restart the opening statement.
	FAcMusicRenderer Renderer(8000);
	FAcMusicParameters Score = MakeAcLandscapeTrackScore(EAcMusicBiome::Grassland, 2);
	Renderer.SetParameters(Score);
	uint64 Before = 0;
	RenderAcLandscapeTrack(Renderer, 30.0f, [&](const FAcMusicDiagnostics& State) { Before = State.ScoreBar; });
	Score.Biome = EAcMusicBiome::Forest;
	Renderer.SetParameters(Score);
	bool bLeft = false;
	RenderAcLandscapeTrack(Renderer, 20.0f, [&](const FAcMusicDiagnostics& State) { bLeft |= State.Biome == EAcMusicBiome::Forest; });
	TestTrue(TEXT("The forest plays its own score"), bLeft);
	Score.Biome = EAcMusicBiome::Grassland;
	Renderer.SetParameters(Score);
	uint64 After = 0;
	bool bBack = false;
	// Forest's ForcedTheme 2 ("Quiet spire") has a 3.87 s bar, so allow one full bar to cross the barline back.
	RenderAcLandscapeTrack(Renderer, 5.0f, [&](const FAcMusicDiagnostics& State)
	{
		if (!bBack && State.Biome == EAcMusicBiome::Grassland)
		{
			bBack = true;
			After = State.ScoreBar;
		}
	});
	TestTrue(TEXT("Grassland plays again"), bBack);
	TestTrue(FString::Printf(TEXT("and resumes its piece (bar %llu before the forest, %llu after)"), Before, After),
		After >= Before && After <= Before + 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicInteriorTrackEntryTest,
	"Mattekar.Audio.Music.InteriorAndTownTracksStartFromTheTopOnEntry",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicInteriorTrackEntryTest::RunTest(const FString&)
{
	// Unlike a biome, a dungeon (or a town) left mid-piece doesn't resume there on the next visit:
	// the visit starts the next piece in turn from its first bar, so every visit opens on an opening.
	struct FAcVisit
	{
		FAcMusicParameters Score;
		FAcMusicParameters Away;
		EAcMusicRotation Rotation;
		const TCHAR* Name;
	};
	const FAcVisit Visits[] =
	{
		{MakeAcLandscapeTrackScore(EAcMusicBiome::Interior, -1), MakeAcLandscapeTrackScore(EAcMusicBiome::Forest, -1),
			EAcMusicRotation::StoneBelow, TEXT("The dungeon")},
		{MakeAcLandscapeTrackScore(EAcMusicBiome::Interior, -1, EAcMusicInterior::Citadel),
			MakeAcLandscapeTrackScore(EAcMusicBiome::Forest, -1), EAcMusicRotation::Citadel, TEXT("The citadel")},
		{MakeAcLandscapeTrackScore(EAcMusicBiome::Interior, -1, EAcMusicInterior::Cavern),
			MakeAcLandscapeTrackScore(EAcMusicBiome::Forest, -1), EAcMusicRotation::Cavern, TEXT("The cavern")},
		{MakeAcLandscapeTrackScore(EAcMusicBiome::Grassland, -1, EAcMusicInterior::Dungeon, EAcMusicRegion::Aluvian),
			MakeAcLandscapeTrackScore(EAcMusicBiome::Grassland, -1), EAcMusicRotation::Aluvian, TEXT("The Aluvian town")}
	};
	for (const FAcVisit& Visit : Visits)
	{
		const FString Name = Visit.Name;
		const auto IsHere = [&Visit](const FAcMusicDiagnostics& State)
		{
			return State.Biome == Visit.Score.Biome && State.Region == Visit.Score.Region;
		};
		FAcMusicRenderer Renderer(8000);
		Renderer.SetParameters(Visit.Score);
		int32 FirstTrack = -1;
		uint64 Before = 0;
		RenderAcLandscapeTrack(Renderer, 30.0f, [&](const FAcMusicDiagnostics& State)
		{
			FirstTrack = State.Theme;
			Before = State.ScoreBar;
		});
		TestEqual(Name + TEXT("'s first visit plays its approved score"), FirstTrack, 0);
		TestTrue(Name + FString::Printf(TEXT(" is mid-piece when it is left (bar %llu)"), Before), Before > 4);
		Renderer.SetParameters(Visit.Away);
		RenderAcLandscapeTrack(Renderer, 10.0f, [](const FAcMusicDiagnostics&) {});
		Renderer.SetParameters(Visit.Score);
		bool bBack = false;
		int32 NextTrack = -1;
		uint64 After = 0;
		RenderAcLandscapeTrack(Renderer, 4.0f, [&](const FAcMusicDiagnostics& State)
		{
			if (!bBack && IsHere(State))
			{
				bBack = true;
				NextTrack = State.Theme;
				After = State.ScoreBar;
			}
		});
		const int32 Count = GetAcRotationTrackCount(Visit.Rotation);
		TestTrue(Name + TEXT(" plays again"), bBack);
		TestEqual(Name + TEXT(" plays its next piece in turn"), NextTrack, GetAcLandscapeTrackTurn(1, Visit.Score.Seed, Count));
		const uint64 PieceBars = static_cast<uint64>(GetAcTrackPieceBars(GetAcRotationTrack(Visit.Rotation, NextTrack)));
		TestTrue(Name + FString::Printf(TEXT(" from its first bar (bar %llu of a %llu-bar piece)"), After, PieceBars),
			After % PieceBars <= 1);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicLandscapeTrackPauseAndForceTest,
	"Mattekar.Audio.Music.LandscapeTrackHoldsWhileSilentAndForcesFromTheTop",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicLandscapeTrackPauseAndForceTest::RunTest(const FString&)
{
	// Music switched off for longer than a piece consumes no pieces: it picks up where it stopped.
	{
		FAcMusicRenderer Renderer(8000);
		FAcMusicParameters Score = MakeAcLandscapeTrackScore(EAcMusicBiome::Grassland, -1);
		Renderer.SetParameters(Score);
		uint64 Before = 0;
		RenderAcLandscapeTrack(Renderer, 20.0f, [&](const FAcMusicDiagnostics& State) { Before = State.ScoreBar; });
		Score.bActive = false;
		Renderer.SetParameters(Score);
		RenderAcLandscapeTrack(Renderer, 240.0f, [](const FAcMusicDiagnostics&) {});
		Score.bActive = true;
		Renderer.SetParameters(Score);
		uint64 After = 0;
		int32 Theme = -1;
		RenderAcLandscapeTrack(Renderer, 0.1f, [&](const FAcMusicDiagnostics& State)
		{
			After = State.ScoreBar;
			Theme = State.Theme;
		});
		TestTrue(FString::Printf(TEXT("Silence keeps the piece (bar %llu before, %llu after)"), Before, After),
			After >= Before && After <= Before + 2);
		TestEqual(TEXT("and its track"), Theme, 0);
	}
	// An audition forcing a shorter track mid-piece starts that track from its top, not on a bar
	// past its end.
	{
		FAcMusicRenderer Renderer(8000);
		FAcMusicParameters Score = MakeAcLandscapeTrackScore(EAcMusicBiome::Grassland, 2);
		Renderer.SetParameters(Score);
		RenderAcLandscapeTrack(Renderer, 100.0f, [](const FAcMusicDiagnostics&) {});
		Score.ForcedTheme = 1;
		Renderer.SetParameters(Score);
		uint64 First = 0;
		bool bSwitched = false;
		RenderAcLandscapeTrack(Renderer, 3.0f, [&](const FAcMusicDiagnostics& State)
		{
			if (!bSwitched && State.Theme == 1)
			{
				bSwitched = true;
				First = State.ScoreBar;
			}
		});
		TestTrue(TEXT("The forced track plays"), bSwitched);
		TestTrue(FString::Printf(TEXT("from its first bar (bar %llu)"), First), First <= 1);
	}
	// On a pending bar line the diagnostics already report what it will play: the forced track,
	// its first bar and its key (Cairn sounds a fourth up, in G), and the bar line agrees.
	{
		FAcMusicRenderer Renderer(8000);
		FAcMusicParameters Score = MakeAcLandscapeTrackScore(EAcMusicBiome::Highlands, 0);
		Renderer.SetParameters(Score);
		TArray<float> Buffer;
		Buffer.SetNumZeroed(24000);
		// Exactly one 6/8 bar at dotted-quarter = 80 (1.5 s): the next bar line is pending.
		Renderer.Render(Buffer.GetData(), 12000);
		Score.ForcedTheme = 1;
		Renderer.SetParameters(Score);
		const FAcMusicDiagnostics Pending = Renderer.GetDiagnostics();
		Renderer.Render(Buffer.GetData(), 1);
		const FAcMusicDiagnostics Played = Renderer.GetDiagnostics();
		TestEqual(TEXT("The pending bar line reports the forced track"), Pending.Theme, 1);
		TestEqual(TEXT("its first bar"), Pending.ScoreBar, uint64(0));
		TestEqual(TEXT("its key"), Pending.RootMidi, 55);
		TestEqual(TEXT("and its tempo"), Pending.BeatsPerMinute, 56);
		TestEqual(TEXT("The bar line plays that track"), Played.Theme, Pending.Theme);
		TestEqual(TEXT("from that bar"), Played.ScoreBar, Pending.ScoreBar);
		TestEqual(TEXT("in that key"), Played.RootMidi, Pending.RootMidi);
		TestEqual(TEXT("at that tempo"), Played.BeatsPerMinute, Pending.BeatsPerMinute);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicLandscapeTrackCoverageTest,
	"Mattekar.Audio.Music.Samples.LandscapeTracksHaveCoverage",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicLandscapeTrackCoverageTest::RunTest(const FString&)
{
	const TSharedPtr<const FAcMusicSampleBank, ESPMode::ThreadSafe> Bank = LoadAcMusicTestBank(*this);
	if (!Bank)
	{
		return !HasAnyErrors();
	}
	// Each alternate through a whole piece (every statement, the climax included), calm and then
	// threatened, in its own key: every note has a recording. The approved scores are covered by
	// the shipped coverage test.
	struct FPiece
	{
		const FAcRotatingScore* Rotating = nullptr;
		int32 Track = 0;
		float Danger = 0.0f;
		FAcMusicDiagnostics State{};
	};
	TArray<FPiece> Pieces;
	for (const FAcRotatingScore& Rotating : AcRotatingScores)
	{
		for (int32 Track = 1; Track < GetAcRotationTrackCount(Rotating.Rotation); ++Track)
		{
			Pieces.Add({&Rotating, Track, 0.0f});
			Pieces.Add({&Rotating, Track, 0.8f});
		}
	}
	ParallelFor(Pieces.Num(), [&Pieces, &Bank](int32 Index)
	{
		FPiece& Piece = Pieces[Index];
		const FAcRotatingScore& Rotating = *Piece.Rotating;
		const float PieceSeconds = GetAcTrackPieceSeconds(GetAcRotationTrack(Rotating.Rotation, Piece.Track));
		FAcMusicParameters Parameters = MakeAcLandscapeTrackScore(Rotating.Biome, Piece.Track, Rotating.Interior, Rotating.Region);
		Parameters.bSamplesOnly = true;
		Parameters.Danger = Piece.Danger;
		FAcMusicRenderer Renderer(8000, Bank);
		Renderer.SetParameters(Parameters);
		float Buffer[4000]{};
		for (int32 Frame = 0; Frame < FMath::CeilToInt(PieceSeconds * 8000.0f); Frame += 2000)
		{
			Renderer.Render(Buffer, 2000);
		}
		Piece.State = Renderer.GetDiagnostics();
	}, EParallelForFlags::Unbalanced);
	for (const FPiece& Piece : Pieces)
	{
		const FString Context = FString::Printf(TEXT("Rotation %d track %d danger %.1f"),
			static_cast<int32>(Piece.Rotating->Rotation), Piece.Track, Piece.Danger);
		TestEqual(Context + TEXT(" has every note recorded"), Piece.State.MissingSamples, uint64(0));
		TestEqual(Context + TEXT(" plays its chosen track"), Piece.State.Theme, Piece.Track);
	}
	return true;
}

#endif
