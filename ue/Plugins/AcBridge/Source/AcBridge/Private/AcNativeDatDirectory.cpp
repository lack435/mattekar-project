#include "AcNativeDatDirectory.h"

#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcLobbyDomain.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "HAL/CriticalSection.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformMisc.h"
#include "MattekarContentBootstrap.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"
#include "Misc/SecureHash.h"
#include "Serialization/JsonSerializer.h"
#include "Templates/Function.h"

#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"
#endif

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/OutputDevice.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/ScopeExit.h"
#endif

#if WITH_EDITOR
static FAutoConsoleVariable CVarNativeDatDirectory(
	TEXT("ac.Native.DatDirectory"), TEXT(""),
	TEXT("Override the checkout DAT directory for native login testing in the editor."));
#endif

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
	TFunctionRef<FString(const TCHAR*, const TCHAR*)> ReadRegistry = ReadNativeDatRegistryPath,
	const FString& FolderId = {});

/** What update.json says about DAT folders. */
struct FAcDatFolderSettings
{
	/** The single folder of an older Setup. */
	FString Directory;
	TArray<FAcNativeDatFolder> Folders;
	bool bHasFolders = false;
};

static FString NativeSettingsDirectory()
{
	const FString InstallRoot = FPlatformMisc::GetEnvironmentVariable(TEXT("MATTEKAR_INSTALL_ROOT"));
	return InstallRoot.IsEmpty() ? InstalledSettingsDirectory(
		FPaths::ProjectDir(), FPlatformMisc::GetEnvironmentVariable(TEXT("LOCALAPPDATA"))) : InstallRoot;
}

static TArray<FAcNativeDatFolder> ReadConfiguredDatFolders(const FJsonObject& Settings)
{
	TArray<FAcNativeDatFolder> Folders;
	FString Encoded;
	TArray<TSharedPtr<FJsonValue>> Rows;
	if (Settings.TryGetStringField(TEXT("dat_folders"), Encoded) &&
		FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Encoded), Rows))
	{
		for (const TSharedPtr<FJsonValue>& Value : Rows)
		{
			const TSharedPtr<FJsonObject>* Row = nullptr;
			FAcNativeDatFolder Folder;
			if (Value->TryGetObject(Row) && Row && *Row && (*Row)->TryGetStringField(TEXT("id"), Folder.Id) &&
				!Folder.Id.IsEmpty() && (*Row)->TryGetStringField(TEXT("path"), Folder.Directory) &&
				!Folder.Directory.IsEmpty() && !FPaths::IsRelative(Folder.Directory))
			{
				(*Row)->TryGetStringField(TEXT("name"), Folder.Name);
				Folders.Add(MoveTemp(Folder));
			}
		}
	}
	return Folders;
}

/**
 * The server list asks several times a frame (#10348), so an unchanged file is read once. Setup may rewrite it while the
 * game runs: its stamp is looked at on every call, and a file that can't be read has no folders, never those before it.
 */
static TSharedPtr<const FAcDatFolderSettings> ReadDatFolderSettings(const FString& SettingsDirectory)
{
	static FCriticalSection Mutex;
	static FString ReadPath;
	static FFileStatData ReadStat;
	static TSharedPtr<const FAcDatFolderSettings> Read;
	if (SettingsDirectory.IsEmpty())
	{
		return nullptr;
	}
	const FString Path = SettingsDirectory / TEXT("update.json");
	const FScopeLock Lock(&Mutex);
	// Before the text: a change in between is then seen by the next call.
	const FFileStatData Stat = IFileManager::Get().GetStatData(*Path);
	if (Read && Stat.bIsValid && ReadPath == Path && ReadStat.FileSize == Stat.FileSize &&
		ReadStat.ModificationTime == Stat.ModificationTime && ReadStat.CreationTime == Stat.CreationTime &&
		TUniquePtr<FArchive>(IFileManager::Get().CreateFileReader(*Path, FILEREAD_Silent)))
	{
		return Read;
	}
	Read.Reset();
	FString Text;
	TSharedPtr<FJsonObject> Json;
	if (!Stat.bIsValid || !FFileHelper::LoadFileToString(Text, *Path) ||
		!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Json) || !Json)
	{
		return nullptr;
	}
	const TSharedRef<FAcDatFolderSettings> Settings = MakeShared<FAcDatFolderSettings>();
	Json->TryGetStringField(TEXT("dat"), Settings->Directory);
	Settings->bHasFolders = Json->HasField(TEXT("dat_folders"));
	Settings->Folders = ReadConfiguredDatFolders(*Json);
	ReadPath = Path;
	ReadStat = Stat;
	Read = Settings;
	return Read;
}

/** Whether a folder's answer differs from the one before, so the log names each once. */
static bool IsNewAnswer(const FString& FolderId, const FAcInstalledDatDirectory& Resolved)
{
	static FCriticalSection Mutex;
	static TMap<FString, FString> Answers;
	const FString Answer = FString::Printf(TEXT("%s|%s"), Resolved.Source, *Resolved.Directory);
	const FScopeLock Lock(&Mutex);
	FString& Before = Answers.FindOrAdd(FolderId);
	if (Before.Equals(Answer, ESearchCase::CaseSensitive))
	{
		return false;
	}
	Before = Answer;
	return true;
}

static FAcInstalledDatDirectory ResolveInstalledDatDirectory(const FString& SettingsDirectory,
	TFunctionRef<FString(const TCHAR*, const TCHAR*)> ReadRegistry, const FString& FolderId)
{
	FString Directory;
	if (const TSharedPtr<const FAcDatFolderSettings> Settings = ReadDatFolderSettings(SettingsDirectory))
	{
		if (Settings->bHasFolders)
		{
			FString Legacy;
			const FString Wanted = FolderId.IsEmpty() ? TEXT("retail") : FolderId;
			for (const FAcNativeDatFolder& Folder : Settings->Folders)
			{
				if (Folder.Id.Equals(Wanted, ESearchCase::CaseSensitive))
				{
					return { Folder.Directory, TEXT("update.json (named DAT folder)") };
				}
				if (FolderId.IsEmpty() && Folder.Id.Equals(TEXT("legacy"), ESearchCase::CaseSensitive))
				{
					Legacy = Folder.Directory;
				}
			}
			return { MoveTemp(Legacy), TEXT("update.json (legacy DAT folder)") };
		}
		if (FolderId.IsEmpty() && !Settings->Directory.TrimStartAndEnd().IsEmpty())
		{
			return { Settings->Directory, TEXT("update.json (dat)") };
		}
	}
	if (!FolderId.IsEmpty())
	{
		return { {}, TEXT("update.json (missing DAT folder)") };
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

TArray<FAcNativeDatFolder> AcConfiguredDatFolders()
{
	const TSharedPtr<const FAcDatFolderSettings> Settings = ReadDatFolderSettings(NativeSettingsDirectory());
	return Settings ? Settings->Folders : TArray<FAcNativeDatFolder>();
}

FString AcResolveNativeDatDirectory(const FString& FolderId)
{
#if WITH_EDITOR
	if (FolderId.IsEmpty())
	{
		const FString OverrideDirectory = CVarNativeDatDirectory->GetString();
		if (!OverrideDirectory.IsEmpty())
		{
			return FPaths::ConvertRelativePathToFull(OverrideDirectory);
		}
		if (FPlatformMisc::GetEnvironmentVariable(TEXT("MATTEKAR_INSTALL_ROOT")).IsEmpty())
		{
			return FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectDir(), TEXT("../dat")));
		}
	}
#endif
	FAcInstalledDatDirectory Resolved = ResolveInstalledDatDirectory(NativeSettingsDirectory(),
		ReadNativeDatRegistryPath, FolderId);
	if (IsNewAnswer(FolderId, Resolved))
	{
		UE_LOG(LogAcUi, Log, TEXT("Native DAT directory from %s: %s"), Resolved.Source, *Resolved.Directory);
	}
	return MoveTemp(Resolved.Directory);
}

FString AcResolveSessionDatDirectory(const UAcBridgeSubsystem* Subsystem)
{
	if (const UAcLobbyDomain* Lobby = Subsystem ? Subsystem->GetDomain<UAcLobbyDomain>() : nullptr)
	{
		if (const FString* Directory = Lobby->FindNativeSessionDatDirectory())
		{
			return *Directory;
		}
	}
	const FString RetailDirectory = FPlatformMisc::GetEnvironmentVariable(TEXT("MATTEKAR_RETAIL_DAT_DIRECTORY"));
	if (!RetailDirectory.IsEmpty())
	{
		return RetailDirectory;
	}
	return AcResolveNativeDatDirectory();
}

FString AcResolveDatOverlaySourceKey(const FString& DatDirectory, const FString& FolderId)
{
	bool bHasSourceIndex = false;
	FString Key = FMattekarContentBootstrap::FindPreparedBaseSourceKey(DatDirectory, bHasSourceIndex);
	if (!Key.IsEmpty() || (!bHasSourceIndex && FolderId.IsEmpty()))
	{
		return Key;
	}
	// A developer can select a source before preparing Local. Keep its patches apart from legacy
	// patches and from a replacement of those DATs, without reading gigabytes at login.
	FString Stamp = FPaths::ConvertRelativePathToFull(DatDirectory);
	FPaths::NormalizeDirectoryName(Stamp);
	const TCHAR* Names[] = { TEXT("client_portal.dat"), TEXT("client_cell_1.dat"), TEXT("client_local_English.dat") };
	for (const TCHAR* Name : Names)
	{
		const FFileStatData Stat = IFileManager::Get().GetStatData(*(DatDirectory / Name));
		Stamp += FString::Printf(TEXT("|%lld|%lld"), Stat.FileSize, Stat.ModificationTime.GetTicks());
	}
	const FTCHARToUTF8 Bytes(*Stamp);
	return TEXT("unprepared-") + FMD5::HashBytes(reinterpret_cast<const uint8*>(Bytes.Get()), Bytes.Length());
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
	const FString LegacyFolder = FPaths::ConvertRelativePathToFull(Fixture / TEXT("existing custom"));
	const FString RetailFolder = FPaths::ConvertRelativePathToFull(Fixture / TEXT("retail"));
	TestTrue(TEXT("write settings with just the migrated custom folder"), FFileHelper::SaveStringToFile(
		FString::Printf(TEXT("{\"dat\":\"%s\",\"dat_folders\":\"[{\\\"id\\\":\\\"legacy\\\",\\\"path\\\":\\\"%s\\\"}]\"}"),
			*SetupDirectory, *LegacyFolder), *SettingsPath));
	TestEqual(TEXT("a custom migration retains its default"),
		ResolveInstalledDatDirectory(SettingsDirectory, ReadRegistry).Directory, LegacyFolder);
	TestTrue(TEXT("write retail alongside the migrated custom folder"), FFileHelper::SaveStringToFile(
		FString::Printf(TEXT("{\"dat\":\"%s\",\"dat_folders\":\"[{\\\"id\\\":\\\"legacy\\\",\\\"path\\\":\\\"%s\\\"},")
			TEXT("{\\\"id\\\":\\\"retail\\\",\\\"path\\\":\\\"%s\\\"}]\"}"),
			*SetupDirectory, *LegacyFolder, *RetailFolder), *SettingsPath));
	TestEqual(TEXT("the named retail entry wins over the old mirror and the custom entry"),
		ResolveInstalledDatDirectory(SettingsDirectory, ReadRegistry).Directory, RetailFolder);
	TestEqual(TEXT("an explicit custom assignment uses its path"),
		ResolveInstalledDatDirectory(SettingsDirectory, ReadRegistry, TEXT("legacy")).Directory, LegacyFolder);
	TestTrue(TEXT("an unresolved assignment can't fall back to retail"),
		ResolveInstalledDatDirectory(SettingsDirectory, ReadRegistry, TEXT("missing")).Directory.IsEmpty());
	{
		const TCHAR* RetailVariable = TEXT("MATTEKAR_RETAIL_DAT_DIRECTORY");
		const FString Before = FPlatformMisc::GetEnvironmentVariable(RetailVariable);
		ON_SCOPE_EXIT { FPlatformMisc::SetEnvironmentVar(RetailVariable, *Before); };
		FPlatformMisc::SetEnvironmentVar(RetailVariable, *LegacyFolder);
		TestEqual(TEXT("retail launcher chat paths use its assigned DAT directory"),
			AcResolveSessionDatDirectory(nullptr), LegacyFolder);
	}
	{
		// As the server list asks, every frame (#10348).
		struct FFolderLines final : public FOutputDevice
		{
			virtual void Serialize(const TCHAR* Text, ELogVerbosity::Type, const FName&) override
			{
				Lines += FCString::Strstr(Text, TEXT("Native DAT directory from")) ? 1 : 0;
			}
			int32 Lines = 0;
		};
		const TCHAR* RootVariable = TEXT("MATTEKAR_INSTALL_ROOT");
		const FString Before = FPlatformMisc::GetEnvironmentVariable(RootVariable);
		FFolderLines Log;
		GLog->FlushThreadedLogs();
		GLog->AddOutputDevice(&Log);
		ON_SCOPE_EXIT
		{
			GLog->RemoveOutputDevice(&Log);
			FPlatformMisc::SetEnvironmentVar(RootVariable, *Before);
		};
		FPlatformMisc::SetEnvironmentVar(RootVariable, *SettingsDirectory);
		const auto AskOften = [this, &Log](const TCHAR* What, const FString& FolderId, const FString& Expected, int32 Lines)
		{
			Log.Lines = 0;
			bool bSame = true;
			for (int32 Frame = 0; Frame < 100; ++Frame)
			{
				bSame &= AcResolveNativeDatDirectory(FolderId) == Expected;
			}
			GLog->FlushThreadedLogs();
			TestTrue(What, bSame);
			TestEqual(FString::Printf(TEXT("%s: lines in the log"), What), Log.Lines, Lines);
		};
		AskOften(TEXT("the default folder"), FString(), RetailFolder, 1);
		AskOften(TEXT("another server's folder"), TEXT("legacy"), LegacyFolder, 1);
		AskOften(TEXT("back to the default folder"), FString(), RetailFolder, 0);
		const FString MovedFolder = FPaths::ConvertRelativePathToFull(Fixture / TEXT("moved"));
		TestTrue(TEXT("move the server's folder while the game runs"), FFileHelper::SaveStringToFile(
			FString::Printf(TEXT("{\"dat_folders\":\"[{\\\"id\\\":\\\"legacy\\\",\\\"path\\\":\\\"%s\\\"}]\"}"), *MovedFolder),
			*SettingsPath));
		AskOften(TEXT("the folder it moved to"), TEXT("legacy"), MovedFolder, 1);
		{
			// Held open by a writer: neither its size nor its times change.
			const TUniquePtr<IFileHandle> Writer(IPlatformFile::GetPlatformPhysical().OpenWrite(*SettingsPath, true, false));
			if (TestTrue(TEXT("hold the settings open"), Writer.IsValid()))
			{
				TestTrue(TEXT("settings that can't be read name no folder, not the one before"), AcConfiguredDatFolders().IsEmpty());
			}
		}
		TestEqual(TEXT("the folders are back once they can be read"), AcConfiguredDatFolders().Num(), 1);
		TestTrue(TEXT("damage the settings"), FFileHelper::SaveStringToFile(FString(TEXT("{\"dat_folders\":")), *SettingsPath));
		TestTrue(TEXT("damaged settings name no folder, not the one before"), AcConfiguredDatFolders().IsEmpty());
		AskOften(TEXT("a server's folder in damaged settings"), TEXT("legacy"), FString(), 1);
	}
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
