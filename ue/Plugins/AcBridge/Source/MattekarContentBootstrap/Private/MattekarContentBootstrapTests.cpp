#include "MattekarContentBootstrap.h"
#include "MattekarContentBootstrapTypes.h"
#include "MattekarContentBootstrapValidation.h"

#include "HAL/PlatformFileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"

#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <Windows.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

#if WITH_DEV_AUTOMATION_TESTS && PLATFORM_WINDOWS

namespace
{
	// Clears this process's Windows long-path opt-in (the IsLongPathAwareProcess bit, PEB byte 3
	// bit 7, which RtlAreLongPathsEnabled reads) for its lifetime, so an opted-in machine behaves
	// like the default one, where an unprefixed path past MAX_PATH fails. Restored on scope exit.
	class FScopedNoLongPathOptIn final
	{
	public:
		FScopedNoLongPathOptIn()
		{
			const HMODULE Ntdll = GetModuleHandleW(L"ntdll.dll");
			using FGetPeb = void* (NTAPI*)();
			using FAreLongPathsEnabled = BOOLEAN (NTAPI*)();
			const FGetPeb GetPeb = Ntdll
				? reinterpret_cast<FGetPeb>(reinterpret_cast<void*>(GetProcAddress(Ntdll, "RtlGetCurrentPeb"))) : nullptr;
			AreLongPathsEnabled = Ntdll
				? reinterpret_cast<FAreLongPathsEnabled>(reinterpret_cast<void*>(GetProcAddress(Ntdll, "RtlAreLongPathsEnabled")))
				: nullptr;
			if (!GetPeb || !AreLongPathsEnabled)
			{
				return;
			}
			Flags = static_cast<uint8*>(GetPeb()) + 3;
			OriginalFlags = *Flags;
			*Flags = static_cast<uint8>(OriginalFlags & 0x7F);
		}

		~FScopedNoLongPathOptIn()
		{
			if (Flags)
			{
				*Flags = OriginalFlags;
			}
		}

		bool IsEffective() const
		{
			return Flags && AreLongPathsEnabled && !AreLongPathsEnabled();
		}

	private:
		uint8* Flags = nullptr;
		uint8 OriginalFlags = 0;
		BOOLEAN (NTAPI* AreLongPathsEnabled)() = nullptr;
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMattekarContentBootstrapLongLocalPathTest,
	"Mattekar.Distribution.LongLocalArtifactPath",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarContentBootstrapLongLocalPathTest::RunTest(const FString&)
{
	// Issue #1894: a Local set's deepest artifact paths pass MAX_PATH under an ordinary player
	// root, and the accepted-byte loader reads them with raw Win32 calls.
	IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
	const FString Root = FPaths::ConvertRelativePathToFull(FPaths::Combine(
		FPaths::ProjectSavedDir(), TEXT("Automation"), TEXT("LongLocalPath"),
		FGuid::NewGuid().ToString(EGuidFormats::Digits)));
	FString Directory = Root;
	while (Directory.Len() < 260)
	{
		Directory = FPaths::Combine(Directory, FString::ChrN(60, TEXT('d')));
	}
	const FString Path = FPaths::Combine(Directory, TEXT("payload.bin"));
	const FString Expected = TEXT("Mattekar Local artifact past MAX_PATH");
	TArray<uint8> ExpectedBytes;
	ExpectedBytes.Append(reinterpret_cast<const uint8*>(TCHAR_TO_ANSI(*Expected)), Expected.Len());
	if (!TestTrue(TEXT("the fixture directory is created"), PlatformFile.CreateDirectoryTree(*Directory)) ||
		!TestTrue(TEXT("the fixture is written"), FFileHelper::SaveArrayToFile(ExpectedBytes, *Path)))
	{
		PlatformFile.DeleteDirectoryRecursively(*Root);
		return false;
	}
	TestTrue(TEXT("the fixture path passes MAX_PATH"), Path.Len() > MAX_PATH);

	TArray<uint8> Bytes;
	FString Error;
	bool bLoaded = false;
	bool bOptInCleared = false;
	bool bUnprefixedFails = false;
	{
		const FScopedNoLongPathOptIn NoOptIn;
		bOptInCleared = NoOptIn.IsEffective();
		FString Unprefixed = Path;
		Unprefixed.ReplaceInline(TEXT("/"), TEXT("\\"));
		bUnprefixedFails = GetFileAttributesW(*Unprefixed) == INVALID_FILE_ATTRIBUTES;
		bLoaded = FMattekarContentBootstrap::LoadLooseArtifactForTesting(
			Path, static_cast<uint64>(ExpectedBytes.Num()),
			TEXT("b204b5d7c1dcaf315dbaca07c9a1da1a27566de58eee20e72af0bb5399e2ef04"),
			1024, Bytes, Error);
	}
	if (bOptInCleared)
	{
		TestTrue(TEXT("without the opt-in an unprefixed path past MAX_PATH fails"), bUnprefixedFails);
	}
	else
	{
		AddInfo(TEXT("this process's long-path opt-in could not be cleared; the read ran with it"));
	}
	TestTrue(FString::Printf(TEXT("the accepted-byte loader reads the long path (%s)"), *Error), bLoaded);
	TestEqual(TEXT("the loader returns the exact bytes"), Bytes, ExpectedBytes);
	TestTrue(TEXT("the fixture is removed"), PlatformFile.DeleteDirectoryRecursively(*Root));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMattekarContentBootstrapRetiredAncestryTest,
	"Mattekar.Distribution.RetiredAncestryTerminal",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarContentBootstrapRetiredAncestryTest::RunTest(const FString&)
{
	// Issue #2643: activation retires every set older than the backup and leaves that node's own
	// active record as History/<id>-<generation>.retired.json. The walk ends there; a missing,
	// corrupt or misnamed terminal still rejects, and a cycle is rejected before the terminal.
	// The record is tools/rendition/active_record_v1.py's canonical bytes for content b..b, gen 2.
	static const TCHAR* const RetiredRecord = TEXT(R"({
  "active_checksum": "c0629085a079ec1fc8ae16ec3d741d0933ea321e36ed13a7f8af3d5415819f71",
  "commit_generation": 2,
  "content_id": "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb",
  "install_record_path": "Sets/bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb/install.json",
  "install_record_sha256": "cccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccc",
  "pack_id": "classic-dat-local",
  "previous_content_id": null,
  "previous_generation": null,
  "record_version": 1,
  "schema": "mattekar.rendition-active.v1",
  "set_relative_path": "Sets/bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb"
}
)");
	IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
	const FString Root = FPaths::ConvertRelativePathToFull(FPaths::Combine(
		FPaths::ProjectSavedDir(), TEXT("Automation"), TEXT("RetiredAncestry"),
		FGuid::NewGuid().ToString(EGuidFormats::Digits)));
	const FString RetiredId = FString::ChrN(64, TEXT('b'));
	const FString TerminalPath = FPaths::Combine(Root, TEXT("History"),
		RetiredId + TEXT("-00000000000000000002.retired.json"));
	if (!TestTrue(TEXT("the fixture History directory is created"),
			PlatformFile.CreateDirectoryTree(*FPaths::Combine(Root, TEXT("History")))))
	{
		return false;
	}

	MattekarContentBootstrapPrivate::FActive Start;
	Start.PackId = TEXT("classic-dat-local");
	Start.ContentId = FString::ChrN(64, TEXT('a'));
	Start.Generation = 3;
	Start.bHasPrevious = true;
	Start.PreviousContentId = RetiredId;
	Start.PreviousGeneration = 2;
	FString Error;
	TestFalse(TEXT("a link with neither a pointer nor a terminal rejects"),
		MattekarContentBootstrapPrivate::ValidateAncestry(Root, Start, false, Error));

	TestTrue(TEXT("the terminal is written"), FFileHelper::SaveStringToFile(
		RetiredRecord, *TerminalPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM));
	Error.Reset();
	TestTrue(FString::Printf(TEXT("a valid Retired terminal ends the walk (%s)"), *Error),
		MattekarContentBootstrapPrivate::ValidateAncestry(Root, Start, false, Error));

	MattekarContentBootstrapPrivate::FActive Cycle = Start;
	Cycle.ContentId = RetiredId;
	Cycle.Generation = 3;
	TestFalse(TEXT("a cycle rejects before the terminal ends the walk"),
		MattekarContentBootstrapPrivate::ValidateAncestry(Root, Cycle, false, Error));

	MattekarContentBootstrapPrivate::FActive Misnamed = Start;
	Misnamed.PreviousGeneration = 1;
	TestTrue(TEXT("the misnamed terminal is written"), FFileHelper::SaveStringToFile(
		RetiredRecord, *FPaths::Combine(Root, TEXT("History"),
			RetiredId + TEXT("-00000000000000000001.retired.json")),
		FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM));
	TestFalse(TEXT("a terminal naming another generation rejects"),
		MattekarContentBootstrapPrivate::ValidateAncestry(Root, Misnamed, false, Error));

	TestTrue(TEXT("the terminal is corrupted"), FFileHelper::SaveStringToFile(
		TEXT("{}"), *TerminalPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM));
	TestFalse(TEXT("a corrupt terminal is never treated as retired"),
		MattekarContentBootstrapPrivate::ValidateAncestry(Root, Start, false, Error));

	TestTrue(TEXT("the fixture is removed"), PlatformFile.DeleteDirectoryRecursively(*Root));
	return true;
}

#endif
