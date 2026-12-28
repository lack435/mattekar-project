#include "AcCharacterLooks.h"
#include "AcCharacterLookDomain.h"
#include "AcTestScratch.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcNativeSessionTypes.h"
#include "Util/AcConsoleVariableOverride.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"

static constexpr uint32 GAcTestCharacter = 0x5000000Au;

static FAcCharacterLook MakeLook(uint32 CharacterId, const TCHAR* Name)
{
	FAcCharacterLook Look;
	Look.Name = Name;
	Look.Look.CharacterId = CharacterId;
	Look.Look.Level = 126;
	Look.Look.Heritage = 3;
	Look.Look.Gender = 2;
	Look.Look.Body.SetupId = 0x0200004Eu;
	Look.Look.Body.WeenieClassId = 1;
	Look.Look.Body.Scale = 1.05f;
	Look.Look.Body.PaletteId = 0x0400007Eu;
	Look.Look.Body.Subpalettes.Add({0x04001FE3u, 192, 64});
	Look.Look.Body.Subpalettes.Add({0x04001FE4u, 0, 2048});
	Look.Look.Body.TextureChanges.Add({16, 0x05000001u, 0x05000002u});
	Look.Look.Body.PartChanges.Add({9, 0x010004D6u});
	FAcNativeHeldLook& Sword = Look.Look.Held.AddDefaulted_GetRef();
	Sword.Object.SetupId = 0x02000161u;
	Sword.Object.WeenieClassId = 4000000000u;
	Sword.LocationId = 1;
	Sword.PlacementId = 1;
	Look.Place.CellId = 0xA9B40019u;
	Look.Place.Local = FVector(84.0, 7.1, 94.005);
	Look.Place.Name = TEXT("Holtburg");
	Look.LastPlayedUtc = FDateTime(2026, 12, 23, 10, 30, 5);
	return Look;
}

static bool IsSameRecord(const FAcCharacterLook& Left, const FAcCharacterLook& Right)
{
	return Left.Name == Right.Name && Left.Look == Right.Look && Left.Place.CellId == Right.Place.CellId &&
		Left.Place.Local.Equals(Right.Place.Local, 1.0e-6) && Left.Place.bDungeon == Right.Place.bDungeon &&
		Left.Place.Name == Right.Place.Name && Left.LastPlayedUtc == Right.LastPlayedUtc;
}

static FString MakeScratch()
{
	return FPaths::Combine(AcTestScratch::Dir(), TEXT("Looks"), FGuid::NewGuid().ToString(EGuidFormats::Digits).Left(8));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCharacterLookFormatTest,
	"Mattekar.UI.PreWorld.CharacterLooks.Format",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCharacterLookFormatTest::RunTest(const FString&)
{
	const FAcCharacterLook Look = MakeLook(GAcTestCharacter, TEXT("Asheron \u00C9 \"the\" Tester"));
	const FString Text = AcCharacterLooks::Encode(Look);
	FAcCharacterLook Read;
	TestTrue(TEXT("a record reads back"), AcCharacterLooks::Decode(Text, GAcTestCharacter, Read));
	TestTrue(TEXT("unchanged"), IsSameRecord(Look, Read));

	FAcCharacterLook Nowhere = Look;
	Nowhere.Place = FAcCharacterPlace();
	Nowhere.Look.Held.Reset();
	TestTrue(TEXT("a record with no place and empty hands reads back"),
		AcCharacterLooks::Decode(AcCharacterLooks::Encode(Nowhere), GAcTestCharacter, Read) &&
		IsSameRecord(Nowhere, Read));

	// As the builds before #10133 wrote it.
	TestTrue(TEXT("an older build's file still reads"), AcCharacterLooks::Decode(TEXT(
		"{\"version\":1,\"character\":\"0x5000000A\",\"name\":\"Older\",\"level\":12,\"heritage\":1,\"gender\":2,"
		"\"last_played\":1766485805,\"place\":{\"cell\":\"0xA9B40019\",\"x\":84,\"y\":7.1,\"z\":94.005,\"dungeon\":false,"
		"\"name\":\"Holtburg\"},\"body\":{\"setup\":\"0x0200004E\",\"weenie\":1,\"scale\":1,\"palette\":\"0x0400007E\","
		"\"subpalettes\":[[\"0x04001FE3\",192,64]],\"textures\":[[16,\"0x05000001\",\"0x05000002\"]],"
		"\"parts\":[[9,\"0x010004D6\"]]},\"held\":[]}"), GAcTestCharacter, Read) &&
		Read.Name == TEXT("Older") && Read.Place.Name == TEXT("Holtburg") && Read.Look.Body.PartChanges.Num() == 1);

	const auto Refuses = [this, &Read](const TCHAR* What, const FString& Damaged)
	{
		Read = MakeLook(1, TEXT("Left over"));
		TestFalse(What, AcCharacterLooks::Decode(Damaged, GAcTestCharacter, Read));
		TestTrue(TEXT("and leaves nothing behind"), Read.Name.IsEmpty() && Read.Look.Body.SetupId == 0u);
	};
	const auto Changed = [this, &Text](const TCHAR* From, const TCHAR* To)
	{
		const FString Result = Text.Replace(From, To, ESearchCase::CaseSensitive);
		TestNotEqual(TEXT("the damage is really there"), Result, Text);
		return Result;
	};
	Refuses(TEXT("a newer version is no record"), Changed(TEXT("\"version\":1"), TEXT("\"version\":2")));
	Refuses(TEXT("another character's file is no record"), Changed(TEXT("0x5000000A"), TEXT("0x5000000B")));
	Refuses(TEXT("a wrong type is refused"), Changed(TEXT("\"level\":126"), TEXT("\"level\":\"126\"")));
	Refuses(TEXT("a palette range past the palette is refused"), Changed(TEXT(",192,64]"), TEXT(",2000,64]")));
	Refuses(TEXT("a part past the last index is refused"), Changed(TEXT("[9,\"0x010004D6\"]"), TEXT("[999,\"0x010004D6\"]")));
	Refuses(TEXT("a malformed id is refused"), Changed(TEXT("0x010004D6"), TEXT("0x01000ZD6")));
	Refuses(TEXT("a missing field is refused"), Changed(TEXT("\"body\""), TEXT("\"torso\"")));
	Refuses(TEXT("an empty file is refused"), FString());
	Refuses(TEXT("something else's JSON is refused"), TEXT("[1,2,3]"));
	for (int32 Length = 1; Length < Text.Len(); Length += 37)
	{
		if (AcCharacterLooks::Decode(Text.Left(Length), GAcTestCharacter, Read))
		{
			AddError(FString::Printf(TEXT("a file cut off after %d characters read as a record"), Length));
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCharacterLookLastPlayedTest,
	"Mattekar.UI.PreWorld.CharacterLooks.LastPlayed",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCharacterLookLastPlayedTest::RunTest(const FString&)
{
	const FDateTime Now(2026, 12, 24, 12, 0, 0);
	const TPair<FTimespan, const TCHAR*> Cases[] = {
		{FTimespan::FromMinutes(-10.0), TEXT("Just now")},
		{FTimespan::FromSeconds(90.0), TEXT("Just now")},
		{FTimespan::FromMinutes(59.0), TEXT("59 min")},
		{FTimespan::FromMinutes(61.0), TEXT("1 hr")},
		{FTimespan::FromHours(25.0), TEXT("Yesterday")},
		{FTimespan::FromDays(29.0), TEXT("29 days")},
	};
	for (const TPair<FTimespan, const TCHAR*>& Case : Cases)
	{
		TestEqual(Case.Value, AcCharacterLooks::DescribeLastPlayed(Now - Case.Key, Now).ToString(), FString(Case.Value));
	}
	TestFalse(TEXT("older ones give the date"),
		AcCharacterLooks::DescribeLastPlayed(Now - FTimespan::FromDays(60.0), Now).ToString().Contains(TEXT("days")));
	TestTrue(TEXT("never: nothing"), AcCharacterLooks::DescribeLastPlayed(FDateTime(0), Now).IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCharacterLookStoreTest,
	"Mattekar.UI.PreWorld.CharacterLooks.Store",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCharacterLookStoreTest::RunTest(const FString&)
{
	const FString Scratch = MakeScratch();
	ON_SCOPE_EXIT
	{
		IFileManager::Get().DeleteDirectory(*Scratch, false, true);
	};
	const FString First = FPaths::Combine(Scratch, TEXT("v1-first"));
	const FString Second = FPaths::Combine(Scratch, TEXT("v1-second"));
	TestTrue(TEXT("each server and account has its own folder"),
		AcCharacterLooks::Directory(TEXT("v1-first")) != AcCharacterLooks::Directory(TEXT("v1-second")));
	TestEqual(TEXT("a folder that is not there holds nothing"), AcCharacterLooks::LoadAll(First).Num(), 0);

	// The same character id on two servers.
	const FAcCharacterLook Here = MakeLook(GAcTestCharacter, TEXT("Here"));
	const FAcCharacterLook There = MakeLook(GAcTestCharacter, TEXT("There"));
	TestTrue(TEXT("written on the first server"), AcCharacterLooks::Write(First, Here).bSaved);
	TestTrue(TEXT("written on the second"), AcCharacterLooks::Write(Second, There).bSaved);
	const TMap<uint32, FAcCharacterLook> OnFirst = AcCharacterLooks::LoadAll(First);
	const TMap<uint32, FAcCharacterLook> OnSecond = AcCharacterLooks::LoadAll(Second);
	TestTrue(TEXT("the first server's character is its own"),
		OnFirst.Num() == 1 && IsSameRecord(OnFirst.FindChecked(GAcTestCharacter), Here));
	TestTrue(TEXT("the second server's too"),
		OnSecond.Num() == 1 && IsSameRecord(OnSecond.FindChecked(GAcTestCharacter), There));

	// Damage to one record costs that record only.
	const uint32 Other = GAcTestCharacter + 1;
	const uint32 Oversized = GAcTestCharacter + 2;
	TestTrue(TEXT("a second character"), AcCharacterLooks::Write(First, MakeLook(Other, TEXT("Other"))).bSaved);
	TestTrue(TEXT("damaged"), FFileHelper::SaveStringToFile(TEXT("{\"version\":1,"),
		*AcCharacterLooks::FilePath(First, GAcTestCharacter)));
	TArray<uint8> Large;
	Large.Init(' ', static_cast<int32>(AcCharacterLooks::MaximumFileBytes) + 1);
	TestTrue(TEXT("oversized"), FFileHelper::SaveArrayToFile(Large, *AcCharacterLooks::FilePath(First, Oversized)));
	const TMap<uint32, FAcCharacterLook> Damaged = AcCharacterLooks::LoadAll(First);
	TestTrue(TEXT("only the whole record reads"), Damaged.Num() == 1 && Damaged.Contains(Other));

	// A deleted character's record goes, so its id starts with none when another character gets it.
	const FString Unrelated = FPaths::Combine(First, TEXT("notes.json"));
	TestTrue(TEXT("a file that is no record"), FFileHelper::SaveStringToFile(TEXT("{}"), *Unrelated));
	AcCharacterLooks::DeleteOthers(First, {GAcTestCharacter});
	TestFalse(TEXT("the character gone from the roster is forgotten"),
		IFileManager::Get().FileExists(*AcCharacterLooks::FilePath(First, Other)));
	TestTrue(TEXT("one still on it is kept"),
		IFileManager::Get().FileExists(*AcCharacterLooks::FilePath(First, GAcTestCharacter)));
	TestTrue(TEXT("other files are left alone"), IFileManager::Get().FileExists(*Unrelated));
	TestTrue(TEXT("so is the other server"), IFileManager::Get().FileExists(
		*AcCharacterLooks::FilePath(Second, GAcTestCharacter)));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCharacterLookRecorderTest,
	"Mattekar.UI.PreWorld.CharacterLooks.Recorder",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCharacterLookRecorderTest::RunTest(const FString&)
{
	const FString Scratch = MakeScratch();
	ON_SCOPE_EXIT
	{
		IFileManager::Get().DeleteDirectory(*Scratch, false, true);
	};
	constexpr double Settle = FAcCharacterLookRecorder::SettleSeconds;
	constexpr double Refresh = FAcCharacterLookRecorder::RefreshSeconds;
	FAcCharacterLookRecorder Recorder;
	const auto Observe = [&Recorder](int32 Level, double Now, const TCHAR* Place = TEXT("Holtburg"))
	{
		FAcCharacterLook Look = MakeLook(GAcTestCharacter, TEXT("Tester"));
		Look.Look.Level = Level;
		Look.Place.Name = Place;
		return Recorder.Observe(MoveTemp(Look), Now);
	};
	const auto Saved = [&Recorder, &Scratch]()
	{
		Recorder.Finish();
		return AcCharacterLooks::LoadAll(Scratch).FindRef(GAcTestCharacter);
	};

	TestFalse(TEXT("nothing is recorded before a character enters"), Observe(1, 0.0));
	Recorder.Begin(Scratch);
	TestFalse(TEXT("not on arrival"), Observe(1, 0.0));
	TestFalse(TEXT("nor while gear still arrives"), Observe(2, Settle - 1.0));
	TestFalse(TEXT("which starts the wait again"), Observe(2, Settle + 1.0));
	TestTrue(TEXT("leaving nothing on disk"), Saved().Name.IsEmpty());
	TestTrue(TEXT("once it stands still, it is written"), Observe(2, 2.0 * Settle));
	TestEqual(TEXT("as it is"), Saved().Look.Level, 2);

	double Now = 2.0 * Settle;
	TestFalse(TEXT("walking about writes nothing"), Observe(2, Now + 60.0, TEXT("Shoushi")));
	TestTrue(TEXT("until the place is due"), Observe(2, Now + Refresh, TEXT("Shoushi")));
	TestEqual(TEXT("with the new place"), Saved().Place.Name, FString(TEXT("Shoushi")));

	Now += Refresh + 1.0;
	TestFalse(TEXT("a change waits"), Observe(3, Now));
	TestTrue(TEXT("and is then written"), Observe(3, Now + Settle));
	TestEqual(TEXT("once, as it settled"), Saved().Look.Level, 3);

	FAcCharacterLook Between = MakeLook(GAcTestCharacter, TEXT("Tester"));
	Between.Look.Level = 4;
	Between.Place = FAcCharacterPlace();
	Recorder.Observe(MoveTemp(Between), Now + Settle + 1.0);
	TestTrue(TEXT("leaving writes at once"), Recorder.End());
	const FAcCharacterLook Left = Saved();
	TestEqual(TEXT("with a change that had not settled"), Left.Look.Level, 4);
	TestEqual(TEXT("and the last place known, portal space being none"), Left.Place.Name, FString(TEXT("Holtburg")));
	TestFalse(TEXT("leaving twice writes once"), Recorder.End());

	Recorder.Begin(Scratch);
	Observe(5, 0.0);
	TestFalse(TEXT("leaving before the gear arrived writes nothing"), Recorder.End());
	TestEqual(TEXT("and keeps the older record"), Saved().Look.Level, 4);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCharacterLookNameTest,
	"Mattekar.UI.PreWorld.CharacterLooks.SameName",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCharacterLookNameTest::RunTest(const FString& Parameters)
{
	TestTrue(TEXT("made here, then an administrator's on the roster"),
		AcCharacterLooks::IsSameName(TEXT("Aldwen Marsh"), TEXT("+Aldwen Marsh")));
	TestTrue(TEXT("and the other way"), AcCharacterLooks::IsSameName(TEXT("+Aldwen Marsh"), TEXT("Aldwen Marsh")));
	TestFalse(TEXT("another name on a reused id"), AcCharacterLooks::IsSameName(TEXT("+Aldwen Marsh"), TEXT("Aldwen")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCharacterLookPlaceTest,
	"Mattekar.UI.PreWorld.CharacterLooks.Place",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCharacterLookPlaceTest::RunTest(const FString&)
{
	FAcCharacterPlace Place;
	TestTrue(TEXT("no place has no words"), AcCharacterLooks::DescribePlace(Place).IsEmpty());
	Place.CellId = 0xA9B40019u;
	Place.Local = FVector(84.0, 7.1, 94.0);
	// Holtburg's drop point, 42.1N 33.6E.
	TestEqual(TEXT("the wilderness has its coordinates"), AcCharacterLooks::DescribePlace(Place).ToString(),
		FString(TEXT("42.1N, 33.6E")));
	Place.Name = TEXT("Holtburg");
	TestEqual(TEXT("a town its name"), AcCharacterLooks::DescribePlace(Place).ToString(), Place.Name);
	Place.Name.Reset();
	Place.bDungeon = true;
	TestTrue(TEXT("an unnamed dungeon has no words"), AcCharacterLooks::DescribePlace(Place).IsEmpty());
	Place.Name = TEXT("Glenden Wood Dungeon");
	TestEqual(TEXT("a named one its name"), AcCharacterLooks::DescribePlace(Place).ToString(), Place.Name);
	return true;
}

struct FAcCharacterLookDomainTestAccess
{
	static void BeginBlockedLoad(UAcCharacterLookDomain& Domain, const FString& Scope, const FString& Directory,
		UE::Tasks::FTaskEvent& Gate, TArray<uint32> Roster)
	{
		Domain.ScopeOverrideForTest = Scope;
		Domain.DirectoryOverrideForTest = Directory;
		Domain.LoadedScope = Scope;
		Domain.bFilesRead = true;
		Domain.Loading = UE::Tasks::Launch(UE_SOURCE_LOCATION,
			[Directory, Roster = MoveTemp(Roster), Gate]() mutable
			{
				Gate.Wait();
				if (!Roster.IsEmpty())
				{
					AcCharacterLooks::DeleteOthers(Directory, Roster);
				}
				return AcCharacterLooks::LoadAll(Directory);
			}, UE::Tasks::ETaskPriority::BackgroundNormal);
	}

	static void WaitLoading(UAcCharacterLookDomain& Domain)
	{
		if (Domain.Loading.IsValid())
		{
			Domain.Loading.Wait();
		}
	}

	static void FinishRecorder(UAcCharacterLookDomain& Domain)
	{
		Domain.Recorder.Finish();
	}

	static void Use(UAcCharacterLookDomain& Domain, const FString& Scope, const FString& Directory)
	{
		Domain.ScopeOverrideForTest = Scope;
		Domain.DirectoryOverrideForTest = Directory;
	}

	static bool Observe(UAcCharacterLookDomain& Domain, const FAcCharacterLook& Look, double Now)
	{
		return Domain.FollowCharacter(Look.Look.CharacterId, 1, Now) && Domain.Observe(FAcCharacterLook(Look), Now);
	}

	static void Leave(UAcCharacterLookDomain& Domain)
	{
		Domain.EndRecording();
	}

	static void Prune(UAcCharacterLookDomain& Domain, TArray<uint32> Roster)
	{
		Domain.StartLoading(MoveTemp(Roster));
	}

	static int32 CountHeld(const UAcCharacterLookDomain& Domain)
	{
		return Domain.Looks.Num();
	}
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCharacterLookCreatedDuringLoadTest,
	"Mattekar.UI.PreWorld.CharacterLooks.CreatedSurvivesInitialLoad",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCharacterLookCreatedDuringLoadTest::RunTest(const FString&)
{
	const FString Scratch = MakeScratch();
	ON_SCOPE_EXIT
	{
		IFileManager::Get().DeleteDirectory(*Scratch, false, true);
	};
	FAcConsoleVariableOverride Switch;
	ON_SCOPE_EXIT { Switch.Restore(); };
	Switch.Apply(TEXT("ac.CharacterScreens"), TEXT("1"));

	const uint32 ExistingId = GAcTestCharacter;
	const uint32 DeletedId = GAcTestCharacter + 1;
	const uint32 CreatedId = GAcTestCharacter + 2;
	TestTrue(TEXT("existing character written"), AcCharacterLooks::Write(Scratch, MakeLook(ExistingId, TEXT("Existing"))).bSaved);
	TestTrue(TEXT("deleted character written"), AcCharacterLooks::Write(Scratch, MakeLook(DeletedId, TEXT("Deleted"))).bSaved);

	UAcCharacterLookDomain* Domain = NewObject<UAcCharacterLookDomain>(GetTransientPackage());
	UE::Tasks::FTaskEvent Gate(UE_SOURCE_LOCATION);
	FAcCharacterLookDomainTestAccess::BeginBlockedLoad(*Domain, TEXT("v1-test"), Scratch, Gate, {ExistingId});

	const FAcCharacterLook Created = MakeLook(CreatedId, TEXT("Newbie"));
	Domain->RememberCreated(Created);
	TestNotNull(TEXT("newly created look is visible in memory immediately"), Domain->FindLook(CreatedId, TEXT("Newbie")));
	TestFalse(TEXT("disk write waits until Loading and DeleteOthers finish"),
		IFileManager::Get().FileExists(*AcCharacterLooks::FilePath(Scratch, CreatedId)));

	Gate.Trigger();
	FAcCharacterLookDomainTestAccess::WaitLoading(*Domain);
	TestFalse(TEXT("load finishes"), Domain->IsLoading());
	FAcCharacterLookDomainTestAccess::FinishRecorder(*Domain);

	TestFalse(TEXT("deleted character was pruned by DeleteOthers"),
		IFileManager::Get().FileExists(*AcCharacterLooks::FilePath(Scratch, DeletedId)));
	TestTrue(TEXT("newly created look survived DeleteOthers and was saved to disk"),
		IFileManager::Get().FileExists(*AcCharacterLooks::FilePath(Scratch, CreatedId)));
	const TMap<uint32, FAcCharacterLook> OnDisk = AcCharacterLooks::LoadAll(Scratch);
	TestTrue(TEXT("both existing and newly created records load back from disk"),
		OnDisk.Contains(ExistingId) && OnDisk.Contains(CreatedId) &&
		IsSameRecord(OnDisk.FindChecked(CreatedId), Created));
	return true;
}

// #10133: the records are written whatever ac.CharacterScreens is, so they are there once it is on.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCharacterLookScreensOffTest,
	"Mattekar.UI.PreWorld.CharacterLooks.RecordedWithScreensOff",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCharacterLookScreensOffTest::RunTest(const FString&)
{
	using FAccess = FAcCharacterLookDomainTestAccess;
	const FString Scratch = MakeScratch();
	ON_SCOPE_EXIT
	{
		IFileManager::Get().DeleteDirectory(*Scratch, false, true);
	};
	FAcConsoleVariableOverride Switch;
	ON_SCOPE_EXIT { Switch.Restore(); };
	Switch.Apply(TEXT("ac.CharacterScreens"), TEXT("0"));
	const uint32 EarlierId = GAcTestCharacter + 1;
	const uint32 DeletedId = GAcTestCharacter + 2;
	const uint32 CreatedId = GAcTestCharacter + 3;
	AcCharacterLooks::Write(Scratch, MakeLook(EarlierId, TEXT("Earlier")));
	AcCharacterLooks::Write(Scratch, MakeLook(DeletedId, TEXT("Deleted")));
	const auto IsOnDisk = [&Scratch](uint32 Id)
	{
		return IFileManager::Get().FileExists(*AcCharacterLooks::FilePath(Scratch, Id));
	};

	UAcCharacterLookDomain* Domain = NewObject<UAcCharacterLookDomain>(GetTransientPackage());
	FAccess::Use(*Domain, TEXT("v1-test"), Scratch);
	FAcCharacterLook Played = MakeLook(GAcTestCharacter, TEXT("Played"));
	constexpr double Settle = FAcCharacterLookRecorder::SettleSeconds;
	FAccess::Observe(*Domain, Played, 0.0);
	TestEqual(TEXT("screens off: the saved looks are not read"), FAccess::CountHeld(*Domain), 0);
	TestTrue(TEXT("a roster that has not arrived deletes nothing"), IsOnDisk(EarlierId) && IsOnDisk(DeletedId));
	FAccess::Prune(*Domain, {GAcTestCharacter, EarlierId, CreatedId});
	FAccess::WaitLoading(*Domain);
	TestTrue(TEXT("a deleted character's record goes, the others stay"), IsOnDisk(EarlierId) && !IsOnDisk(DeletedId));
	TestTrue(TEXT("the look is recorded"), FAccess::Observe(*Domain, Played, Settle));
	Played.Look.Level = 127;
	FAccess::Observe(*Domain, Played, Settle + 1.0);
	FAccess::Leave(*Domain);
	Domain->RememberCreated(MakeLook(CreatedId, TEXT("Created")));
	TestNull(TEXT("nothing answers with the screens off"), Domain->FindLook(GAcTestCharacter, TEXT("Played")));
	TestFalse(TEXT("or waits for them"), Domain->IsLoading());

	const uint32 Revision = Domain->GetRevision();
	Switch.Apply(TEXT("ac.CharacterScreens"), TEXT("1"));
	TestTrue(TEXT("switched on in the same session, they are read"), Domain->IsLoading());
	FAccess::WaitLoading(*Domain);
	const FAcCharacterLook* Found = Domain->FindLook(GAcTestCharacter, TEXT("Played"));
	TestTrue(TEXT("the character stands as they left"), Found && IsSameRecord(*Found, Played));
	TestNotNull(TEXT("so does one from an earlier session"), Domain->FindLook(EarlierId, TEXT("Earlier")));
	TestNotNull(TEXT("and one just made"), Domain->FindLook(CreatedId, TEXT("Created")));
	TestNotEqual(TEXT("and the screens are told"), Domain->GetRevision(), Revision);
	Switch.Apply(TEXT("ac.CharacterScreens"), TEXT("0"));
	TestNull(TEXT("off again, nothing answers"), Domain->FindLook(GAcTestCharacter, TEXT("Played")));
	Switch.Apply(TEXT("ac.CharacterScreens"), TEXT("1"));
	TestNotNull(TEXT("on again, it does at once"), Domain->FindLook(GAcTestCharacter, TEXT("Played")));

	// The next start of the game, with nothing in memory.
	Domain->GetRevision();
	FAccess::FinishRecorder(*Domain);
	Domain->GetRevision();
	FAccess::FinishRecorder(*Domain);
	const TMap<uint32, FAcCharacterLook> OnDisk = AcCharacterLooks::LoadAll(Scratch);
	const FAcCharacterLook* Saved = OnDisk.Find(GAcTestCharacter);
	TestTrue(TEXT("and it is on disk"), Saved && IsSameRecord(*Saved, Played));
	TestTrue(TEXT("with the one just made"), OnDisk.Contains(CreatedId));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCharacterLookFirstSelectionTest,
	"Mattekar.UI.PreWorld.CharacterLooks.FirstSelection",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCharacterLookFirstSelectionTest::RunTest(const FString&)
{
	const auto MakeChar = [](uint32 Id, const TCHAR* Name, bool bDeleted = false, uint32 Greyed = 0u)
	{
		FAcNativeCharacter Character;
		Character.Id = Id;
		Character.Name = Name;
		Character.bDeleted = bDeleted;
		Character.GreyedSeconds = Greyed;
		return Character;
	};
	const TArray<FAcNativeCharacter> Roster = {
		MakeChar(0x50000001u, TEXT("Aldric")),
		MakeChar(0x50000002u, TEXT("+Zarek")),
		MakeChar(0x50000003u, TEXT("Mina")),
	};

	TMap<uint32, FAcCharacterLook> Looks;
	TestEqual(TEXT("no records: fallback"), UAcCharacterLookDomain::SelectLastPlayedCharacterId(Looks, Roster), 0u);

	FAcCharacterLook NeverPlayedLook = MakeLook(0x50000002u, TEXT("Zarek"));
	NeverPlayedLook.LastPlayedUtc = AcCharacterLooks::NeverPlayed;
	Looks.Add(0x50000002u, NeverPlayedLook);
	TestEqual(TEXT("never played: fallback"), UAcCharacterLookDomain::SelectLastPlayedCharacterId(Looks, Roster), 0u);

	FAcCharacterLook FirstLook = MakeLook(0x50000001u, TEXT("Aldric"));
	FirstLook.LastPlayedUtc = FDateTime(2026, 12, 20, 10, 0, 0);
	FAcCharacterLook SecondLook = MakeLook(0x50000002u, TEXT("Zarek"));
	SecondLook.LastPlayedUtc = FDateTime(2026, 12, 25, 10, 0, 0);
	Looks.Add(0x50000001u, FirstLook);
	Looks.Add(0x50000002u, SecondLook);
	TestEqual(TEXT("last played not first (with admin prefix): picks last played"),
		UAcCharacterLookDomain::SelectLastPlayedCharacterId(Looks, Roster), 0x50000002u);

	// Reused id with another name does not match.
	Looks[0x50000002u].Name = TEXT("SomeoneElse");
	TestEqual(TEXT("mismatched name falls back to next played"),
		UAcCharacterLookDomain::SelectLastPlayedCharacterId(Looks, Roster), 0x50000001u);
	Looks[0x50000002u].Name = TEXT("Zarek");

	// Deleted or greyed last played character falls back to the next played eligible character.
	TArray<FAcNativeCharacter> WithDeleted = Roster;
	WithDeleted[1].bDeleted = true;
	TestEqual(TEXT("last played deleted: picks next eligible played"),
		UAcCharacterLookDomain::SelectLastPlayedCharacterId(Looks, WithDeleted), 0x50000001u);

	TArray<FAcNativeCharacter> WithGreyed = Roster;
	WithGreyed[1].GreyedSeconds = 300u;
	TestEqual(TEXT("last played greyed: picks next eligible played"),
		UAcCharacterLookDomain::SelectLastPlayedCharacterId(Looks, WithGreyed), 0x50000001u);

	// Last played deleted and no other played record: returns 0 (first eligible fallback).
	Looks.Remove(0x50000001u);
	TestEqual(TEXT("last played deleted with no other record: fallback"),
		UAcCharacterLookDomain::SelectLastPlayedCharacterId(Looks, WithDeleted), 0u);

	// With ac.CharacterScreens 0, FindLastPlayedCharacterId always returns 0 (retail-style first-selection rule).
	FAcConsoleVariableOverride Switch;
	ON_SCOPE_EXIT { Switch.Restore(); };
	Switch.Apply(TEXT("ac.CharacterScreens"), TEXT("0"));
	UAcCharacterLookDomain* Domain = NewObject<UAcCharacterLookDomain>();
	TestEqual(TEXT("switch off: returns 0"), Domain->FindLastPlayedCharacterId(Roster), 0u);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
