#include "Util/AcAtomicFile.h"

#include "AcJournalPageStore.h"
#include "AcMapMarker.h"
#include "AcMapPoi.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/PlatformMisc.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/ScopeExit.h"
#include "Misc/Paths.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace
{
	TArray<uint8> AtomicFileTestBytes(const TCHAR* Text)
	{
		const FTCHARToUTF8 Utf8(Text);
		return TArray<uint8>(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length());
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
	TestFalse(TEXT("no temporary after a new write"), Files.FileExists(*Temporary));

	TestTrue(TEXT("existing file is replaced"),
		AcUtil::AcWriteFileAtomically(Path, AtomicFileTestBytes(TEXT("second, longer"))) ==
			EAcAtomicWriteResult::Written);
	TestEqual(TEXT("replacement holds the new bytes"),
		AtomicFileTestRead(Path), FString(TEXT("second, longer")));
	TestFalse(TEXT("no temporary after a replace"), Files.FileExists(*Temporary));

	// A regular file where a parent directory should be. Windows CreateDirectoryW reports
	// ERROR_ALREADY_EXISTS for it, so the refusal can surface at the directory or write step.
	const FString Blocked = FPaths::Combine(Path, TEXT("child.json"));
	TestTrue(TEXT("a path beneath a regular file is refused"),
		AcUtil::AcWriteFileAtomically(Blocked, AtomicFileTestBytes(TEXT("x"))) !=
			EAcAtomicWriteResult::Written);
	TestEqual(TEXT("the blocking file is untouched"),
		AtomicFileTestRead(Path), FString(TEXT("second, longer")));

	// A directory squatting on the temporary name: the write step fails.
	TestTrue(TEXT("temporary name occupied"), Files.CreateDirectory(*Temporary));
	TestTrue(TEXT("an unopenable temporary reports the write step"),
		AcUtil::AcWriteFileAtomically(Path, AtomicFileTestBytes(TEXT("third"))) ==
			EAcAtomicWriteResult::WriteFailed);
	TestEqual(TEXT("a failed write keeps the existing file"),
		AtomicFileTestRead(Path), FString(TEXT("second, longer")));
	Files.DeleteDirectory(*Temporary);

#if PLATFORM_WINDOWS
	// MoveFileExW refuses to replace a read-only destination: the publish step fails.
	TestTrue(TEXT("destination marked read-only"), Files.SetReadOnly(*Path, true));
	TestTrue(TEXT("a refused rename reports the publish step"),
		AcUtil::AcWriteFileAtomically(Path, AtomicFileTestBytes(TEXT("fourth"))) ==
			EAcAtomicWriteResult::PublishFailed);
	TestEqual(TEXT("a failed publish keeps the existing file"),
		AtomicFileTestRead(Path), FString(TEXT("second, longer")));
	TestFalse(TEXT("a failed publish removes its temporary"), Files.FileExists(*Temporary));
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
		FPaths::AutomationTransientDir(), TEXT("AtomicRelative"), FGuid::NewGuid().ToString(EGuidFormats::Digits)));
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
	TestFalse(TEXT("the temporary was consumed"), FPaths::FileExists(Destination + TEXT(".tmp")));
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
	TestFalse(TEXT("no journal temporary remains"), FPaths::FileExists(Path + TEXT(".tmp")));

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
	TestFalse(TEXT("no marker temporary remains"), FPaths::FileExists(Path + TEXT(".tmp")));

	FAcMapMarkerStore Reader;
	Reader.Load(Diagnostic);
	const FAcMapMarkerRecord* Loaded = Reader.Find(Id);
	TestTrue(TEXT("marker round-trips"), Loaded != nullptr && Loaded->Name == TEXT("Atomic marker"));

	TestTrue(TEXT("marker primary corrupted"), FFileHelper::SaveStringToFile(TEXT("{"), *Path));
	FAcMapMarkerStore Recovered;
	Recovered.Load(Diagnostic);
	TestTrue(TEXT("corrupt markers recover from .lkg"), Recovered.Find(Id) != nullptr);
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
	TestFalse(TEXT("no POI temporary remains"), FPaths::FileExists(Path + TEXT(".tmp")));

	FAcMapPoiStore Reader;
	Reader.Load(Diagnostic);
	TestTrue(TEXT("user POI round-trips"), HasUserPoi(Reader, Id));

	TestTrue(TEXT("POI primary corrupted"), FFileHelper::SaveStringToFile(TEXT("{"), *Path));
	FAcMapPoiStore Recovered;
	Recovered.Load(Diagnostic);
	TestTrue(TEXT("corrupt user POIs recover from .lkg"), HasUserPoi(Recovered, Id));
	TestTrue(TEXT("POI diagnostic reports the recovery"), Diagnostic.Contains(TEXT("recovered")));
	return true;
}

#endif
