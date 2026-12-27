#include "Util/AcAtomicFile.h"
#include "AcTestScratch.h"

#include "AcJournalPageStore.h"
#include "AcMapMarker.h"
#include "AcMapPoi.h"
#include "AcUiModelTestAccess.h"
#include "Async/Async.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProcess.h"
#include "MattekarMapSubsystem.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/ScopeExit.h"
#include "Misc/Paths.h"
#include "Util/AcExclusiveFileLockForTests.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace
{
	TArray<uint8> AtomicFileTestBytes(const TCHAR* Text)
	{
		const FTCHARToUTF8 Utf8(Text);
		return TArray<uint8>(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length());
	}

	bool HasTemporaries(const FString& Destination)
	{
		TArray<FString> Found;
		IFileManager::Get().FindFiles(Found, *FPaths::Combine(FPaths::GetPath(Destination),
			FPaths::GetCleanFilename(Destination) + TEXT("*.tmp")), true, false);
		return !Found.IsEmpty();
	}

	FString AtomicFileTestRead(const FString& Path)
	{
		FString Text;
		FFileHelper::LoadFileToString(Text, *Path);
		return Text;
	}

	// Points the account-scoped stores at a throwaway scope for one test, then removes its files
	// and restores the process environment.
	class FAtomicFileTestAccount
	{
	public:
		FAtomicFileTestAccount()
			: Previous(FPlatformMisc::GetEnvironmentVariable(TEXT("MATTEKAR_ACCOUNT_SCOPE")))
		{
			FPlatformMisc::SetEnvironmentVar(TEXT("MATTEKAR_ACCOUNT_SCOPE"), Token);
			IFileManager::Get().DeleteDirectory(*Directory(), false, true);
		}
		~FAtomicFileTestAccount()
		{
			IFileManager::Get().DeleteDirectory(*Directory(), false, true);
			FPlatformMisc::SetEnvironmentVar(TEXT("MATTEKAR_ACCOUNT_SCOPE"), *Previous);
		}
		static FString Directory()
		{
			return FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Mattekar"), TEXT("Accounts"),
				Token);
		}

	private:
		static constexpr const TCHAR* Token = TEXT("v1-00000000a70f11e5");
		FString Previous;
	};

	bool HasUserPoi(const FAcMapPoiStore& Store, const FString& Id)
	{
		return Store.GetEffectiveRecords().ContainsByPredicate([&Id](const FAcMapPoiRecord& Record)
		{
			return Record.Id == Id && Record.Origin == EAcMapPoiOrigin::User;
		});
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcAtomicFileWriteTest,
	"Mattekar.Util.AtomicFile.Write",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcAtomicFileWriteTest::RunTest(const FString&)
{
	using AcUtil::EAcAtomicWriteResult;
	IPlatformFile& Files = FPlatformFileManager::Get().GetPlatformFile();
	const FString Directory = FPaths::Combine(
		FPaths::ProjectSavedDir(), TEXT("AtomicFileTests"));
	IFileManager::Get().DeleteDirectory(*Directory, false, true);
	const FString Path = FPaths::Combine(Directory, TEXT("nested"), TEXT("document.json"));
	const FString Temporary = Path + TEXT(".tmp");

	TestTrue(TEXT("new file in a missing directory is written"),
		AcUtil::AcWriteFileAtomically(Path, AtomicFileTestBytes(TEXT("first"))) ==
			EAcAtomicWriteResult::Written);
	TestEqual(TEXT("new file holds the bytes"), AtomicFileTestRead(Path), FString(TEXT("first")));
	TestFalse(TEXT("no temporary after a new write"), HasTemporaries(Path));

	TestTrue(TEXT("existing file is replaced"),
		AcUtil::AcWriteFileAtomically(Path, AtomicFileTestBytes(TEXT("second, longer"))) ==
			EAcAtomicWriteResult::Written);
	TestEqual(TEXT("replacement holds the new bytes"),
		AtomicFileTestRead(Path), FString(TEXT("second, longer")));
	TestFalse(TEXT("no temporary after a replace"), HasTemporaries(Path));

	// A regular file where a parent directory should be. Windows CreateDirectoryW reports
	// ERROR_ALREADY_EXISTS for it, so the refusal can surface at the directory or write step.
	const FString Blocked = FPaths::Combine(Path, TEXT("child.json"));
	TestTrue(TEXT("a path beneath a regular file is refused"),
		AcUtil::AcWriteFileAtomically(Blocked, AtomicFileTestBytes(TEXT("x"))) !=
			EAcAtomicWriteResult::Written);
	TestEqual(TEXT("the blocking file is untouched"),
		AtomicFileTestRead(Path), FString(TEXT("second, longer")));

	// #9059: a leftover Path.tmp an earlier (perhaps elevated) run could not remove no longer blocks saves:
	// each write uses a temporary of its own.
	TestTrue(TEXT("leftover temporary written"), FFileHelper::SaveStringToFile(TEXT("stale"), *Temporary));
	TestTrue(TEXT("leftover temporary made read-only"), Files.SetReadOnly(*Temporary, true));
	TestTrue(TEXT("a leftover temporary does not block the write"),
		AcUtil::AcWriteFileAtomically(Path, AtomicFileTestBytes(TEXT("third"))) ==
			EAcAtomicWriteResult::Written);
	TestEqual(TEXT("the write reaches the destination"), AtomicFileTestRead(Path), FString(TEXT("third")));
	Files.SetReadOnly(*Temporary, false);
	Files.DeleteFile(*Temporary);
	TestTrue(TEXT("restore the earlier bytes"),
		AcUtil::AcWriteFileAtomically(Path, AtomicFileTestBytes(TEXT("second, longer"))) ==
			EAcAtomicWriteResult::Written);

#if PLATFORM_WINDOWS
	// MoveFileExW refuses to replace a read-only destination: the publish step fails.
	TestTrue(TEXT("destination marked read-only"), Files.SetReadOnly(*Path, true));
	TestTrue(TEXT("a refused rename reports the publish step"),
		AcUtil::AcWriteFileAtomically(Path, AtomicFileTestBytes(TEXT("fourth"))) ==
			EAcAtomicWriteResult::PublishFailed);
	TestEqual(TEXT("a failed publish keeps the existing file"),
		AtomicFileTestRead(Path), FString(TEXT("second, longer")));
	TestFalse(TEXT("a failed publish removes its temporary"), HasTemporaries(Path));
	Files.SetReadOnly(*Path, false);
#endif

	IFileManager::Get().DeleteDirectory(*Directory, false, true);
	return true;
}


// #7777: a long relative spelling must not reach Win32's rename before its dot segments collapse.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcAtomicFileRelativePathTest,
	"Mattekar.Util.AtomicFile.LongRelativePath",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcAtomicFileRelativePathTest::RunTest(const FString&)
{
	const FString Directory = FPaths::ConvertRelativePathToFull(FPaths::Combine(
		AcTestScratch::Dir(), TEXT("AtomicRelative"), FGuid::NewGuid().ToString(EGuidFormats::Digits)));
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Directory, false, true); };
	const FString Destination = FPaths::Combine(Directory, TEXT("document.json"));
	FString Relative = Destination;
	if (!TestTrue(TEXT("the fixture has a relative spelling"),
		FPaths::MakePathRelativeTo(Relative, *FPaths::ConvertRelativePathToFull(TEXT("./")))))
	{
		return false;
	}
	while (Relative.Len() < 300)
	{
		Relative = TEXT("./") + Relative;
	}
	TestTrue(TEXT("the long spelling remains relative"), FPaths::IsRelative(Relative));
	TestEqual(TEXT("its absolute spelling is the fixture"), FPaths::ConvertRelativePathToFull(Relative), Destination);
	TestTrue(TEXT("a long relative path writes"),
		AcUtil::AcWriteFileAtomically(Relative, AtomicFileTestBytes(TEXT("first"))) == AcUtil::EAcAtomicWriteResult::Written);
	TestEqual(TEXT("the normalized destination holds the bytes"), AtomicFileTestRead(Destination), FString(TEXT("first")));
	TestTrue(TEXT("a long relative path replaces atomically"),
		AcUtil::AcWriteFileAtomically(Relative, AtomicFileTestBytes(TEXT("replacement"))) == AcUtil::EAcAtomicWriteResult::Written);
	TestEqual(TEXT("the replacement reaches the same destination"), AtomicFileTestRead(Destination), FString(TEXT("replacement")));
	TestFalse(TEXT("the temporary was consumed"), HasTemporaries(Destination));
	return true;
}

// The three stores that publish through the helper: each save reaches disk with its `.lkg`
// companion, a fresh store reads it back, and a corrupt primary recovers from the companion.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcAtomicFileJournalStoreTest,
	"Mattekar.Util.AtomicFile.JournalStore",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcAtomicFileJournalStoreTest::RunTest(const FString&)
{
	const FAtomicFileTestAccount Account;
	const uint32 PlayerIid = 0x50000016u;
	FString Diagnostic;
	FAcJournalPageStore Writer;
	TArray<FAcJournalPageValue> Pages;
	TestTrue(TEXT("journal loads writable in the test scope"),
		Writer.Load(PlayerIid, Pages, Diagnostic) && Writer.IsWritable() && Pages.Num() == 1);
	if (Pages.Num() != 1) return false;
	Pages[0].Title = TEXT("Atomic journal");
	TestTrue(TEXT("journal saves"), Writer.Save(Pages, Diagnostic));
	const FString Path = Writer.GetPath();
	TestTrue(TEXT("journal lives in the test scope"),
		Path.StartsWith(FAtomicFileTestAccount::Directory()));
	TestTrue(TEXT("journal recovery companion written"), FPaths::FileExists(Path + TEXT(".lkg")));
	TestFalse(TEXT("no journal temporary remains"), HasTemporaries(Path));

	FAcJournalPageStore Reader;
	TArray<FAcJournalPageValue> Loaded;
	Reader.Load(PlayerIid, Loaded, Diagnostic);
	TestTrue(TEXT("journal page round-trips"),
		Loaded.Num() == 1 && Loaded[0].Title == TEXT("Atomic journal"));

	TestTrue(TEXT("journal primary corrupted"), FFileHelper::SaveStringToFile(TEXT("{"), *Path));
	FAcJournalPageStore Recovered;
	Loaded.Reset();
	Recovered.Load(PlayerIid, Loaded, Diagnostic);
	TestTrue(TEXT("corrupt journal recovers from .lkg"),
		Loaded.Num() == 1 && Loaded[0].Title == TEXT("Atomic journal") && Recovered.IsWritable());
	TestTrue(TEXT("journal diagnostic reports the recovery"), Diagnostic.Contains(TEXT("recovered")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcAtomicFileMarkerStoreTest,
	"Mattekar.Util.AtomicFile.MarkerStore",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcAtomicFileMarkerStoreTest::RunTest(const FString&)
{
	const FAtomicFileTestAccount Account;
	FString Diagnostic;
	FAcMapMarkerStore Writer;
	TestTrue(TEXT("markers load writable in the test scope"),
		Writer.Load(Diagnostic) && Writer.IsWritable());
	FString Id;
	TestTrue(TEXT("marker is created"), Writer.Create(12.3, -45.6, TEXT("Atomic marker"),
		FString(), TEXT("pin"), TEXT("gold"), Id, Diagnostic));
	const FString Path = Writer.GetPath();
	TestTrue(TEXT("markers live in the test scope"),
		Path.StartsWith(FAtomicFileTestAccount::Directory()));
	TestTrue(TEXT("marker recovery companion written"), FPaths::FileExists(Path + TEXT(".lkg")));
	TestFalse(TEXT("no marker temporary remains"), HasTemporaries(Path));

	FAcMapMarkerStore Reader;
	Reader.Load(Diagnostic);
	const FAcMapMarkerRecord* Loaded = Reader.Find(Id);
	TestTrue(TEXT("marker round-trips"), Loaded != nullptr && Loaded->Name == TEXT("Atomic marker"));

	TestTrue(TEXT("marker primary corrupted"), FFileHelper::SaveStringToFile(TEXT("{"), *Path));
	FAcMapMarkerStore Recovered;
	Recovered.Load(Diagnostic);
	TestTrue(TEXT("corrupt markers recover from .lkg and stay writable"),
		Recovered.Find(Id) != nullptr && Recovered.IsWritable());
	TestTrue(TEXT("marker diagnostic reports the recovery"), Diagnostic.Contains(TEXT("recovered")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcAtomicFilePoiStoreTest,
	"Mattekar.Util.AtomicFile.PoiStore",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcAtomicFilePoiStoreTest::RunTest(const FString&)
{
	const FAtomicFileTestAccount Account;
	const FString Id = TEXT("user:landmark:atomic_test");
	const FString Source = FPaths::Combine(FAtomicFileTestAccount::Directory(), TEXT("import.json"));
	TestTrue(TEXT("import source written"), FFileHelper::SaveStringToFile(FString::Printf(
		TEXT("{\"schema\": 1, \"records\": [{\"id\": \"%s\", \"category\": \"landmark\", ")
		TEXT("\"name\": \"Atomic POI\", \"icon\": \"star\", \"east_west\": 12.3, ")
		TEXT("\"north_south\": -45.6}]}"), *Id), *Source));
	FString Diagnostic;
	FAcMapPoiStore Writer;
	TestTrue(TEXT("POIs load writable in the test scope"),
		Writer.Load(Diagnostic) && Writer.IsUserWritable());
	TestTrue(TEXT("POI import is saved"), Writer.ImportUser(Source, true, true, Diagnostic));
	const FString Path = Writer.GetUserPath();
	TestTrue(TEXT("user POIs live in the test scope"),
		Path.StartsWith(FAtomicFileTestAccount::Directory()));
	TestTrue(TEXT("POI recovery companion written"), FPaths::FileExists(Path + TEXT(".lkg")));
	TestFalse(TEXT("no POI temporary remains"), HasTemporaries(Path));

	FAcMapPoiStore Reader;
	Reader.Load(Diagnostic);
	TestTrue(TEXT("user POI round-trips"), HasUserPoi(Reader, Id));

	TestTrue(TEXT("POI primary corrupted"), FFileHelper::SaveStringToFile(TEXT("{"), *Path));
	FAcMapPoiStore Recovered;
	Recovered.Load(Diagnostic);
	TestTrue(TEXT("corrupt user POIs recover from .lkg and stay writable"),
		HasUserPoi(Recovered, Id) && Recovered.IsUserWritable());
	TestTrue(TEXT("POI diagnostic reports the recovery"), Diagnostic.Contains(TEXT("recovered")));
	return true;
}

#if PLATFORM_WINDOWS
// #9059: markers and user POIs that exist but cannot be read (antivirus holding them, an ACL) with no
// recovery copy must not be taken for "none" and then overwritten by the next edit.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcAtomicFileUnreadableStoresTest,
	"Mattekar.Util.AtomicFile.UnreadableStoresAreNotOverwritten",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcAtomicFileUnreadableStoresTest::RunTest(const FString&)
{
	const FAtomicFileTestAccount Account;
	FString Diagnostic;
	FAcMapMarkerStore Writer;
	Writer.Load(Diagnostic);
	FString Id;
	TestTrue(TEXT("a marker is saved"), Writer.Create(1.0, 2.0, TEXT("Kept marker"),
		FString(), TEXT("pin"), TEXT("gold"), Id, Diagnostic));
	const FString MarkerPath = Writer.GetPath();
	IFileManager::Get().Delete(*(MarkerPath + TEXT(".lkg")));
	const FString MarkersBefore = AtomicFileTestRead(MarkerPath);

	const FString PoiId = TEXT("user:landmark:kept_test");
	const FString Source = FPaths::Combine(FAtomicFileTestAccount::Directory(), TEXT("import.json"));
	FFileHelper::SaveStringToFile(FString::Printf(
		TEXT("{\"schema\": 1, \"records\": [{\"id\": \"%s\", \"category\": \"landmark\", ")
		TEXT("\"name\": \"Kept POI\", \"icon\": \"star\", \"east_west\": 1.0, ")
		TEXT("\"north_south\": 2.0}]}"), *PoiId), *Source);
	FAcMapPoiStore PoiWriter;
	PoiWriter.Load(Diagnostic);
	TestTrue(TEXT("a user POI is saved"), PoiWriter.ImportUser(Source, true, true, Diagnostic));
	const FString PoiPath = PoiWriter.GetUserPath();
	IFileManager::Get().Delete(*(PoiPath + TEXT(".lkg")));
	const FString PoisBefore = AtomicFileTestRead(PoiPath);

	FAcMapMarkerStore Markers;
	FAcMapPoiStore Pois;
	{
		const FAcExclusiveFileLockForTests MarkerLock(MarkerPath);
		const FAcExclusiveFileLockForTests PoiLock(PoiPath);
		if (!TestTrue(TEXT("both files are held"), MarkerLock.IsLocked() && PoiLock.IsLocked()))
		{
			return false;
		}
		Markers.Load(Diagnostic);
		Pois.Load(Diagnostic);
	}
	TestFalse(TEXT("unreadable markers are read-only"), Markers.IsWritable());
	TestFalse(TEXT("unreadable user POIs are read-only"), Pois.IsUserWritable());
	FString NewId;
	TestFalse(TEXT("a new marker is refused"), Markers.Create(3.0, 4.0, TEXT("New"),
		FString(), TEXT("pin"), TEXT("gold"), NewId, Diagnostic));
	TestFalse(TEXT("a POI import is refused"), Pois.ImportUser(Source, true, true, Diagnostic));
	TestEqual(TEXT("markers.json is untouched"), AtomicFileTestRead(MarkerPath), MarkersBefore);
	TestEqual(TEXT("the user POI file is untouched"), AtomicFileTestRead(PoiPath), PoisBefore);

	TestTrue(TEXT("a reload after the lock clears reads the POIs"), Pois.ReloadUser(Diagnostic));
	TestTrue(TEXT("and saving is back on"), Pois.IsUserWritable() && HasUserPoi(Pois, PoiId));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcAtomicFileStaleRecoveryReadOnlyTest,
	"Mattekar.Util.AtomicFile.UnreadablePrimaryWithStaleLkgStaysReadOnly",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcAtomicFileStaleRecoveryReadOnlyTest::RunTest(const FString&)
{
	const FAtomicFileTestAccount Account;
	FString Diagnostic;

	// Markers: save first marker (updates both primary and .lkg), then save second marker with .lkg skipped so .lkg is stale.
	FAcMapMarkerStore MarkerWriter;
	MarkerWriter.Load(Diagnostic);
	FString FirstMarkerId;
	FString SecondMarkerId;
	TestTrue(TEXT("first marker saved"), MarkerWriter.Create(1.0, 2.0, TEXT("Older marker"),
		FString(), TEXT("pin"), TEXT("gold"), FirstMarkerId, Diagnostic));
	FAcMapMarkerStore::SkipNextRecoveryWriteForTesting();
	TestTrue(TEXT("second marker saved with stale .lkg"), MarkerWriter.Create(3.0, 4.0, TEXT("Newer marker"),
		FString(), TEXT("pin"), TEXT("gold"), SecondMarkerId, Diagnostic));
	const FString MarkerPath = MarkerWriter.GetPath();
	const FString MarkersBefore = AtomicFileTestRead(MarkerPath);

	// User POIs: save first POI (updates both primary and .lkg), snapshot .lkg, save second POI, restore stale .lkg.
	const FString FirstPoiId = TEXT("user:landmark:older_poi");
	const FString SecondPoiId = TEXT("user:landmark:newer_poi");
	const FString SourceOne = FPaths::Combine(FAtomicFileTestAccount::Directory(), TEXT("import_one.json"));
	const FString SourceTwo = FPaths::Combine(FAtomicFileTestAccount::Directory(), TEXT("import_two.json"));
	FFileHelper::SaveStringToFile(FString::Printf(
		TEXT("{\"schema\": 1, \"records\": [{\"id\": \"%s\", \"category\": \"landmark\", ")
		TEXT("\"name\": \"Older POI\", \"icon\": \"star\", \"east_west\": 1.0, ")
		TEXT("\"north_south\": 2.0}]}"), *FirstPoiId), *SourceOne);
	FFileHelper::SaveStringToFile(FString::Printf(
		TEXT("{\"schema\": 1, \"records\": [{\"id\": \"%s\", \"category\": \"landmark\", ")
		TEXT("\"name\": \"Newer POI\", \"icon\": \"star\", \"east_west\": 3.0, ")
		TEXT("\"north_south\": 4.0}]}"), *SecondPoiId), *SourceTwo);
	FAcMapPoiStore PoiWriter;
	PoiWriter.Load(Diagnostic);
	TestTrue(TEXT("first POI saved"), PoiWriter.ImportUser(SourceOne, true, true, Diagnostic));
	const FString PoiPath = PoiWriter.GetUserPath();
	const FString StalePoiLkg = AtomicFileTestRead(PoiPath + TEXT(".lkg"));
	TestTrue(TEXT("second POI merged into primary"), PoiWriter.ImportUser(SourceTwo, false, true, Diagnostic));
	TestTrue(TEXT("stale POI .lkg restored"), FFileHelper::SaveStringToFile(StalePoiLkg, *(PoiPath + TEXT(".lkg"))));
	const FString PoisBefore = AtomicFileTestRead(PoiPath);

	// Lock both primaries while .lkg files remain readable: stores display .lkg data but stay read-only.
	UGameInstance* GameInstance = NewObject<UGameInstance>(GEngine);
	UMattekarMapSubsystem* Map = NewObject<UMattekarMapSubsystem>(GameInstance);
	FAcUiModelTestAccess::PrepareMapSubsystem(*Map, FAtomicFileTestAccount::Directory());
	FAcMapMarkerStore Markers;
	FAcMapPoiStore Pois;
	{
		const FAcExclusiveFileLockForTests MarkerLock(MarkerPath);
		const FAcExclusiveFileLockForTests PoiLock(PoiPath);
		if (!TestTrue(TEXT("both primaries are held"), MarkerLock.IsLocked() && PoiLock.IsLocked()))
		{
			return false;
		}
		Markers.Load(Diagnostic);
		Pois.Load(Diagnostic);
		FAcUiModelTestAccess::ReloadMapStoresForAccountScope(*Map);
	}
	TestTrue(TEXT("stale .lkg marker is shown for display"), Markers.Find(FirstMarkerId) != nullptr);
	TestFalse(TEXT("unreadable marker primary disables writes even when .lkg loaded"), Markers.IsWritable());
	TestTrue(TEXT("marker store reports unreadable"), Markers.IsUnreadable());
	TestTrue(TEXT("stale .lkg POI is shown for display"), HasUserPoi(Pois, FirstPoiId));
	TestFalse(TEXT("unreadable POI primary disables writes even when .lkg loaded"), Pois.IsUserWritable());
	TestTrue(TEXT("POI store reports unreadable"), Pois.IsUserUnreadable());

	// Edits after the lock clears must not overwrite the newer primary with the stale .lkg state,
	// and the player learns once in plain words why their edit wasn't kept.
	FString ThirdMarkerId;
	TestFalse(TEXT("marker edit is refused while read-only"), Markers.Create(5.0, 6.0, TEXT("Dropped"),
		FString(), TEXT("pin"), TEXT("gold"), ThirdMarkerId, Diagnostic));
	TestFalse(TEXT("POI import is refused while read-only"), Pois.ImportUser(SourceOne, true, true, Diagnostic));
	TestFalse(TEXT("subsystem refuses first marker edit"),
		Map->CreatePersonalMarkerAtCoordinates(5.0, 6.0, TEXT("Dropped"), FString(), TEXT("pin"), TEXT("gold"),
			ThirdMarkerId, Diagnostic));
	TestTrue(TEXT("first refused marker edit tells player saving is off for this session"),
		Map->IsMarkerPlayerMessageWarning() && Map->GetMarkerPlayerMessage().Contains(TEXT("aren't being saved this session")));
	TestFalse(TEXT("subsystem refuses second marker edit"),
		Map->CreatePersonalMarkerAtCoordinates(5.0, 6.0, TEXT("Dropped2"), FString(), TEXT("pin"), TEXT("gold"),
			ThirdMarkerId, Diagnostic));
	TestEqual(TEXT("subsequent refused marker edit shows the short message"),
		Map->GetMarkerPlayerMessage(), FString(TEXT("Couldn't add the marker.")));
	TestFalse(TEXT("subsystem refuses first POI import"),
		Map->ImportPois(SourceOne, true, true, Diagnostic));
	TestTrue(TEXT("first refused POI edit tells player saving is off until reload"),
		Map->IsMarkerPlayerMessageWarning() && Map->GetMarkerPlayerMessage().Contains(TEXT("until you reload it")));
	TestEqual(TEXT("newer markers.json is untouched"), AtomicFileTestRead(MarkerPath), MarkersBefore);
	TestEqual(TEXT("newer user_pois.json is untouched"), AtomicFileTestRead(PoiPath), PoisBefore);

	// A brief lock released mid-retry does not turn saving off for the session.
	{
		TUniquePtr<FAcExclusiveFileLockForTests> BriefLock = MakeUnique<FAcExclusiveFileLockForTests>(MarkerPath);
		if (!TestTrue(TEXT("brief lock acquired"), BriefLock->IsLocked()))
		{
			return false;
		}
		TFuture<void> ReleaseTask = Async(EAsyncExecution::Thread, [Lock = MoveTemp(BriefLock)]() mutable
		{
			FPlatformProcess::Sleep(0.06f);
			Lock.Reset();
		});
		FAcMapMarkerStore Retried;
		Retried.Load(Diagnostic);
		ReleaseTask.Wait();
		TestTrue(TEXT("brief lock clears during read retry and stays writable"),
			Retried.IsWritable() && !Retried.IsUnreadable() && Retried.Find(SecondMarkerId) != nullptr);
	}

	TestTrue(TEXT("POI reload after lock clears restores newer data"), Pois.ReloadUser(Diagnostic));
	TestTrue(TEXT("POI saving is back on with newer POI"),
		Pois.IsUserWritable() && !Pois.IsUserUnreadable() && HasUserPoi(Pois, SecondPoiId));
	return true;
}
#endif

#endif
