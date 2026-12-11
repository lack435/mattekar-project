#if WITH_DEV_AUTOMATION_TESTS
#include "AcMusicDangerDrives.h"
#include "AcMusicRenderer.h"
#include "AcMusicSampleBank.h"
#include "AcMusicTestBank.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicDangerPoolSelectionTest,
	"Mattekar.Audio.Music.DangerPoolPicksOncePerEngagementWithoutRepeats",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicDangerPoolSelectionTest::RunTest(const FString&)
{
	// Outside a region with its own drive: the global pool, never twice in a row, each about
	// a third of the time, and never a regional drive.
	FAcMusicDangerDriveSelector Global;
	EAcMusicDangerDrive Last = EAcMusicDangerDrive::None;
	int32 Repeats = 0;
	int32 Regional = 0;
	int32 Counts[static_cast<int32>(EAcMusicDangerDrive::SpanishCompas) + 1]{};
	constexpr int32 Engagements = 3000;
	for (int32 Index = 0; Index < Engagements; ++Index)
	{
		const EAcMusicDangerDrive Drive = Global.Pick(EAcMusicDangerDrive::None, 7);
		Repeats += Drive == Last ? 1 : 0;
		Regional += Drive == EAcMusicDangerDrive::WarDrums || Drive == EAcMusicDangerDrive::TremoloDread
			|| Drive == EAcMusicDangerDrive::SpanishCompas ? 1 : 0;
		++Counts[static_cast<int32>(Drive)];
		Last = Drive;
	}
	TestEqual(TEXT("The global pool never repeats a drive back to back"), Repeats, 0);
	TestEqual(TEXT("and never plays a regional drive"), Regional, 0);
	for (const EAcMusicDangerDrive Drive : {EAcMusicDangerDrive::CelloSpiccato, EAcMusicDangerDrive::LowBrass,
		EAcMusicDangerDrive::ContrabassDrums})
	{
		TestTrue(TEXT("Each global drive plays about a third of the time"), FMath::Abs(Counts[static_cast<int32>(Drive)] - Engagements / 3) <= 2);
	}

	// Inside the Caul: the regional drive every other engagement, starting with it, and the
	// global drives between still never repeat among themselves.
	FAcMusicDangerDriveSelector Caul;
	int32 TremoloCount = 0;
	EAcMusicDangerDrive LastGlobal = EAcMusicDangerDrive::None;
	int32 GlobalRepeats = 0;
	for (int32 Index = 0; Index < 1000; ++Index)
	{
		const EAcMusicDangerDrive Drive = Caul.Pick(EAcMusicDangerDrive::TremoloDread, 7);
		if (Index == 0)
		{
			TestEqual(TEXT("Entering the Caul starts on its own drive"), Drive, EAcMusicDangerDrive::TremoloDread);
		}
		if (Drive == EAcMusicDangerDrive::TremoloDread)
		{
			++TremoloCount;
		}
		else
		{
			TestTrue(TEXT("The turns between are global drives"), Drive != EAcMusicDangerDrive::WarDrums);
			GlobalRepeats += Drive == LastGlobal ? 1 : 0;
			LastGlobal = Drive;
		}
	}
	TestEqual(TEXT("The regional drive plays half the engagements"), TremoloCount, 500);
	TestEqual(TEXT("and the global drives between never repeat"), GlobalRepeats, 0);

	// The same seed chooses the same drives; another seed shuffles differently.
	FAcMusicDangerDriveSelector First;
	FAcMusicDangerDriveSelector Second;
	FAcMusicDangerDriveSelector Other;
	bool bSame = true;
	bool bDiffers = false;
	for (int32 Index = 0; Index < 30; ++Index)
	{
		const EAcMusicDangerDrive Drive = First.Pick(EAcMusicDangerDrive::None, 3);
		bSame &= Drive == Second.Pick(EAcMusicDangerDrive::None, 3);
		bDiffers |= Drive != Other.Pick(EAcMusicDangerDrive::None, 4);
	}
	TestTrue(TEXT("A seed reproduces its drives"), bSame);
	TestTrue(TEXT("and another seed differs"), bDiffers);
	TestEqual(TEXT("Only the war-drum lands have war drums"), GetAcMusicRegionalDrive(EAcMusicNamedRegion::MaraeLassel),
		EAcMusicDangerDrive::WarDrums);
	TestEqual(TEXT("and no region without one gets a regional drive"), GetAcMusicRegionalDrive(EAcMusicNamedRegion::Vissidal),
		EAcMusicDangerDrive::None);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicDangerPoolRendererTest,
	"Mattekar.Audio.Music.DangerPoolDrivesPlayInEveryKey",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicDangerPoolRendererTest::RunTest(const FString&)
{
	const TSharedPtr<const FAcMusicSampleBank, ESPMode::ThreadSafe> Bank = LoadAcMusicTestBank(*this);
	if (!Bank)
	{
		return !HasAnyErrors();
	}
	// Each drive, forced, through a whole arc in each score key: every note has a recording,
	// and the diagnostics name the drive while it plays.
	constexpr int32 BarFrames = 12000;
	for (const EAcMusicDangerDrive Drive : {EAcMusicDangerDrive::CelloSpiccato, EAcMusicDangerDrive::LowBrass,
		EAcMusicDangerDrive::ContrabassDrums, EAcMusicDangerDrive::WarDrums, EAcMusicDangerDrive::TremoloDread,
		EAcMusicDangerDrive::SpanishCompas})
	{
		for (const EAcMusicNamedRegion Region : {EAcMusicNamedRegion::None, EAcMusicNamedRegion::HalaetanIsles,
			EAcMusicNamedRegion::SingularityCaul})
		{
			FAcMusicRenderer Renderer(8000, Bank);
			FAcMusicParameters Parameters{};
			Parameters.bActive = true;
			Parameters.bSamplesOnly = true;
			Parameters.NamedRegion = Region;
			Parameters.Danger = 1.0f;
			Parameters.ForcedDrive = Drive;
			Renderer.SetParameters(Parameters);
			float Buffer[4000]{};
			bool bNamed = false;
			for (int32 Frame = 0; Frame < BarFrames * 24; Frame += 2000)
			{
				Renderer.Render(Buffer, 2000);
				bNamed |= Renderer.GetDiagnostics().DangerDrive == Drive;
			}
			const FString Context = FString::Printf(TEXT("Drive %d in region %d"), static_cast<int32>(Drive), static_cast<int32>(Region));
			TestEqual(Context + TEXT(" has every note recorded"), Renderer.GetDiagnostics().MissingSamples, uint64(0));
			TestTrue(Context + TEXT(" is reported while it plays"), bNamed);
		}
	}
	// Towns keep their own character under threat: no drive.
	FAcMusicRenderer Town(8000, Bank);
	FAcMusicParameters InTown{};
	InTown.bActive = true;
	InTown.Region = EAcMusicRegion::Aluvian;
	InTown.Danger = 1.0f;
	Town.SetParameters(InTown);
	float Buffer[4000]{};
	bool bDrive = false;
	for (int32 Frame = 0; Frame < BarFrames * 12; Frame += 2000)
	{
		Town.Render(Buffer, 2000);
		bDrive |= Town.GetDiagnostics().DangerDrive != EAcMusicDangerDrive::None;
	}
	TestFalse(TEXT("A town gets no danger drive"), bDrive);
	return true;
}

// Runs a brief threat that turns the score dark and sounds the stinger (which picks a drive)
// without engaging the arc, then, when bDropOut, ends it (moving into a dungeon on the way out
// when bIntoDungeon, which keeps the score dark) before the threat returns and holds. Returns
// the drive the arc then plays.
static EAcMusicDangerDrive RunAcMusicDangerReentry(FAutomationTestBase& Test, bool bDropOut, bool bIntoDungeon)
{
	FAcMusicRenderer Renderer(8000);
	FAcMusicParameters Parameters{};
	Parameters.bActive = true;
	Parameters.Biome = EAcMusicBiome::Grassland;
	Renderer.SetParameters(Parameters);
	float Buffer[160]{};
	const auto RenderSeconds = [&](float Seconds)
	{
		for (int32 Frame = 0; Frame < FMath::RoundToInt32(Seconds * 8000.0f); Frame += 80)
		{
			Renderer.Render(Buffer, 80);
		}
	};
	// Settle into the second bar, then raise the danger 0.3 s before the next bar line: the
	// score turns dark there, while the smoothed danger is still far from engaging the arc.
	RenderSeconds(2.7f);
	Parameters.Danger = 0.6f;
	Renderer.SetParameters(Parameters);
	RenderSeconds(0.5f);
	Test.TestTrue(TEXT("The brief threat turned the score dark"), Renderer.GetDiagnostics().bDarkMode);
	Test.TestEqual(TEXT("without engaging the drive"), Renderer.GetDiagnostics().DangerDrive, EAcMusicDangerDrive::None);
	if (bDropOut)
	{
		Parameters.Danger = 0.0f;
		if (bIntoDungeon)
		{
			Parameters.Biome = EAcMusicBiome::Interior;
			Parameters.Interior = EAcMusicInterior::Dungeon;
		}
		Renderer.SetParameters(Parameters);
		RenderSeconds(6.0f);
		Test.TestFalse(TEXT("The threat ended"), Renderer.GetDiagnostics().bThreatened);
		Test.TestEqual(TEXT("and only a dungeon stays dark"), Renderer.GetDiagnostics().bDarkMode, bIntoDungeon);
		// The threat returns within the stinger's sixteen-bar cooldown and holds.
		Parameters.Danger = 1.0f;
		Renderer.SetParameters(Parameters);
	}
	EAcMusicDangerDrive Engaged = EAcMusicDangerDrive::None;
	for (int32 Step = 0; Step < 100 && Engaged == EAcMusicDangerDrive::None; ++Step)
	{
		RenderSeconds(0.1f);
		Engaged = Renderer.GetDiagnostics().DangerDrive;
	}
	return Engaged;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicDangerPoolReentryTest,
	"Mattekar.Audio.Music.DangerPoolDropsAStalePickOnQuickReentry",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicDangerPoolReentryTest::RunTest(const FString&)
{
	// The default seed's bag: the stinger's pick, then the next drive.
	FAcMusicDangerDriveSelector Expected;
	const EAcMusicDangerDrive Stinger = Expected.Pick(EAcMusicDangerDrive::None, FAcMusicParameters{}.Seed);
	const EAcMusicDangerDrive Next = Expected.Pick(EAcMusicDangerDrive::None, FAcMusicParameters{}.Seed);
	// The common path: the threat holds, the arc engages a bar after the stinger and plays the
	// stinger's pick.
	TestEqual(TEXT("A held threat's arc plays the stinger's pick"), RunAcMusicDangerReentry(*this, false, false), Stinger);
	// A threat that ends before its arc and returns inside the cooldown picks afresh, outdoors
	// and when it ends inside a dungeon, which stays dark.
	for (const bool bIntoDungeon : {false, true})
	{
		const EAcMusicDangerDrive Engaged = RunAcMusicDangerReentry(*this, true, bIntoDungeon);
		const FString Where = bIntoDungeon ? TEXT(" (ending in a dungeon)") : TEXT(" (outdoors)");
		TestEqual(TEXT("The returning threat plays a fresh pick") + Where, Engaged, Next);
		TestNotEqual(TEXT("not the stale one") + Where, Engaged, Stinger);
	}
	return true;
}

#endif
