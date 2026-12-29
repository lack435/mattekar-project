#if WITH_DEV_AUTOMATION_TESTS
#include "AcServerDataHttp.h"
#include "AcServerDataTestWorld.h"

#include "Misc/AutomationTest.h"

static constexpr int32 AcServerDataTestSize = 40 * 5008;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcServerDataFetchTest, "Mattekar.Lobby.ServerData.Fetch",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcServerDataFetchTest::RunTest(const FString&)
{
	using EOutcome = EAcServerDataOutcome;
	const auto Is = [this](const TCHAR* What, const FAcServerDataResult& Result, EOutcome Outcome)
	{
		TestEqual(What, static_cast<int32>(Result.Outcome), static_cast<int32>(Outcome));
	};
	const auto Asked = [this](const TCHAR* What, FAcServerDataTestWorld& World, const FString& Expected)
	{
		TestEqual(What, FString::Join(World.Web->TakeAsked(), TEXT(", ")), Expected);
	};
	FAcServerDataTestWorld World;
	FAcServerDataTestWeb& Web = *World.Web;
	TMap<uint32, TArray<uint8>> Records = FAcServerDataTestWorld::MakeRecords(1);
	Web.Publish(Records);
	{
		const FAcServerDataResult First = World.Fetch();
		Is(TEXT("a first fetch"), First, EOutcome::Current);
		Asked(TEXT("takes everything in one download"), World, TEXT("/manifest, /all, /hello"));
		TestTrue(TEXT("the progress ends at the whole size"), World.Progress.BytesTotal == AcServerDataTestSize &&
			World.Progress.BytesDone == World.Progress.BytesTotal && World.Progress.Step == EAcServerDataStep::Saving);
		TestTrue(TEXT("the folder is held and dated"), First.InUse.IsValid() && First.InstalledAt > 0);
		TestEqual(TEXT("the game reads the record"), World.ReadFirstByte(0x01000100u), 1);
	}
	Is(TEXT("an unchanged server"), World.Fetch(), EOutcome::Current);
	Asked(TEXT("costs its manifest"), World, TEXT("/manifest, /hello"));

	// Other content under the same iterations: only the manifest tells.
	Records[0x01000102u][0] = 7;
	Records[0x01000104u][0] = 7;
	Records[0x01000120u][0] = 7;
	Web.Publish(Records);
	Is(TEXT("a few changed records"), World.Fetch(), EOutcome::Current);
	Asked(TEXT("come as parts of the whole"), World, FString::Printf(TEXT("/manifest, /all %d-%d, /all %d-%d, /hello"),
		2 * 5008, 5 * 5008 - 1, 32 * 5008, 33 * 5008 - 1));
	TestEqual(TEXT("a changed record"), World.ReadFirstByte(0x01000104u), 7);
	TestEqual(TEXT("an unchanged one"), World.ReadFirstByte(0x01000103u), 1);

	Web.bDown = true;
	{
		const FAcServerDataResult Offline = World.Fetch();
		Is(TEXT("the web server is down with a complete set"), Offline, EOutcome::CurrentUnknown);
		TestTrue(TEXT("its date is known"), Offline.InstalledAt > 0);
	}
	Web.bDown = false;
	Web.Files.Add(TEXT("/manifest"), {'<', 'h', 't', 'm', 'l', '>'});
	Is(TEXT("a web page instead of the manifest"), World.Fetch(), EOutcome::CurrentUnknown);

	// The line breaks for good in the middle: the earlier set stays, and the next try goes on where it stopped.
	Records = FAcServerDataTestWorld::MakeRecords(2);
	Web.Publish(Records);
	Web.BytesUntilBreak = 20 * 5008;
	Web.BytesAfterBreak = 0;
	const FAcServerDataResult Cut = World.Fetch();
	Is(TEXT("the line breaks for good"), Cut, EOutcome::DownloadFailed);
	TestFalse(TEXT("nobody plays then"), Cut.MayPlay() || Cut.InUse.IsValid());
	TestEqual(TEXT("the earlier set is whole"), World.ReadFirstByte(0x01000104u), 7);
	TestEqual(TEXT("with nothing of the new one"), World.ReadFirstByte(0x01000100u), 1);
	Web.TakeAsked();
	Web.BytesUntilBreak = 5 * 5008;
	Web.BytesAfterBreak = MAX_int64;
	Is(TEXT("the line breaks once"), World.Fetch(), EOutcome::Current);
	const TArray<FString> Resumed = Web.TakeAsked();
	TestTrue(TEXT("it went on where it stopped, twice"), Resumed.Num() == 4 && Resumed[1].StartsWith(TEXT("/all ")) &&
		!Resumed[1].StartsWith(TEXT("/all 0-")) && Resumed[2].StartsWith(TEXT("/all ")) && Resumed[2] != Resumed[1]);
	TestEqual(TEXT("the new set"), World.ReadFirstByte(0x01000104u), 2);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcServerDataPatienceTest, "Mattekar.Lobby.ServerData.Patience",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcServerDataPatienceTest::RunTest(const FString&)
{
	/** When a server's answer is given up: so many bytes every so many seconds, from Begin on; -1 if never in a day. */
	const auto GivenUp = [](const FAcServerDataGet& Request, double Begin, uint64 Bytes, double Every)
	{
		FAcServerDataPatience Patience(Request, 0.0);
		double Next = Begin;
		for (double Now = 0.0; Now < 86400.0; Now += 0.5)
		{
			if (Patience.IsOver(Now))
			{
				return Now;
			}
			if (Bytes > 0 && Now >= Next)
			{
				Patience.Take(Bytes, Now);
				Next += Every;
			}
		}
		return -1.0;
	};
	FAcServerDataGet Request;
	Request.AnswerSeconds = 15.0;
	TestEqual(TEXT("no answer"), GivenUp(Request, 0.0, 0, 1.0), 15.0);
	TestEqual(TEXT("one that begins too late"), GivenUp(Request, 20.0, 1000000, 1.0), 15.0);
	TestEqual(TEXT("one byte every ten seconds"), GivenUp(Request, 5.0, 1, 10.0), 35.0);
	TestEqual(TEXT("a slow line, 4 KB a second, goes on"), GivenUp(Request, 5.0, 4096, 1.0), -1.0);
	Request.TotalSeconds = 60.0;
	TestEqual(TEXT("but not for what has an end"), GivenUp(Request, 5.0, 4096, 1.0), 60.0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcServerDataFetchTroubleTest, "Mattekar.Lobby.ServerData.FetchTrouble",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcServerDataFetchTroubleTest::RunTest(const FString&)
{
	using EOutcome = EAcServerDataOutcome;
	const auto Is = [this](const TCHAR* What, const FAcServerDataResult& Result, EOutcome Outcome)
	{
		TestEqual(What, static_cast<int32>(Result.Outcome), static_cast<int32>(Outcome));
	};
	const TMap<uint32, TArray<uint8>> Records = FAcServerDataTestWorld::MakeRecords(1);
	{
		FAcServerDataTestWorld World;
		World.Web->bDown = true;
		const FAcServerDataResult Result = World.Fetch();
		Is(TEXT("no web server and no set"), Result, EOutcome::Unreachable);
		TestFalse(TEXT("nobody plays without a set"), Result.MayPlay());
	}
	{
		FAcServerDataTestWorld World;
		World.Web->Publish(Records);
		World.Web->Files[TEXT("/all")][3 * 5008 + 100] ^= 1;
		Is(TEXT("a wrong record in the whole"), World.Fetch(), EOutcome::Current);
		TestEqual(TEXT("the others come one by one"), World.Web->TakeAsked().Num(), 3 + 37);
	}
	{
		FAcServerDataTestWorld World;
		World.Web->Publish(Records);
		World.Web->bRanges = false;
		World.Web->BytesUntilBreak = 38 * 5008;
		World.Web->BytesAfterBreak = MAX_int64;
		Is(TEXT("a server without parts"), World.Fetch(), EOutcome::Current);
	}
	{
		FAcServerDataTestWorld World;
		World.Web->Publish(Records);
		World.Web->Files[TEXT("/all")][100] ^= 1;
		World.Web->Files[TEXT("/rec/01000100")][100] ^= 1;
		Is(TEXT("a record that is never the one listed"), World.Fetch(), EOutcome::DownloadFailed);
		TestEqual(TEXT("nothing is laid down"), World.ReadFirstByte(0x01000101u), -1);
	}
	{
		// The server is updated between our manifest and our download.
		FAcServerDataTestWorld World;
		World.Web->Publish(Records);
		const TSharedRef<FAcServerDataTestWeb> Next = MakeShared<FAcServerDataTestWeb>();
		Next->Publish(FAcServerDataTestWorld::MakeRecords(2));
		FAcServerDataTestWeb& Web = *World.Web;
		World.Web->BeforeAnswer = [&Web, Next](const FString& Path)
		{
			if (Path == TEXT("/all"))
			{
				const FScopeLock Scope(&Web.Lock);
				Web.Files = Next->Files;
			}
		};
		Is(TEXT("a server updated meanwhile"), World.Fetch(), EOutcome::Current);
		TestEqual(TEXT("gives its new set"), World.ReadFirstByte(0x01000100u), 2);
	}
	{
		// Where no lock file can be made: here a folder has its name, for a player the whole folder may be read-only.
		FAcServerDataTestWorld World;
		World.Web->Publish(Records);
		Is(TEXT("a set from better days"), World.Fetch(), EOutcome::Current);
		IPlatformFile& Files = IPlatformFile::GetPlatformPhysical();
		const FString Lock = World.Plan.OverlayDirectory / TEXT("server-records.lock");
		TestTrue(TEXT("no lock file"), Files.DeleteFile(*Lock) && Files.CreateDirectory(*Lock));
		Is(TEXT("it is played while nothing changed"), World.Fetch(), EOutcome::Current);
		World.Web->bDown = true;
		Is(TEXT("and while the web server is down"), World.Fetch(), EOutcome::CurrentUnknown);
		World.Web->bDown = false;
		World.Web->Publish(FAcServerDataTestWorld::MakeRecords(2));
		Is(TEXT("changes cannot be saved"), World.Fetch(), EOutcome::SaveFailed);
		TSharedPtr<IFileHandle> Held;
		TestTrue(TEXT("a login without a fetch goes on"), FAcServerDataFetch::HoldFolder(World.Plan.OverlayDirectory, Held) && !Held);
	}
	{
		FAcServerDataTestWorld World;
		World.Web->Publish(Records);
		IPlatformFile& Files = IPlatformFile::GetPlatformPhysical();
		const FString Lock = World.Plan.OverlayDirectory / TEXT("server-records.lock");
		Files.CreateDirectoryTree(*World.Plan.OverlayDirectory);
		delete Files.OpenWrite(*Lock);
		TUniquePtr<IFileHandle> Player(Files.OpenRead(*Lock));
		Is(TEXT("somebody plays there without a set"), World.Fetch(), EOutcome::InUse);
		Player.Reset();
		Is(TEXT("nobody does"), World.Fetch(), EOutcome::Current);
		Player.Reset(Files.OpenRead(*Lock));
		Is(TEXT("two play an unchanged set"), World.Fetch(), EOutcome::Current);
		World.Web->Publish(FAcServerDataTestWorld::MakeRecords(2));
		Is(TEXT("somebody plays the set there was"), World.Fetch(), EOutcome::ChangesWait);
		TestEqual(TEXT("it stays"), World.ReadFirstByte(0x01000100u), 1);
		Player.Reset();
		// Another Mattekar is installing: this one waits, and a cancel ends the wait.
		Player.Reset(Files.OpenWrite(*Lock, true));
		FAcServerDataFetch Waiting(World.Plan, World.Web);
		FPlatformProcess::Sleep(0.5f);
		TestTrue(TEXT("it waits"), Waiting.FindResult() == nullptr);
		Waiting.Cancel();
		while (!Waiting.FindResult())
		{
			FPlatformProcess::Sleep(0.002f);
		}
		Is(TEXT("cancelled while waiting"), *Waiting.FindResult(), EOutcome::Cancelled);
	}
	{
		FAcServerDataTestWorld World;
		World.Web->Publish(Records);
		World.Web->bHangs = true;
		const double Start = FPlatformTime::Seconds();
		{
			FAcServerDataFetch Running(World.Plan, World.Web);
			FPlatformProcess::Sleep(0.1f);
			TestTrue(TEXT("a slow line keeps it running"), Running.FindResult() == nullptr);
		}
		TestTrue(TEXT("leaving does not wait for the line"), FPlatformTime::Seconds() - Start < 2.0);
	}
	return true;
}

#endif
