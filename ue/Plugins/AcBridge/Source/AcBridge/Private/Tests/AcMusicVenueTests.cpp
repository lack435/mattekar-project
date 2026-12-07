#if WITH_DEV_AUTOMATION_TESTS
#include "AcMusicRenderer.h"
#include "AcMusicSampleBank.h"
#include "AcMusicTestBank.h"
#include "AcMusicScoreRouting.h"
#include "AcMusicVenuePieces.h"
#include "Containers/Array.h"
#include "Containers/Set.h"
#include "Misc/AutomationTest.h"

static FAcMusicParameters AcMusicVenueParameters(EAcMusicRegion Region, EAcMusicInterior Interior)
{
	FAcMusicParameters Score{};
	Score.bActive = true;
	Score.Biome = EAcMusicBiome::Interior;
	Score.Interior = Interior;
	Score.Region = Region;
	return Score;
}

// The character select screen, as the music domain sets it: the main theme.
static FAcMusicParameters AcMusicMainThemeParameters()
{
	FAcMusicParameters Score = AcMusicVenueParameters(EAcMusicRegion::Biome, EAcMusicInterior::Friendly);
	Score.bMainTheme = true;
	return Score;
}

// Renders Seconds of a renderer set to Parameters at 8 kHz.
static TArray<float> RenderAcMusicVenue(const FAcMusicParameters& Parameters, int32 Seconds)
{
	FAcMusicRenderer Renderer(8000);
	Renderer.SetParameters(Parameters);
	TArray<float> Samples;
	Samples.SetNumZeroed(8000 * Seconds * 2);
	for (int32 Frame = 0; Frame < 8000 * Seconds; Frame += 800)
	{
		Renderer.Render(Samples.GetData() + Frame * 2, 800);
	}
	return Samples;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicVenueRoutingTest,
	"Mattekar.Audio.Music.VenuesPlayByTownCultureAndCasino",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicVenueRoutingTest::RunTest(const FString&)
{
	TestTrue(TEXT("A Gharu'ndim town's tavern is the Gharu'ndim tavern"),
		GetAcMusicVenue(AcMusicVenueParameters(EAcMusicRegion::Gharundim, EAcMusicInterior::Tavern)) == EAcMusicVenue::GharundimTavern);
	TestTrue(TEXT("a Sho town's the Sho tavern"),
		GetAcMusicVenue(AcMusicVenueParameters(EAcMusicRegion::Sho, EAcMusicInterior::Tavern)) == EAcMusicVenue::ShoTavern);
	for (const EAcMusicRegion Region : {EAcMusicRegion::Biome, EAcMusicRegion::Sho, EAcMusicRegion::Aluvian, EAcMusicRegion::Gharundim})
	{
		TestTrue(TEXT("and every casino the casino, whatever its town"),
			GetAcMusicVenue(AcMusicVenueParameters(Region, EAcMusicInterior::Casino)) == EAcMusicVenue::Casino);
	}
	TestTrue(TEXT("A meeting hall plays its town's culture: Aluvian"),
		GetAcMusicVenue(AcMusicVenueParameters(EAcMusicRegion::Aluvian, EAcMusicInterior::MeetingHall)) == EAcMusicVenue::AluvianHall);
	TestTrue(TEXT("Gharu'ndim"),
		GetAcMusicVenue(AcMusicVenueParameters(EAcMusicRegion::Gharundim, EAcMusicInterior::MeetingHall)) == EAcMusicVenue::GharundimHall);
	TestTrue(TEXT("Sho"), GetAcMusicVenue(AcMusicVenueParameters(EAcMusicRegion::Sho, EAcMusicInterior::MeetingHall)) == EAcMusicVenue::ShoHall);
	TestTrue(TEXT("and a hall of no culture the Aluvian hall"),
		GetAcMusicVenue(AcMusicVenueParameters(EAcMusicRegion::Biome, EAcMusicInterior::MeetingHall)) == EAcMusicVenue::AluvianHall);
	for (const EAcMusicRegion Region : {EAcMusicRegion::Biome, EAcMusicRegion::Sho, EAcMusicRegion::Aluvian, EAcMusicRegion::Gharundim})
	{
		TestTrue(TEXT("The Marketplace is the Marketplace, whatever its region"),
			GetAcMusicVenue(AcMusicVenueParameters(Region, EAcMusicInterior::Marketplace)) == EAcMusicVenue::Marketplace);
		TestTrue(TEXT("The Wedding Hall is the Wedding Hall, whatever its region"),
			GetAcMusicVenue(AcMusicVenueParameters(Region, EAcMusicInterior::WeddingHall)) == EAcMusicVenue::WeddingHall);
		TestTrue(TEXT("An arena is an arena, whatever its region"),
			GetAcMusicVenue(AcMusicVenueParameters(Region, EAcMusicInterior::Arena)) == EAcMusicVenue::Arena);
	}
	TestTrue(TEXT("A library plays its town's culture: Gharu'ndim"),
		GetAcMusicVenue(AcMusicVenueParameters(EAcMusicRegion::Gharundim, EAcMusicInterior::Library)) == EAcMusicVenue::GharundimLibrary);
	TestTrue(TEXT("Sho"), GetAcMusicVenue(AcMusicVenueParameters(EAcMusicRegion::Sho, EAcMusicInterior::Library)) == EAcMusicVenue::ShoLibrary);
	TestTrue(TEXT("and an Aluvian one otherwise"),
		GetAcMusicVenue(AcMusicVenueParameters(EAcMusicRegion::Biome, EAcMusicInterior::Library)) == EAcMusicVenue::AluvianLibrary);
	TestTrue(TEXT("Character select plays the main theme"), GetAcMusicVenue(AcMusicMainThemeParameters()) == EAcMusicVenue::MainTheme);
	TestFalse(TEXT("A house is no venue"), IsAcMusicVenue(AcMusicVenueParameters(EAcMusicRegion::Gharundim, EAcMusicInterior::Housing)));
	FAcMusicParameters Outdoors = AcMusicVenueParameters(EAcMusicRegion::Sho, EAcMusicInterior::Tavern);
	Outdoors.Biome = EAcMusicBiome::Grassland;
	TestFalse(TEXT("nor the town outside"), IsAcMusicVenue(Outdoors));

	// Each venue's pieces are scores of their own: not the friendly score, not each other.
	constexpr int32 Seconds = 6;
	const TArray<float> Housing = RenderAcMusicVenue(AcMusicVenueParameters(EAcMusicRegion::Gharundim, EAcMusicInterior::Housing), Seconds);
	for (const EAcMusicInterior Interior : {EAcMusicInterior::Tavern, EAcMusicInterior::Casino})
	{
		for (const EAcMusicRegion Region : {EAcMusicRegion::Gharundim, EAcMusicRegion::Sho})
		{
			FAcMusicParameters First = AcMusicVenueParameters(Region, Interior);
			First.ForcedTheme = 0;
			FAcMusicParameters Second = First;
			Second.ForcedTheme = 1;
			const TArray<float> FirstRender = RenderAcMusicVenue(First, Seconds);
			const FString Context = FString::Printf(TEXT("Region %d, interior %d"), static_cast<int32>(Region), static_cast<int32>(Interior));
			TestTrue(Context + TEXT(": the first piece is no friendly score"), FirstRender != Housing);
			TestTrue(Context + TEXT(": and the second piece is another"), FirstRender != RenderAcMusicVenue(Second, Seconds));
		}
	}
	TArray<TArray<float>> HallPieces;
	for (const EAcMusicRegion Region : {EAcMusicRegion::Aluvian, EAcMusicRegion::Gharundim, EAcMusicRegion::Sho})
	{
		for (int32 Piece = 0; Piece < 2; ++Piece)
		{
			FAcMusicParameters Hall = AcMusicVenueParameters(Region, EAcMusicInterior::MeetingHall);
			Hall.ForcedTheme = Piece;
			TArray<float> Render = RenderAcMusicVenue(Hall, Seconds);
			const FString Context = FString::Printf(TEXT("Hall of region %d, piece %d"), static_cast<int32>(Region), Piece);
			TestTrue(Context + TEXT(" is no friendly score"), Render != Housing);
			for (const TArray<float>& Other : HallPieces)
			{
				TestTrue(Context + TEXT(" is no other hall piece"), Render != Other);
			}
			HallPieces.Add(MoveTemp(Render));
		}
	}
	for (int32 Piece = 0; Piece < 2; ++Piece)
	{
		FAcMusicParameters Market = AcMusicVenueParameters(EAcMusicRegion::Biome, EAcMusicInterior::Marketplace);
		Market.ForcedTheme = Piece;
		TArray<float> Render = RenderAcMusicVenue(Market, Seconds);
		const FString Context = FString::Printf(TEXT("Marketplace piece %d"), Piece);
		TestTrue(Context + TEXT(" is no friendly score"), Render != Housing);
		for (const TArray<float>& Other : HallPieces)
		{
			TestTrue(Context + TEXT(" is no hall piece nor the other market piece"), Render != Other);
		}
		HallPieces.Add(MoveTemp(Render));
	}
	for (int32 Piece = 0; Piece < 2; ++Piece)
	{
		FAcMusicParameters Wedding = AcMusicVenueParameters(EAcMusicRegion::Aluvian, EAcMusicInterior::WeddingHall);
		Wedding.ForcedTheme = Piece;
		TArray<float> Render = RenderAcMusicVenue(Wedding, Seconds);
		const FString Context = FString::Printf(TEXT("Wedding piece %d"), Piece);
		TestTrue(Context + TEXT(" is no friendly score"), Render != Housing);
		for (const TArray<float>& Other : HallPieces)
		{
			TestTrue(Context + TEXT(" is no hall or market piece nor the other wedding piece"), Render != Other);
		}
		HallPieces.Add(MoveTemp(Render));
	}
	for (int32 Piece = 0; Piece < 3; ++Piece)
	{
		FAcMusicParameters Arena = AcMusicVenueParameters(EAcMusicRegion::Biome, EAcMusicInterior::Arena);
		Arena.ForcedTheme = Piece;
		TArray<float> Render = RenderAcMusicVenue(Arena, Seconds);
		const FString Context = FString::Printf(TEXT("Arena piece %d"), Piece);
		TestTrue(Context + TEXT(" is no friendly score"), Render != Housing);
		for (const TArray<float>& Other : HallPieces)
		{
			TestTrue(Context + TEXT(" is no other venue piece nor another arena piece"), Render != Other);
		}
		HallPieces.Add(MoveTemp(Render));
	}
	for (const EAcMusicRegion Region : {EAcMusicRegion::Aluvian, EAcMusicRegion::Gharundim, EAcMusicRegion::Sho})
	{
		TArray<float> Render = RenderAcMusicVenue(AcMusicVenueParameters(Region, EAcMusicInterior::Library), Seconds);
		const FString Context = FString::Printf(TEXT("Library of region %d"), static_cast<int32>(Region));
		TestTrue(Context + TEXT(" is no friendly score"), Render != Housing);
		for (const TArray<float>& Other : HallPieces)
		{
			TestTrue(Context + TEXT(" is no other venue piece nor another library's"), Render != Other);
		}
		HallPieces.Add(MoveTemp(Render));
	}
	TestTrue(TEXT("The main theme is a score of its own"), RenderAcMusicVenue(AcMusicMainThemeParameters(), Seconds) != Housing);
	{
		FAcMusicRenderer Renderer(8000);
		Renderer.SetParameters(AcMusicMainThemeParameters());
		float Buffer[1600]{};
		for (int32 Chunk = 0; Chunk < 30; ++Chunk)
		{
			Renderer.Render(Buffer, 800);
		}
		const FAcMusicDiagnostics State = Renderer.GetDiagnostics();
		TestEqual(TEXT("The main theme plays in 3/4"), State.MeterNumerator * 10 + State.MeterDenominator, 34);
		TestEqual(TEXT("at quarter = 138"), State.BeatsPerMinute, 138);
	}
	{
		// The second main theme, Drums of the Games, takes its turn in 4/4 at quarter = 112: a score
		// of its own, neither The Long Road nor the arena piece it grew from.
		FAcMusicParameters Drums = AcMusicMainThemeParameters();
		Drums.ForcedTheme = 1;
		FAcMusicParameters LongRoad = AcMusicMainThemeParameters();
		LongRoad.ForcedTheme = 0;
		FAcMusicParameters ArenaDrums = AcMusicVenueParameters(EAcMusicRegion::Biome, EAcMusicInterior::Arena);
		ArenaDrums.ForcedTheme = 2;
		const TArray<float> Render = RenderAcMusicVenue(Drums, Seconds);
		TestTrue(TEXT("The second main theme is not The Long Road"), Render != RenderAcMusicVenue(LongRoad, Seconds));
		TestTrue(TEXT("nor the arena's drums"), Render != RenderAcMusicVenue(ArenaDrums, Seconds));
		FAcMusicRenderer Renderer(8000);
		Renderer.SetParameters(Drums);
		float Buffer[1600]{};
		for (int32 Chunk = 0; Chunk < 30; ++Chunk)
		{
			Renderer.Render(Buffer, 800);
		}
		const FAcMusicDiagnostics State = Renderer.GetDiagnostics();
		TestEqual(TEXT("The second main theme plays in 4/4"), State.MeterNumerator * 10 + State.MeterDenominator, 44);
		TestEqual(TEXT("at quarter = 112"), State.BeatsPerMinute, 112);
	}
	{
		// The main themes take turns by visit to character select, The Long Road first whatever the
		// seed (the live default is 1, which would start a seeded venue on its second piece).
		FAcMusicParameters Select = AcMusicMainThemeParameters();
		Select.Seed = 1;
		FAcMusicParameters House = AcMusicVenueParameters(EAcMusicRegion::Biome, EAcMusicInterior::Housing);
		FAcMusicRenderer Renderer(8000);
		float Buffer[1600]{};
		int32 Tempos[3]{};
		for (int32 Visit = 0; Visit < 3; ++Visit)
		{
			Renderer.SetParameters(Select);
			for (int32 Chunk = 0; Chunk < 40; ++Chunk)
			{
				Renderer.Render(Buffer, 800);
			}
			Tempos[Visit] = Renderer.GetDiagnostics().BeatsPerMinute;
			Renderer.SetParameters(House);
			for (int32 Chunk = 0; Chunk < 60; ++Chunk)
			{
				Renderer.Render(Buffer, 800);
			}
		}
		TestEqual(TEXT("The first character select plays The Long Road"), Tempos[0], 138);
		TestEqual(TEXT("the next Drums of the Games"), Tempos[1], 112);
		TestEqual(TEXT("then The Long Road again"), Tempos[2], 138);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicVenueNoDangerTest,
	"Mattekar.Audio.Music.VenuesAnswerNoDanger",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicVenueNoDangerTest::RunTest(const FString&)
{
	// The band plays on in every venue: under full danger with a creature present, it renders
	// exactly as at peace, never darkens, adds no danger layer and starts no drive. A casino in a
	// town of no culture shares the landscapes' region, where a drive would otherwise be allowed.
	constexpr int32 Seconds = 20;
	const FAcMusicParameters Venues[] =
	{
		AcMusicVenueParameters(EAcMusicRegion::Gharundim, EAcMusicInterior::Tavern),
		AcMusicVenueParameters(EAcMusicRegion::Sho, EAcMusicInterior::Tavern),
		AcMusicVenueParameters(EAcMusicRegion::Aluvian, EAcMusicInterior::Casino),
		AcMusicVenueParameters(EAcMusicRegion::Biome, EAcMusicInterior::Casino),
		AcMusicVenueParameters(EAcMusicRegion::Aluvian, EAcMusicInterior::MeetingHall),
		AcMusicVenueParameters(EAcMusicRegion::Gharundim, EAcMusicInterior::MeetingHall),
		AcMusicVenueParameters(EAcMusicRegion::Sho, EAcMusicInterior::MeetingHall),
		AcMusicVenueParameters(EAcMusicRegion::Biome, EAcMusicInterior::Marketplace),
		AcMusicVenueParameters(EAcMusicRegion::Biome, EAcMusicInterior::WeddingHall),
		AcMusicVenueParameters(EAcMusicRegion::Aluvian, EAcMusicInterior::Library),
		AcMusicVenueParameters(EAcMusicRegion::Gharundim, EAcMusicInterior::Library),
		AcMusicVenueParameters(EAcMusicRegion::Sho, EAcMusicInterior::Library),
		AcMusicMainThemeParameters()
	};
	for (const FAcMusicParameters& Calm : Venues)
	{
		FAcMusicParameters Threat = Calm;
		Threat.Danger = 1.0f;
		Threat.Creature = EAcMusicCreature::Lugian;
		Threat.bHostilePresent = true;
		const FString Context = FString::Printf(TEXT("Venue %d"), static_cast<int32>(GetAcMusicVenue(Calm)));
		TestTrue(Context + TEXT(": danger changes nothing audible"), RenderAcMusicVenue(Calm, Seconds) == RenderAcMusicVenue(Threat, Seconds));
		FAcMusicRenderer Renderer(8000);
		Renderer.SetParameters(Threat);
		float Buffer[1600]{};
		bool bDark = false;
		int32 DangerVoices = 0;
		bool bDrive = false;
		for (int32 Frame = 0; Frame < 8000 * Seconds; Frame += 800)
		{
			Renderer.Render(Buffer, 800);
			const FAcMusicDiagnostics State = Renderer.GetDiagnostics();
			bDark |= State.bDarkMode;
			DangerVoices += State.DangerVoices;
			bDrive |= State.DangerDrive != EAcMusicDangerDrive::None;
		}
		TestFalse(Context + TEXT(": never dark"), bDark);
		TestEqual(Context + TEXT(": no danger voices"), DangerVoices, 0);
		TestFalse(Context + TEXT(": no drive"), bDrive);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicArenaBoutTest,
	"Mattekar.Audio.Music.ArenasFightTheirOwnBout",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicArenaBoutTest::RunTest(const FString&)
{
	// An arena answers danger with its own bout: under threat each piece darkens and plays
	// something other than its wait, but still starts no drive, adds no generic danger layer and
	// plays no creature cue. Then the fight ends and the wait comes back.
	constexpr int32 Seconds = 20;
	for (int32 Piece = 0; Piece < 3; ++Piece)
	{
		FAcMusicParameters Calm = AcMusicVenueParameters(EAcMusicRegion::Biome, EAcMusicInterior::Arena);
		Calm.ForcedTheme = Piece;
		FAcMusicParameters Threat = Calm;
		Threat.Danger = 1.0f;
		Threat.Creature = EAcMusicCreature::Tusker;
		Threat.bHostilePresent = true;
		const FString Context = FString::Printf(TEXT("Arena piece %d"), Piece);
		TestTrue(Context + TEXT(": the bout is no wait"), RenderAcMusicVenue(Calm, Seconds) != RenderAcMusicVenue(Threat, Seconds));
		FAcMusicRenderer Renderer(8000);
		Renderer.SetParameters(Threat);
		float Buffer[1600]{};
		bool bDark = false;
		int32 DangerVoices = 0;
		int32 CreatureVoices = 0;
		bool bDrive = false;
		for (int32 Frame = 0; Frame < 8000 * Seconds; Frame += 800)
		{
			Renderer.Render(Buffer, 800);
			const FAcMusicDiagnostics State = Renderer.GetDiagnostics();
			bDark |= State.bDarkMode;
			DangerVoices += State.DangerVoices;
			CreatureVoices += State.CreatureVoices;
			bDrive |= State.DangerDrive != EAcMusicDangerDrive::None;
		}
		TestTrue(Context + TEXT(": dark under threat"), bDark);
		TestEqual(Context + TEXT(": no generic danger voices"), DangerVoices, 0);
		TestEqual(Context + TEXT(": no creature cue"), CreatureVoices, 0);
		TestFalse(Context + TEXT(": no drive"), bDrive);
		Renderer.SetParameters(Calm);
		for (int32 Frame = 0; Frame < 8000 * 6; Frame += 800)
		{
			Renderer.Render(Buffer, 800);
		}
		TestFalse(Context + TEXT(": the wait returns when the fight ends"), Renderer.GetDiagnostics().bDarkMode);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicArenaTurnsTest,
	"Mattekar.Audio.Music.ArenaPiecesTakeTurns",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicArenaTurnsTest::RunTest(const FString&)
{
	// The three arena pieces tell apart by tempo: the fanfare at quarter = 100, the pit at
	// dotted-quarter = 84 and the drums at quarter = 112. Three visits start each one once.
	const FAcMusicParameters Arena = AcMusicVenueParameters(EAcMusicRegion::Biome, EAcMusicInterior::Arena);
	FAcMusicParameters House = Arena;
	House.Interior = EAcMusicInterior::Housing;
	FAcMusicRenderer Renderer(8000);
	float Buffer[1600]{};
	TSet<int32> Tempos;
	for (int32 Visit = 0; Visit < 3; ++Visit)
	{
		Renderer.SetParameters(Arena);
		for (int32 Chunk = 0; Chunk < 40; ++Chunk)
		{
			Renderer.Render(Buffer, 800);
		}
		Tempos.Add(Renderer.GetDiagnostics().BeatsPerMinute);
		Renderer.SetParameters(House);
		for (int32 Chunk = 0; Chunk < 60; ++Chunk)
		{
			Renderer.Render(Buffer, 800);
		}
	}
	TestEqual(TEXT("Three visits play three pieces"), Tempos.Num(), 3);
	TestTrue(TEXT("the fanfare, the pit and the drums"), Tempos.Contains(100) && Tempos.Contains(84) && Tempos.Contains(112));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicMainThemeHandOverTest,
	"Mattekar.Audio.Music.MainThemeHandsTheWorldItsFirstBar",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicMainThemeHandOverTest::RunTest(const FString&)
{
	// The theme steps six eighths a bar like the 6/8 landscapes and has no region, so entering a
	// grassland changes neither grid nor region; the landscape must still start from its top.
	FAcMusicRenderer Renderer(8000);
	Renderer.SetParameters(AcMusicMainThemeParameters());
	float Buffer[1600]{};
	for (int32 Chunk = 0; Chunk < 200; ++Chunk)
	{
		Renderer.Render(Buffer, 800);
	}
	TestTrue(TEXT("The theme has played well into its piece"), Renderer.GetDiagnostics().ScoreBar > 10);
	FAcMusicParameters World{};
	World.bActive = true;
	World.Biome = EAcMusicBiome::Grassland;
	Renderer.SetParameters(World);
	for (int32 Chunk = 0; Chunk < 30; ++Chunk)
	{
		Renderer.Render(Buffer, 800);
	}
	TestTrue(TEXT("The grassland starts from its first bars"), Renderer.GetDiagnostics().ScoreBar <= 2);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicVenuePiecesTakeTurnsTest,
	"Mattekar.Audio.Music.VenuePiecesTakeTurns",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicVenuePiecesTakeTurnsTest::RunTest(const FString&)
{
	// The Gharu'ndim tavern's two pieces tell apart by meter: the coffee house in 4/4 at 104, the
	// dancers' hall in 9/8.
	const FAcMusicParameters Tavern = AcMusicVenueParameters(EAcMusicRegion::Gharundim, EAcMusicInterior::Tavern);
	FAcMusicParameters House = Tavern;
	House.Interior = EAcMusicInterior::Housing;
	float Buffer[1600]{};
	const auto RenderSeconds = [&Buffer](FAcMusicRenderer& Renderer, int32 Seconds)
	{
		for (int32 Chunk = 0; Chunk < Seconds * 10; ++Chunk)
		{
			Renderer.Render(Buffer, 800);
		}
	};

	// Walking in starts one piece from the top; walking in again starts with the other.
	FAcMusicRenderer Renderer(8000);
	Renderer.SetParameters(Tavern);
	RenderSeconds(Renderer, 4);
	const int32 FirstMeter = Renderer.GetDiagnostics().MeterNumerator;
	TestTrue(TEXT("The first visit plays one of the two pieces"), FirstMeter == 4 || FirstMeter == 9);
	Renderer.SetParameters(House);
	RenderSeconds(Renderer, 6);
	TestEqual(TEXT("A house between plays the friendly 6/8"), Renderer.GetDiagnostics().MeterNumerator, 6);
	Renderer.SetParameters(Tavern);
	RenderSeconds(Renderer, 4);
	const int32 SecondMeter = Renderer.GetDiagnostics().MeterNumerator;
	TestTrue(TEXT("The next visit starts with the other piece"), SecondMeter != FirstMeter && (SecondMeter == 4 || SecondMeter == 9));

	// Staying, the piece plays through and rests, then the other starts from its first bar.
	const FAcVenuePiece& Playing = SecondMeter == 9 ? AcGharundimKarsilamaPiece : AcGharundimCoffeehousePiece;
	const float PieceSeconds = (Playing.StatementBars * Playing.Statements + Playing.RestBars) * Playing.UnitsPerBar * 60.0f
		/ Playing.UnitsPerMinute;
	bool bTurned = false;
	for (int32 Chunk = 0; Chunk < FMath::CeilToInt32((PieceSeconds + 6.0f) * 10.0f) && !bTurned; ++Chunk)
	{
		Renderer.Render(Buffer, 800);
		bTurned = Renderer.GetDiagnostics().MeterNumerator == FirstMeter;
	}
	TestTrue(TEXT("After the piece and its rest, the other piece takes its turn"), bTurned);
	TestTrue(TEXT("from its first bar"), Renderer.GetDiagnostics().ScoreBar <= 1);
	TestEqual(TEXT("at its own tempo"), Renderer.GetDiagnostics().BeatsPerMinute, FirstMeter == 4 ? 104 : 158);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicVenueOverlayTest,
	"Mattekar.Audio.Music.VenueSixteenthsKeepThePlayerOverlayInEighths",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicVenueOverlayTest::RunTest(const FString&)
{
	// The coffee house steps sixteenths (a 4/4 bar of 2.31 s), but the player's drum still plays
	// its cell in eighths: melody 9 strikes on eighths 0, 2, 4 and 5, so the last stroke falls at
	// 1.44 s, not crowded into the bar's first six sixteenths.
	FAcMusicParameters Parameters = AcMusicVenueParameters(EAcMusicRegion::Gharundim, EAcMusicInterior::Tavern);
	Parameters.ForcedTheme = 0;
	Parameters.Instrument = EAcMusicInstrument::Drum;
	Parameters.Melody = 9;
	FAcMusicRenderer Renderer(8000);
	Renderer.SetParameters(Parameters);
	float Buffer[160]{};
	bool bLateStroke = false;
	for (int32 Chunk = 0; Chunk < 175; ++Chunk)
	{
		Renderer.Render(Buffer, 80);
		bLateStroke |= Chunk >= 150 && Renderer.GetDiagnostics().InstrumentVoices > 0;
	}
	TestEqual(TEXT("The coffee house plays"), Renderer.GetDiagnostics().MeterNumerator, 4);
	TestTrue(TEXT("and the overlay's last stroke sounds late in the bar"), bLateStroke);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicVenueCoverageTest,
	"Mattekar.Audio.Music.Samples.VenuePiecesHaveCoverage",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicVenueCoverageTest::RunTest(const FString&)
{
	const TSharedPtr<const FAcMusicSampleBank, ESPMode::ThreadSafe> Bank = LoadAcMusicTestBank(*this);
	if (!Bank)
	{
		return !HasAnyErrors();
	}
	// Every note of every statement of all twenty-two venue pieces and both main themes has a recording;
	// an arena's pieces are heard in their wait and in their bout.
	FAcMusicParameters ArenaBout = AcMusicVenueParameters(EAcMusicRegion::Biome, EAcMusicInterior::Arena);
	ArenaBout.Danger = 1.0f;
	const FAcMusicParameters Venues[] =
	{
		AcMusicVenueParameters(EAcMusicRegion::Biome, EAcMusicInterior::Arena),
		ArenaBout,
		AcMusicVenueParameters(EAcMusicRegion::Gharundim, EAcMusicInterior::Tavern),
		AcMusicVenueParameters(EAcMusicRegion::Sho, EAcMusicInterior::Tavern),
		AcMusicVenueParameters(EAcMusicRegion::Aluvian, EAcMusicInterior::Casino),
		AcMusicVenueParameters(EAcMusicRegion::Aluvian, EAcMusicInterior::MeetingHall),
		AcMusicVenueParameters(EAcMusicRegion::Gharundim, EAcMusicInterior::MeetingHall),
		AcMusicVenueParameters(EAcMusicRegion::Sho, EAcMusicInterior::MeetingHall),
		AcMusicVenueParameters(EAcMusicRegion::Biome, EAcMusicInterior::Marketplace),
		AcMusicVenueParameters(EAcMusicRegion::Biome, EAcMusicInterior::WeddingHall),
		AcMusicVenueParameters(EAcMusicRegion::Aluvian, EAcMusicInterior::Library),
		AcMusicVenueParameters(EAcMusicRegion::Gharundim, EAcMusicInterior::Library),
		AcMusicVenueParameters(EAcMusicRegion::Sho, EAcMusicInterior::Library),
		AcMusicMainThemeParameters()
	};
	for (const FAcMusicParameters& Venue : Venues)
	{
		for (int32 Piece = 0; Piece < GetAcVenuePieceCount(GetAcMusicVenue(Venue)); ++Piece)
		{
			FAcMusicParameters Parameters = Venue;
			Parameters.bSamplesOnly = true;
			Parameters.ForcedTheme = Piece;
			const FAcVenuePiece& Shape = GetAcVenuePiece(GetAcMusicVenue(Parameters), Piece);
			const float Seconds = Shape.StatementBars * Shape.Statements * Shape.UnitsPerBar * 60.0f / Shape.UnitsPerMinute;
			FAcMusicRenderer Renderer(8000, Bank);
			Renderer.SetParameters(Parameters);
			float Buffer[4000]{};
			bool bOnlySamples = true;
			for (int32 Frame = 0; Frame < 8000 * Seconds; Frame += 2000)
			{
				Renderer.Render(Buffer, 2000);
				const FAcMusicDiagnostics State = Renderer.GetDiagnostics();
				bOnlySamples &= State.ActiveVoices == State.SampleVoices;
			}
			const FString Context = FString::Printf(TEXT("Venue %d, piece %d"), static_cast<int32>(GetAcMusicVenue(Parameters)), Piece);
			TestEqual(Context + TEXT(": every note has a recording"), Renderer.GetDiagnostics().MissingSamples, uint64(0));
			TestTrue(Context + TEXT(": and plays only recordings"), bOnlySamples);
		}
	}
	return true;
}

#endif
