#include "MattekarContentBootstrap.h"
#include "MattekarContentBootstrapFiles.h"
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

#include "Misc/ScopeExit.h"
#include <filesystem>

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
	const FString Root = FPaths::ConvertRelativePathToFull(FPaths::Combine(
		FPaths::ProjectSavedDir(), TEXT("Automation"), TEXT("LongLocalPath"),
		FGuid::NewGuid().ToString(EGuidFormats::Digits)));
	FString Directory = Root;
	// On an ordinary checkout, exercise a parent between the unprefixed directory
	// creation limit (MAX_PATH - 12) and the platform file's MAX_PATH prefix threshold.
	const int32 ParentPadding = MAX_PATH - 8 - Root.Len() - 1;
	if (ParentPadding > 0)
	{
		Directory /= FString::ChrN(ParentPadding, TEXT('d'));
	}
	do
	{
		Directory /= FString::ChrN(60, TEXT('d'));
	} while (Directory.Len() < MAX_PATH);
	const FString Path = FPaths::Combine(Directory, TEXT("payload.bin"));
	const FString Expected = TEXT("Mattekar Local artifact past MAX_PATH");
	TArray<uint8> ExpectedBytes;
	ExpectedBytes.Append(reinterpret_cast<const uint8*>(TCHAR_TO_ANSI(*Expected)), Expected.Len());

	// Stage and remove the fixture with an explicit native prefix, independently
	// of the conversion in the accepted-byte loader under test.
	FString NativeRoot = Root;
	NativeRoot.ReplaceInline(TEXT("/"), TEXT("\\"));
	const FString ExtendedRoot = NativeRoot.StartsWith(TEXT("\\\\"))
		? TEXT("\\\\?\\UNC\\") + NativeRoot.Mid(2)
		: TEXT("\\\\?\\") + NativeRoot;
	FString NestedDirectory = Directory.Mid(Root.Len());
	NestedDirectory.ReplaceInline(TEXT("/"), TEXT("\\"));
	const std::filesystem::path FixtureRoot(*ExtendedRoot);
	const FScopedNoLongPathOptIn NoOptIn;
	ON_SCOPE_EXIT
	{
		std::error_code CleanupError;
		std::filesystem::remove_all(FixtureRoot, CleanupError);
		TestTrue(TEXT("the fixture is removed"), !CleanupError);
	};
	std::error_code CreateError;
	const FString ExtendedDirectory = ExtendedRoot + NestedDirectory;
	const bool bCreated = std::filesystem::create_directories(std::filesystem::path(*ExtendedDirectory), CreateError);
	if (!TestTrue(FString::Printf(TEXT("the fixture directory is created (error %d)"), CreateError.value()), bCreated) ||
		!TestTrue(TEXT("the fixture is written"), FFileHelper::SaveArrayToFile(ExpectedBytes, *Path)))
	{
		return false;
	}
	TestTrue(TEXT("the fixture path passes MAX_PATH"), Path.Len() > MAX_PATH);

	TArray<uint8> Bytes;
	FString Error;
	if (NoOptIn.IsEffective())
	{
		FString Unprefixed = Path;
		Unprefixed.ReplaceInline(TEXT("/"), TEXT("\\"));
		TestTrue(TEXT("without the opt-in an unprefixed path past MAX_PATH fails"),
			GetFileAttributesW(*Unprefixed) == INVALID_FILE_ATTRIBUTES);
	}
	else
	{
		AddInfo(TEXT("this process's long-path opt-in could not be cleared; the read ran with it"));
	}
	const uint64 ExpectedSize = static_cast<uint64>(ExpectedBytes.Num());
	const FString ExpectedHash = TEXT("b204b5d7c1dcaf315dbaca07c9a1da1a27566de58eee20e72af0bb5399e2ef04");
	const bool bLoaded = FMattekarContentBootstrap::LoadLooseArtifactForTesting(
		Path, ExpectedSize, ExpectedHash, 1024, Bytes, Error);
	TestTrue(FString::Printf(TEXT("the accepted-byte loader reads the long path (%s)"), *Error), bLoaded);
	TestEqual(TEXT("the loader returns the exact bytes"), Bytes, ExpectedBytes);

	const FString ExtendedPayload = ExtendedDirectory + TEXT("\\payload.bin");
	const HANDLE Payload = CreateFileW(*ExtendedPayload, FILE_READ_ATTRIBUTES,
		FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (!TestTrue(TEXT("the fixture payload opens for the containment checks"), Payload != INVALID_HANDLE_VALUE))
	{
		return false;
	}
	ON_SCOPE_EXIT { CloseHandle(Payload); };

	// A local volume's GUID supplies a second spelling without mapping a drive for the test.
	TArray<TCHAR> VolumePath;
	VolumePath.SetNumUninitialized(32768);
	const DWORD VolumePathLength = GetFinalPathNameByHandleW(
		Payload, VolumePath.GetData(), VolumePath.Num(), FILE_NAME_NORMALIZED | VOLUME_NAME_GUID);
	if (VolumePathLength > 0 && VolumePathLength < static_cast<DWORD>(VolumePath.Num()))
	{
		const FString AliasPath(static_cast<int32>(VolumePathLength), VolumePath.GetData());
		const FString AliasRoot = FPaths::GetPath(AliasPath);
		Error.Reset();
		Bytes.Reset();
		const bool bAliasLoaded = MattekarContentBootstrapPrivate::LoadVerifiedLooseArtifact(
			AliasRoot, AliasPath, ExpectedSize, ExpectedHash, 1024, Bytes, Error);
		TestTrue(FString::Printf(TEXT("the accepted-byte loader reads through a volume alias (%s)"), *Error), bAliasLoaded);
		TestEqual(TEXT("the alias returns the exact bytes"), Bytes, ExpectedBytes);
		Error.Reset();
		const bool bLockContained = MattekarContentBootstrapPrivate::ValidateLockHandle(AliasRoot, AliasPath, Payload, Error);
		TestTrue(FString::Printf(TEXT("the install lease accepts an aliased root (%s)"), *Error), bLockContained);
	}
	else
	{
		AddInfo(TEXT("the fixture volume has no available GUID path; the explicit volume-alias check was skipped"));
	}

	// A similarly named sibling has the same path prefix up to the directory boundary.
	const bool bSiblingCreated = std::filesystem::create_directory(
		std::filesystem::path(*ExtendedDirectory.LeftChop(1)), CreateError);
	if (!TestTrue(TEXT("the sibling trust root is created"), bSiblingCreated))
	{
		return false;
	}
	Error.Reset();
	Bytes.Reset();
	TestFalse(TEXT("a sibling with the same path prefix cannot read the payload"),
		MattekarContentBootstrapPrivate::LoadVerifiedLooseArtifact(
			Directory.LeftChop(1), Path, ExpectedSize, ExpectedHash, 1024, Bytes, Error));
	TestTrue(TEXT("the sibling receives no payload bytes"), Bytes.IsEmpty());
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
