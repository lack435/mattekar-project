#include "AcNativeDatDirectory.h"

#include "AcBridgeLog.h"
#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformMisc.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"
#include "Templates/Function.h"

#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"
#endif

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/ScopeExit.h"
#endif

#if WITH_EDITOR
static FAutoConsoleVariable CVarNativeDatDirectory(
	TEXT("ac.Native.DatDirectory"), TEXT(""),
	TEXT("Override the checkout DAT directory for native login testing in the editor."));
#endif

#if !WITH_EDITOR || WITH_DEV_AUTOMATION_TESTS
static FString ReadNativeDatRegistryPath(const TCHAR* Subkey, const TCHAR* ValueName)
{
#if PLATFORM_WINDOWS
	constexpr DWORD Flags = RRF_SUBKEY_WOW6432KEY | RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ;
	DWORD Size = 0;
	if (::RegGetValueW(HKEY_LOCAL_MACHINE, Subkey, ValueName, Flags, nullptr, nullptr, &Size) == ERROR_SUCCESS && Size)
	{
		TArray<TCHAR> Value;
		Value.SetNumUninitialized(static_cast<int32>(Size / sizeof(TCHAR) + 1));
		if (::RegGetValueW(HKEY_LOCAL_MACHINE, Subkey, ValueName, Flags, nullptr, Value.GetData(), &Size) == ERROR_SUCCESS)
		{
			return FString(Value.GetData()).TrimStartAndEnd();
		}
	}
#endif
	return {};
}

struct FAcInstalledDatDirectory
{
	FString Directory;
	const TCHAR* Source = nullptr;
};

static FString InstalledSettingsDirectory(const FString& ProjectDirectory, const FString& LocalAppData)
{
	FString Project = FPaths::ConvertRelativePathToFull(ProjectDirectory);
	FPaths::NormalizeDirectoryName(Project);
	const FString Game = FPaths::GetPath(Project);
	const FString Version = FPaths::GetPath(Game);
	const FString Versions = FPaths::GetPath(Version);
	if (FPaths::GetCleanFilename(Game).Equals(TEXT("game"), ESearchCase::IgnoreCase) &&
		FPaths::GetCleanFilename(Versions).Equals(TEXT("versions"), ESearchCase::IgnoreCase))
	{
		return FPaths::GetPath(Versions);
	}
	return LocalAppData.IsEmpty() ? FString() : LocalAppData / TEXT("Mattekar");
}

static FAcInstalledDatDirectory ResolveInstalledDatDirectory(const FString& SettingsDirectory,
	TFunctionRef<FString(const TCHAR*, const TCHAR*)> ReadRegistry = ReadNativeDatRegistryPath)
{
	FString Text;
	TSharedPtr<FJsonObject> Settings;
	FString Directory;
	if (!SettingsDirectory.IsEmpty() &&
		FFileHelper::LoadFileToString(Text, *(SettingsDirectory / TEXT("update.json"))) &&
		FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Settings) && Settings &&
		Settings->TryGetStringField(TEXT("dat"), Directory) && !Directory.TrimStartAndEnd().IsEmpty())
	{
		return { MoveTemp(Directory), TEXT("update.json (dat)") };
	}
	Directory = ReadRegistry(TEXT("SOFTWARE\\Decal\\Agent"), TEXT("PortalPath"));
	if (!Directory.IsEmpty())
	{
		return { MoveTemp(Directory), TEXT("Decal Agent (PortalPath)") };
	}
	// The retail InstallShield installer records the directory in its uninstall entry.
	Directory = ReadRegistry(TEXT("SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\")
		TEXT("{F0EE55BA-193D-4670-90C0-76E0E25F3A08}"), TEXT("InstallLocation"));
	if (!Directory.IsEmpty())
	{
		return { MoveTemp(Directory), TEXT("Asheron's Call install (InstallLocation)") };
	}
	return { TEXT("C:/Turbine/Asheron's Call"), TEXT("retail default") };
}
#endif

FString AcResolveNativeDatDirectory()
{
#if WITH_EDITOR
	const FString OverrideDirectory = CVarNativeDatDirectory->GetString();
	if (!OverrideDirectory.IsEmpty())
	{
		return FPaths::ConvertRelativePathToFull(OverrideDirectory);
	}
	return FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectDir(), TEXT("../dat")));
#else
	FAcInstalledDatDirectory Resolved = ResolveInstalledDatDirectory(InstalledSettingsDirectory(
		FPaths::ProjectDir(), FPlatformMisc::GetEnvironmentVariable(TEXT("LOCALAPPDATA"))));
	UE_LOG(LogAcUi, Log, TEXT("Native DAT directory from %s: %s"), Resolved.Source, *Resolved.Directory);
	return MoveTemp(Resolved.Directory);
#endif
}

TArray<FString> AcFindMissingNativeDats(const FString& Directory)
{
	// The native movement reader needs these two DATs to load terrain and physics.
	const TCHAR* Required[] = { TEXT("client_portal.dat"), TEXT("client_cell_1.dat") };
	TArray<FString> Missing;
	for (const TCHAR* FileName : Required)
	{
		if (!IFileManager::Get().FileExists(*FPaths::Combine(Directory, FileName)))
		{
			Missing.Emplace(FileName);
		}
	}
	return Missing;
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeDatDirectoryTest, "Mattekar.Lobby.Native.DatDirectory",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeDatDirectoryTest::RunTest(const FString&)
{
	const FString Fixture = FPaths::ProjectIntermediateDir() / TEXT("Automation") / FGuid::NewGuid().ToString();
	const FString SettingsDirectory = Fixture / TEXT("Mattekar");
	const FString SettingsPath = SettingsDirectory / TEXT("update.json");
	IFileManager& Files = IFileManager::Get();
	if (!TestTrue(TEXT("create temporary LocalAppData"), Files.MakeDirectory(*SettingsDirectory, true)))
	{
		return false;
	}
	ON_SCOPE_EXIT { Files.DeleteDirectory(*Fixture, false, true); };

	const FString SetupDirectory = Fixture / TEXT("Setup DATs");
	FString DecalDirectory = Fixture / TEXT("Decal DATs");
	FString InstallDirectory = Fixture / TEXT("Retail DATs");
	const auto ReadRegistry = [&DecalDirectory, &InstallDirectory](const TCHAR* Subkey, const TCHAR* ValueName)
	{
		if (FCString::Strcmp(Subkey, TEXT("SOFTWARE\\Decal\\Agent")) == 0 && FCString::Strcmp(ValueName, TEXT("PortalPath")) == 0)
		{
			return DecalDirectory;
		}
		if (FCString::Strcmp(Subkey, TEXT("SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\")
			TEXT("{F0EE55BA-193D-4670-90C0-76E0E25F3A08}")) == 0 && FCString::Strcmp(ValueName, TEXT("InstallLocation")) == 0)
		{
			return InstallDirectory;
		}
		return FString();
	};

	if (!TestTrue(TEXT("write the update settings"), FFileHelper::SaveStringToFile(
		FString::Printf(TEXT("{\"dat\":\"%s\"}"), *SetupDirectory), *SettingsPath)))
	{
		return false;
	}
	TestEqual(TEXT("Setup takes precedence over both registry entries"),
		ResolveInstalledDatDirectory(SettingsDirectory, ReadRegistry).Directory, SetupDirectory);
	TestEqual(TEXT("a side-by-side game reads the settings in its own install root"),
		InstalledSettingsDirectory(SettingsDirectory / TEXT("versions/2026.12.08.1/game/Mattekar/"), Fixture),
		FPaths::ConvertRelativePathToFull(SettingsDirectory));
	TestTrue(TEXT("remove the update settings"), Files.Delete(*SettingsPath));
	TestEqual(TEXT("Decal takes precedence over the retail install"),
		ResolveInstalledDatDirectory(SettingsDirectory, ReadRegistry).Directory, DecalDirectory);
	DecalDirectory.Reset();
	TestEqual(TEXT("the retail installer location is used when Decal has no path"),
		ResolveInstalledDatDirectory(SettingsDirectory, ReadRegistry).Directory, InstallDirectory);
	InstallDirectory.Reset();
	TestEqual(TEXT("the retail default is used when no path was recorded"),
		ResolveInstalledDatDirectory(SettingsDirectory, ReadRegistry).Directory, FString(TEXT("C:/Turbine/Asheron's Call")));

	const TArray<FString> MissingDats = AcFindMissingNativeDats(SetupDirectory);
	TestEqual(TEXT("a nonexistent folder is missing both DATs"), MissingDats.Num(), 2);
	TestTrue(TEXT("portal DAT is reported"), MissingDats.Contains(TEXT("client_portal.dat")));
	TestTrue(TEXT("cell DAT is reported"), MissingDats.Contains(TEXT("client_cell_1.dat")));
	if (!TestTrue(TEXT("create the DAT fixture"), Files.MakeDirectory(*SetupDirectory, true)) ||
		!TestTrue(TEXT("write the portal stand-in"),
			FFileHelper::SaveStringToFile(TEXT("fixture"), *(SetupDirectory / TEXT("client_portal.dat")))))
	{
		return false;
	}
	TestEqual(TEXT("a partial install reports the missing cell DAT"),
		FString::Join(AcFindMissingNativeDats(SetupDirectory), TEXT(", ")), FString(TEXT("client_cell_1.dat")));
	if (!TestTrue(TEXT("write the cell stand-in"),
		FFileHelper::SaveStringToFile(TEXT("fixture"), *(SetupDirectory / TEXT("client_cell_1.dat")))))
	{
		return false;
	}
	TestTrue(TEXT("both files satisfy the presence check"), AcFindMissingNativeDats(SetupDirectory).IsEmpty());
	return true;
}
#endif
