#include "MattekarContentBootstrap.h"
#include "MattekarContentBootstrapFiles.h"
#include "MattekarContentBootstrapLog.h"
#include "MattekarContentBootstrapRecords.h"
#include "MattekarContentBootstrapSources.h"
#include "MattekarContentBootstrapTypes.h"
#include "MattekarContentBootstrapValidation.h"

#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "IPlatformFilePak.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"

#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <Windows.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

DEFINE_LOG_CATEGORY(LogMattekarContentBootstrap);

static FMattekarLocalBootstrapSnapshot Snapshot;
static bool bBootstrapAttempted = false;
static FString LocalSourceParent;
static FString InstalledBaseContentId;

#if PLATFORM_WINDOWS
static HANDLE ProcessLease = INVALID_HANDLE_VALUE;
static HANDLE BaseLease = INVALID_HANDLE_VALUE;
static TArray<HANDLE> MountedArtifactLeases;
static TArray<HANDLE> KeyedSlotLeases;
static TMap<FString, FMattekarLocalBootstrapSnapshot> KeyedSlotSnapshots;
#if WITH_EDITOR
// A dev checkout's Local is the legacy set the nightly reconcile writes. A custom DAT folder the
// dev tools prepared (tools/dev_custom_world.py) has a keyed slot beside it, listed in
// editor-sources.json; a session on that folder switches to the slot, and back to this set after.
static FString EditorSourceParent;
static FMattekarLocalBootstrapSnapshot EditorLegacySnapshot;
#endif
// Whether this process holds the Local lock exclusively (the activator: it may repair the
// active pointer) or joined the shared lease another running game already holds.
static bool bLocalLeaseExclusive = false;
// Games from one version folder share both install.lock files (multiboxing, #1778): they open
// them sharing read and write, so another game's handle never blocks theirs. An installer or
// activator still opens them with no sharing at all, which any game's handle refuses -- so
// installers and games stay mutually exclusive, and ADR 0047 retirement (a rename of the
// version folder) still fails while any game runs from it.
static constexpr DWORD GameLeaseShare = FILE_SHARE_READ | FILE_SHARE_WRITE;
// How long a game waits to join the shared Local lease while another game is still starting
// (it holds the lock exclusively until its Local set is mounted).
static constexpr double LocalLeaseJoinSeconds = 30.0;
#endif

static bool MountSet(const FString& SetRoot, const MattekarContentBootstrapPrivate::FInstall& Install, FString& OutError)
{
	// A cookless Local set carries zero containers: there is no pak to mount, so the Pak
	// platform file is only needed for a set that actually mounts one. Requiring it
	// unconditionally rejected cookless sets in the editor -game mirror, where the pak
	// layer is not in the platform-file chain before world load -- even though that path
	// never mounts anything. Decide cookless first, then gate the pak lookup on it.
	const bool bCookless = Install.Containers.Num() == 0;
	FPakPlatformFile* Pak = nullptr;
	const MattekarContentBootstrapPrivate::FArtifactRow* PakRow = nullptr;
	if (!bCookless)
	{
		IPlatformFile* Platform = FPlatformFileManager::Get().FindPlatformFile(
			FPakPlatformFile::GetTypeName());
		Pak = static_cast<FPakPlatformFile*>(Platform);
		if (!Pak)
		{
			OutError = TEXT("Pak platform file is unavailable before world load");
			return false;
		}
		PakRow = Install.Containers.FindByPredicate(
			[](const MattekarContentBootstrapPrivate::FArtifactRow& Row) { return Row.Name.EndsWith(TEXT(".pak")); });
	}
	TArray<HANDLE> HeldHandles;
#if PLATFORM_WINDOWS
	TArray<FString> LeasePaths = {
		FPaths::Combine(SetRoot, TEXT("install.json")),
		FPaths::Combine(SetRoot, TEXT("bootstrap.v1.bin")),
		FPaths::Combine(SetRoot, Install.Envelope.Name),
		FPaths::Combine(SetRoot, Install.Catalog.Name)};
	for (const MattekarContentBootstrapPrivate::FArtifactRow& Row : Install.Containers) { LeasePaths.Add(FPaths::Combine(SetRoot, Row.Name)); }
	for (const MattekarContentBootstrapPrivate::FArtifactRow& Row : Install.Loose) { LeasePaths.Add(FPaths::Combine(SetRoot, Row.Name)); }
	for (const FString& LeasePath : LeasePaths)
	{
		HANDLE Handle = INVALID_HANDLE_VALUE;
		if (!MattekarContentBootstrapPrivate::OpenContainedReadHandle(SetRoot, LeasePath, Handle, OutError))
		{
			for (HANDLE Held : HeldHandles) { CloseHandle(Held); }
			return false;
		}
		HeldHandles.Add(Handle);
	}
#endif
	// The loose corpora are leased above and served from the set root, so accept a
	// cookless set on the leases alone -- skip the mount and do not treat "not mounted"
	// as a failure. (bCookless is computed up front, where it gates the pak requirement.)
	const bool bMounted = !bCookless && PakRow && Pak->Mount(*FPaths::Combine(SetRoot, PakRow->Name), 100);
#if PLATFORM_WINDOWS
	if (bMounted || bCookless)
	{
		MountedArtifactLeases.Append(HeldHandles);
	}
	else
	{
		for (HANDLE Held : HeldHandles) { CloseHandle(Held); }
	}
#endif
	if (!bMounted && !bCookless)
	{
		OutError = TEXT("Local IoStore trio could not mount");
		return false;
	}
	return true;
}

static void UnmountSetAfterFailedBootstrap(const FString& SetRoot, const MattekarContentBootstrapPrivate::FInstall& Install)
{
#if PLATFORM_WINDOWS
	for (HANDLE Handle : MountedArtifactLeases) { CloseHandle(Handle); }
	MountedArtifactLeases.Reset();
#endif
	IPlatformFile* Platform = FPlatformFileManager::Get().FindPlatformFile(
		FPakPlatformFile::GetTypeName());
	FPakPlatformFile* Pak = static_cast<FPakPlatformFile*>(Platform);
	const MattekarContentBootstrapPrivate::FArtifactRow* PakRow = Install.Containers.FindByPredicate(
		[](const MattekarContentBootstrapPrivate::FArtifactRow& Row) { return Row.Name.EndsWith(TEXT(".pak")); });
	if (Pak && PakRow)
	{
		// FPakPlatformFile::Mount only publishes the pak after its IoStore mount also
		// succeeds. Unmount remains a defensive cleanup for a future engine path that
		// retains a partially opened container.
		Pak->Unmount(*FPaths::Combine(SetRoot, PakRow->Name));
	}
}

#if PLATFORM_WINDOWS
// Opens a lease lock file. Byte-range locks need only read access, so a lock file an elevated run left
// unwritable to this account is opened read-only rather than failing the mount (#9058). OutError tells
// an installer holding the file apart from a file this account cannot open at all.
static HANDLE OpenLeaseFile(const FString& Path, const TCHAR* Label, FString& OutError)
{
	const FString Win32Path = MattekarContentBootstrapPrivate::ToWin32Path(Path);
	constexpr DWORD Flags = FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT;
	HANDLE Handle = CreateFileW(*Win32Path, GENERIC_READ | GENERIC_WRITE, GameLeaseShare, nullptr, OPEN_ALWAYS, Flags, nullptr);
	DWORD Error = Handle == INVALID_HANDLE_VALUE ? GetLastError() : ERROR_SUCCESS;
	if (Error == ERROR_ACCESS_DENIED)
	{
		Handle = CreateFileW(*Win32Path, GENERIC_READ, GameLeaseShare, nullptr, OPEN_EXISTING, Flags, nullptr);
		Error = Handle == INVALID_HANDLE_VALUE ? GetLastError() : ERROR_SUCCESS;
		if (Handle != INVALID_HANDLE_VALUE)
		{
			UE_LOG(LogMattekarContentBootstrap, Warning, TEXT("%s is not writable by this account; using it read-only"), Label);
		}
	}
	if (Handle != INVALID_HANDLE_VALUE)
	{
		return Handle;
	}
	if (Error == ERROR_ACCESS_DENIED)
	{
		OutError = FString::Printf(TEXT("%s is not accessible to this account (an administrator run may own it); ")
			TEXT("run Mattekar Setup again without administrator"), Label);
	}
	else if (Error == ERROR_SHARING_VIOLATION || Error == ERROR_LOCK_VIOLATION)
	{
		OutError = FString::Printf(TEXT("%s could not open; installer may be active"), Label);
	}
	else
	{
		OutError = FString::Printf(TEXT("%s could not open (error %u)"), Label, static_cast<uint32>(Error));
	}
	return INVALID_HANDLE_VALUE;
}

// The Local lock: exclusive when no other game holds it (this process may then repair the
// active pointer), else a shared lease joined beside the running games (read-only use).
static bool AcquireLocalLease(const FString& TrustRoot, const FString& Path, FString& OutError)
{
	if (!MattekarContentBootstrapPrivate::ValidateNoReparseTree(TrustRoot, FPaths::GetPath(Path), OutError)) { return false; }
	ProcessLease = OpenLeaseFile(Path, TEXT("install.lock"), OutError);
	if (ProcessLease == INVALID_HANDLE_VALUE)
	{
		return false;
	}
	if (!MattekarContentBootstrapPrivate::ValidateLockHandle(TrustRoot, Path, ProcessLease, OutError))
	{
		CloseHandle(ProcessLease); ProcessLease = INVALID_HANDLE_VALUE; return false;
	}
	OVERLAPPED Exclusive = {};
	if (LockFileEx(ProcessLease, LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY,
		0, 1, 0, &Exclusive))
	{
		bLocalLeaseExclusive = true;
		return true;
	}
	// Another game holds the lease (shared once it is running, exclusive while it starts):
	// join it shared, waiting briefly for one that is still mounting.
	const double Deadline = FPlatformTime::Seconds() + LocalLeaseJoinSeconds;
	do
	{
		OVERLAPPED Shared = {};
		if (LockFileEx(ProcessLease, LOCKFILE_FAIL_IMMEDIATELY, 0, 1, 0, &Shared))
		{
			bLocalLeaseExclusive = false;
			return true;
		}
		FPlatformProcess::Sleep(0.1f);
	}
	while (FPlatformTime::Seconds() < Deadline);
	CloseHandle(ProcessLease);
	ProcessLease = INVALID_HANDLE_VALUE;
	OutError = TEXT("install.lock is owned by another activator");
	return false;
}

static bool AcquireBaseProcessLease(const FString& TrustRoot, const FString& Path, FString& OutError)
{
	if (!MattekarContentBootstrapPrivate::ValidateNoReparseTree(TrustRoot, FPaths::GetPath(Path), OutError)) { return false; }
	BaseLease = OpenLeaseFile(Path, TEXT("Base install lease"), OutError);
	if (BaseLease == INVALID_HANDLE_VALUE)
	{
		return false;
	}
	if (!MattekarContentBootstrapPrivate::ValidateLockHandle(TrustRoot, Path, BaseLease, OutError))
	{
		CloseHandle(BaseLease); BaseLease = INVALID_HANDLE_VALUE; return false;
	}
	return true;
}

static bool DowngradeToProcessLease(FString& OutError)
{
	if (!bLocalLeaseExclusive)
	{
		return true;  // joined another game's shared lease: already the process lease
	}
	// Shared first, then release the exclusive lock: a handle may hold a shared lock over its
	// own exclusive one, and one unlock then drops the exclusive lock while the shared lease
	// stays. Unlocking first would leave a moment with no lease, in which another starting game
	// could take the exclusive lock and this one fail its hand-off.
	OVERLAPPED Shared = {};
	OVERLAPPED Exclusive = {};
	if (!LockFileEx(ProcessLease, LOCKFILE_FAIL_IMMEDIATELY, 0, 1, 0, &Shared) ||
		!UnlockFileEx(ProcessLease, 0, 1, 0, &Exclusive))
	{
		OutError = TEXT("install.lock could not hand off to the process lease");
		return false;
	}
	bLocalLeaseExclusive = false;
	return true;
}
#endif

static void PublishSnapshot(const FString& LocalRoot, const FString& SetRoot,
	const MattekarContentBootstrapPrivate::FActive& Active, const MattekarContentBootstrapPrivate::FInstall& Install,
	EMattekarLocalBootstrapState State, const FString& Diagnostic)
{
	Snapshot.LooseArtifacts.Reset();
	for (const MattekarContentBootstrapPrivate::FArtifactRow& Row : Install.Loose)
	{
		FMattekarLocalLooseArtifactSnapshot& Artifact =
			Snapshot.LooseArtifacts.AddDefaulted_GetRef();
		Artifact.SetRelativePath = Row.Name;
		Artifact.Bytes = Row.Bytes;
		Artifact.Sha256 = Row.Sha256;
	}
	Snapshot.State = State;
	Snapshot.LocalRoot = LocalRoot;
	Snapshot.SetRoot = SetRoot;
	Snapshot.PackId = Active.PackId;
	Snapshot.ContentId = Active.ContentId;
	Snapshot.CommitGeneration = Active.Generation;
	Snapshot.Diagnostic = Diagnostic;
	// The accepted install's cooked container count (0 = cookless), so consumers judge cookless by
	// container count across every accepted/recovery state -- including a recovered zero-container
	// backup, which publishes a recovery state rather than AcceptedCookless.
	Snapshot.AcceptedContainerCount = Install.Containers.Num();
}

#if PLATFORM_WINDOWS
static void BootstrapLocalPointers(const FString& LocalRoot, const FString& ActivePath,
	const FString& BackupPath, bool bKeyed)
{
	using namespace MattekarContentBootstrapPrivate;
	FString Error;
	FActive Active;
	FInstall Install;
	FString SetRoot;
	bool bActiveValid = ValidatePointer(LocalRoot, ActivePath, Active, Install, SetRoot, Error) &&
		ValidateAncestry(LocalRoot, Active, true, Error);
	if (bActiveValid && bKeyed &&
		(!Install.Containers.IsEmpty() || Install.BuiltAgainstBaseContentId != InstalledBaseContentId))
	{
		Error = TEXT("the Local DAT source must be cookless and match the installed Base");
		bActiveValid = false;
	}
	bool bActiveMountFailed = false;
	if (bActiveValid)
	{
		if (!MountSet(SetRoot, Install, Error))
		{
			UnmountSetAfterFailedBootstrap(SetRoot, Install);
			bActiveMountFailed = true;
		}
		else if (DowngradeToProcessLease(Error))
		{
			PublishSnapshot(LocalRoot, SetRoot, Active, Install,
				Install.Containers.IsEmpty()
					? EMattekarLocalBootstrapState::AcceptedCookless
					: EMattekarLocalBootstrapState::Mounted,
				FString());
			return;
		}
		else
		{
			UnmountSetAfterFailedBootstrap(SetRoot, Install);
			Snapshot.State = EMattekarLocalBootstrapState::RepairRequired;
			Snapshot.Diagnostic = Error;
			return;
		}
	}
	const FString ActiveFailure = bActiveMountFailed ? TEXT("active Local mount failed: ") + Error : Error;
	if (!bLocalLeaseExclusive)
	{
		Snapshot.State = EMattekarLocalBootstrapState::RepairRequired;
		Snapshot.Diagnostic = TEXT("active rejected while another Mattekar game holds the Local ")
			TEXT("lease; close the other games and start again: ") + ActiveFailure;
		return;
	}
	FActive Backup;
	FInstall BackupInstall;
	FString BackupSetRoot;
	Error.Reset();
	bool bBackupValid = ValidatePointer(LocalRoot, BackupPath, Backup, BackupInstall, BackupSetRoot, Error) &&
		ValidateAncestry(LocalRoot, Backup, false, Error);
	if (bBackupValid && bKeyed &&
		(!BackupInstall.Containers.IsEmpty() || BackupInstall.BuiltAgainstBaseContentId != InstalledBaseContentId))
	{
		Error = TEXT("the backup Local DAT source must be cookless and match the installed Base");
		bBackupValid = false;
	}
	if (bBackupValid && MountSet(BackupSetRoot, BackupInstall, Error))
	{
		if (RestorePointer(ActivePath, BackupPath, Error) && DowngradeToProcessLease(Error))
		{
			PublishSnapshot(LocalRoot, BackupSetRoot, Backup, BackupInstall,
				bActiveMountFailed
					? EMattekarLocalBootstrapState::ActiveMountFailedRolledBack
					: EMattekarLocalBootstrapState::ActivePointerRecovered,
				TEXT("active rejected and last-known-good restored: ") + ActiveFailure);
			return;
		}
		UnmountSetAfterFailedBootstrap(BackupSetRoot, BackupInstall);
	}
	else if (bBackupValid)
	{
		UnmountSetAfterFailedBootstrap(BackupSetRoot, BackupInstall);
	}
	Snapshot.State = EMattekarLocalBootstrapState::RepairRequired;
	Snapshot.Diagnostic = TEXT("active rejected: ") + ActiveFailure + TEXT("; backup rejected: ") + Error;
}

static bool BootstrapKeyedLocal(const FString& SourceParent, const FString& SourceKey, FString& OutError)
{
	if (const FMattekarLocalBootstrapSnapshot* Existing = KeyedSlotSnapshots.Find(SourceKey))
	{
		Snapshot = *Existing;
		return true;
	}
	const FString LocalRoot = SourceParent / SourceKey;
	if (!MattekarContentBootstrapPrivate::ValidateNoReparseTree(SourceParent, LocalRoot, OutError) ||
		!AcquireLocalLease(LocalRoot, LocalRoot / TEXT("install.lock"), OutError))
	{
		return false;
	}
	FMattekarLocalBootstrapSnapshot Previous = MoveTemp(Snapshot);
	Snapshot = {};
	BootstrapLocalPointers(LocalRoot, LocalRoot / TEXT("active.json"), LocalRoot / TEXT("active.backup.json"), true);
	if (!Snapshot.HasAcceptedLocal())
	{
		OutError = Snapshot.Diagnostic;
		Snapshot = MoveTemp(Previous);
		CloseHandle(ProcessLease);
		ProcessLease = INVALID_HANDLE_VALUE;
		return false;
	}
	KeyedSlotSnapshots.Add(SourceKey, Snapshot);
	// Readers that captured a previous generation can finish against its immutable set.
	KeyedSlotLeases.Add(ProcessLease);
	KeyedSlotLeases.Append(MountedArtifactLeases);
	MountedArtifactLeases.Reset();
	ProcessLease = INVALID_HANDLE_VALUE;
	UE_LOG(LogMattekarContentBootstrap, Display, TEXT("[Local DAT source] %s uses %s"),
		*SourceKey, *Snapshot.ContentId);
	return true;
}
#endif

static void Bootstrap()
{
	check(IsInGameThread());
	if (bBootstrapAttempted)
	{
		return;
	}
	bBootstrapAttempted = true;
	// Cook/import/proof commandlets operate on project or staged inputs directly;
	// they are not an installed game process and must not acquire install leases,
	// mount Local containers, or reject a cook because the prior Base hashes differ.
	if (IsRunningCommandlet())
	{
		return;
	}
	Snapshot = {};
	const FString ContentRoot = FMattekarContentBootstrap::GetInstalledContentRoot();
	FString LocalRoot;
	FString Error;
	if (!MattekarContentBootstrapPrivate::EnsureOrdinaryDirectoryTree(ContentRoot,
			{TEXT("Mattekar"), TEXT("Rendition"), TEXT("Local")}, LocalRoot, Error))
	{
		Snapshot.State = EMattekarLocalBootstrapState::RepairRequired;
		Snapshot.Diagnostic = Error;
		return;
	}
	Snapshot.LocalRoot = LocalRoot;
	const FString ActivePath = FPaths::Combine(LocalRoot, TEXT("active.json"));
	const FString BackupPath = FPaths::Combine(LocalRoot, TEXT("active.backup.json"));
	const FString PaksRoot = FPaths::Combine(ContentRoot, TEXT("Paks"));
	const TCHAR* LegacyNames[] = {
		TEXT("pakchunk1-Windows.pak"), TEXT("pakchunk1-Windows.utoc"),
		TEXT("pakchunk1-Windows.ucas")};
	int32 LegacyFileCount = 0;
	for (const TCHAR* Name : LegacyNames)
	{
		LegacyFileCount += IFileManager::Get().FileSize(*FPaths::Combine(PaksRoot, Name)) >= 0 ? 1 : 0;
	}
	auto PathArtifactExists = [](const FString& Path)
	{
#if PLATFORM_WINDOWS
		if (GetFileAttributesW(*MattekarContentBootstrapPrivate::ToWin32Path(Path)) != INVALID_FILE_ATTRIBUTES)
		{
			return true;
		}
		HANDLE Handle = CreateFileW(*MattekarContentBootstrapPrivate::ToWin32Path(Path), 0,
			FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
			nullptr, OPEN_EXISTING,
			FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr);
		if (Handle == INVALID_HANDLE_VALUE)
		{
			return false;
		}
		CloseHandle(Handle);
		return true;
#else
		return IFileManager::Get().FileExists(*Path) ||
			IFileManager::Get().DirectoryExists(*Path);
#endif
	};
	const bool bHasPointer = PathArtifactExists(ActivePath) || PathArtifactExists(BackupPath);
#if PLATFORM_WINDOWS
	const FString RenditionRoot = FPaths::Combine(
		ContentRoot, TEXT("Mattekar/Rendition"));
	const FString BaseLockPath = FPaths::Combine(RenditionRoot, TEXT("install.lock"));
	if (!AcquireBaseProcessLease(RenditionRoot, BaseLockPath, Error))
	{
		Snapshot.State = EMattekarLocalBootstrapState::RepairRequired;
		Snapshot.Diagnostic = Error;
		return;
	}
#endif
	const FString PendingBaseTransaction = FPaths::Combine(
		ContentRoot, TEXT("Mattekar/Rendition/.BaseTransaction"));
	if (PathArtifactExists(PendingBaseTransaction))
	{
		Snapshot.State = EMattekarLocalBootstrapState::RepairRequired;
		Snapshot.Diagnostic = TEXT(
			"pending Base install transaction requires installer recovery before launch");
		return;
	}
	if (!MattekarContentBootstrapPrivate::ValidateBaseIdentity(InstalledBaseContentId, Error))
	{
		Snapshot.State = EMattekarLocalBootstrapState::RepairRequired;
		Snapshot.Diagnostic = Error;
		return;
	}
#if PLATFORM_WINDOWS
	if (MattekarContentBootstrapPrivate::HasLocalSourceIndex(LocalRoot))
	{
		LocalSourceParent = LocalRoot;
		FString SourceKey;
		const FString LauncherDat = FPlatformMisc::GetEnvironmentVariable(TEXT("MATTEKAR_RETAIL_DAT_DIRECTORY"));
		if (LegacyFileCount != 0)
		{
			Error = TEXT("fixed-path Local files coexist with the DAT source index; run installer repair");
		}
		else if (MattekarContentBootstrapPrivate::ReadLocalSourceKey(LocalRoot, LauncherDat, {}, SourceKey, Error))
		{
			if (SourceKey.IsEmpty())
			{
				Error = TEXT("This DAT folder has no prepared content. In Mattekar Setup, open Manage game data folders, select it and choose Prepare now.");
			}
			else if (BootstrapKeyedLocal(LocalSourceParent, SourceKey, Error))
			{
				return;
			}
		}
		Snapshot.State = EMattekarLocalBootstrapState::RepairRequired;
		Snapshot.Diagnostic = MoveTemp(Error);
		return;
	}
	if (!AcquireLocalLease(LocalRoot, FPaths::Combine(LocalRoot, TEXT("install.lock")), Error))
	{
		Snapshot.State = EMattekarLocalBootstrapState::RepairRequired;
		Snapshot.Diagnostic = Error;
		return;
	}
#endif
	if (LegacyFileCount != 0)
	{
		if (!bHasPointer && LegacyFileCount == 3)
		{
#if PLATFORM_WINDOWS
			for (const TCHAR* Name : LegacyNames)
			{
				HANDLE Handle = INVALID_HANDLE_VALUE;
				if (!MattekarContentBootstrapPrivate::OpenContainedReadHandle(PaksRoot, FPaths::Combine(PaksRoot, Name), Handle, Error))
				{
					Snapshot.State = EMattekarLocalBootstrapState::RepairRequired;
					Snapshot.Diagnostic = Error;
					return;
				}
				MountedArtifactLeases.Add(Handle);
			}
			if (!DowngradeToProcessLease(Error))
			{
				Snapshot.State = EMattekarLocalBootstrapState::RepairRequired;
				Snapshot.Diagnostic = Error;
				return;
			}
#endif
			Snapshot.State = EMattekarLocalBootstrapState::LegacyClassicNeedsMigration;
			Snapshot.Diagnostic = TEXT(
				"legacy fixed-path chunk1 remains Classic-only until the wizard rebuilds it as a Local set");
		}
		else
		{
			Snapshot.State = EMattekarLocalBootstrapState::RepairRequired;
			Snapshot.Diagnostic = FString::Printf(TEXT(
				"fixed-path Local files coexist with activation state (%d of 3); run installer repair"),
				LegacyFileCount);
		}
		return;
	}
	if (!bHasPointer)
	{
#if PLATFORM_WINDOWS
		if (!DowngradeToProcessLease(Error))
		{
			Snapshot.State = EMattekarLocalBootstrapState::RepairRequired;
			Snapshot.Diagnostic = Error;
		}
#endif
		return;
	}
#if PLATFORM_WINDOWS
	BootstrapLocalPointers(LocalRoot, ActivePath, BackupPath, false);
#if WITH_EDITOR
	if (Snapshot.HasAcceptedLocal() && MattekarContentBootstrapPrivate::HasEditorLocalSourceIndex(LocalRoot))
	{
		EditorSourceParent = LocalRoot;
		EditorLegacySnapshot = Snapshot;
	}
#endif
#endif
}

#if PLATFORM_WINDOWS && WITH_EDITOR
static bool SelectEditorSessionSource(const FString& DatDirectory, const FString& OverlayDirectory,
	const TFunction<bool(const FString&)>& IsEarlierSlotUsable, bool& bOutChanged, FString& OutError)
{
	FString Key;
	if (!MattekarContentBootstrapPrivate::ReadEditorLocalSourceKey(
		EditorSourceParent, DatDirectory, OverlayDirectory, Key, OutError, IsEarlierSlotUsable))
	{
		return false;
	}
	if (Key.IsEmpty())
	{
		// Not a prepared custom folder: the session runs on the legacy set.
		if (Snapshot.LocalRoot != EditorLegacySnapshot.LocalRoot)
		{
			Snapshot = EditorLegacySnapshot;
			bOutChanged = true;
		}
		return true;
	}
	if (Snapshot.HasAcceptedLocal() && Snapshot.LocalRoot == EditorSourceParent / Key)
	{
		return true;
	}
	// The legacy set's leases stay held for the editor's lifetime, as a keyed slot's do, so
	// switching back to it later is only a snapshot swap.
	if (ProcessLease != INVALID_HANDLE_VALUE)
	{
		KeyedSlotLeases.Add(ProcessLease);
		ProcessLease = INVALID_HANDLE_VALUE;
	}
	KeyedSlotLeases.Append(MountedArtifactLeases);
	MountedArtifactLeases.Reset();
	if (!BootstrapKeyedLocal(EditorSourceParent, Key, OutError))
	{
		OutError = FString::Printf(TEXT("The custom content slot for %s can't be used. Close the editor, run ")
			TEXT("tools\\dev_custom_world.py prepare for that folder and launch again. (%s)"), *DatDirectory, *OutError);
		UE_LOG(LogMattekarContentBootstrap, Warning, TEXT("[Local DAT source] session refused: %s"), *OutError);
		return false;
	}
	bOutChanged = true;
	return true;
}
#endif

FString FMattekarContentBootstrap::GetInstalledContentRoot()
{
	// Editor, Development, and Shipping all mount the accepted Local set from the project
	// Content tree -- the same root the packaged player reads. There is no private editor
	// content root anymore (issue #1008): the nightly reconcile populates ue/Content directly,
	// and the editor-binary fail-open in ValidateBaseIdentity tolerates an absent/renamed cooked Base
	// container. A bare Rider launch, the proxy launch and the -game mirror see identical content.
	return FPaths::ProjectContentDir();
}

const FMattekarLocalBootstrapSnapshot& FMattekarContentBootstrap::GetSnapshot()
{
	Bootstrap();
	return Snapshot;
}

FString FMattekarContentBootstrap::FindPreparedBaseSourceKey(const FString& DatDirectory, bool& bOutHasSourceIndex)
{
	Bootstrap();
	FString Key;
	bOutHasSourceIndex = !LocalSourceParent.IsEmpty();
#if PLATFORM_WINDOWS
	if (bOutHasSourceIndex && !DatDirectory.IsEmpty())
	{
		FString Error;
		MattekarContentBootstrapPrivate::ReadLocalSourceKey(LocalSourceParent, DatDirectory, {}, Key, Error);
	}
#endif
	return Key;
}

bool FMattekarContentBootstrap::SelectSessionSource(const FString& DatDirectory,
	const FString& OverlayDirectory, const TFunction<bool(const FString&)>& IsEarlierSlotUsable, bool& bOutChanged,
	FString& OutError)
{
	Bootstrap();
	bOutChanged = false;
	OutError.Reset();
#if PLATFORM_WINDOWS
	if (!LocalSourceParent.IsEmpty())
	{
		FString Key;
		if (!MattekarContentBootstrapPrivate::ReadLocalSourceKey(
			LocalSourceParent, DatDirectory, OverlayDirectory, Key, OutError, IsEarlierSlotUsable))
		{
			return false;
		}
		if (Key.IsEmpty())
		{
			OutError = TEXT("This DAT folder has no prepared content. In Mattekar Setup, open Manage game data folders, select it and choose Prepare now.");
			return false;
		}
		if (!Snapshot.HasAcceptedLocal() || Snapshot.LocalRoot != LocalSourceParent / Key)
		{
			if (!BootstrapKeyedLocal(LocalSourceParent, Key, OutError))
			{
				return false;
			}
			bOutChanged = true;
		}
	}
#if WITH_EDITOR
	else if (!EditorSourceParent.IsEmpty())
	{
		return SelectEditorSessionSource(DatDirectory, OverlayDirectory, IsEarlierSlotUsable, bOutChanged, OutError);
	}
#endif
#endif
	return true;
}

bool FMattekarContentBootstrap::IsCooklessFirstEditorLaunch()
{
#if WITH_EDITOR
	// A zero-container accepted Local set IS a cookless editor session; there is no separate
	// -MattekarCooklessFirstEditor marker anymore (issue #1008). Bare Rider and proxy launches both
	// read ue/Content, so both observe the same cookless snapshot with no launch argument.
	return GIsEditor && GetSnapshot().IsCookless();
#else
	return false;
#endif
}

FString FMattekarContentBootstrap::ResolveLooseArtifact(const TCHAR* RelativeName)
{
	Bootstrap();
	const FString Relative(RelativeName ? RelativeName : TEXT(""));
	if (Snapshot.HasAcceptedLocal())
	{
		if (!MattekarContentBootstrapPrivate::IsPortableRelative(Relative) || !Snapshot.FindLooseArtifact(Relative))
		{
			return FString();
		}
		const FString Candidate = FPaths::Combine(Snapshot.SetRoot, Relative);
		FString Error;
		HANDLE Handle = INVALID_HANDLE_VALUE;
#if PLATFORM_WINDOWS
		if (MattekarContentBootstrapPrivate::OpenContainedReadHandle(Snapshot.SetRoot, Candidate, Handle, Error))
		{
			CloseHandle(Handle);
			return Candidate;
		}
#endif
		return FString();
	}
	return FPaths::Combine(FPaths::ProjectContentDir(), RelativeName);
}

bool FMattekarContentBootstrap::LoadLooseArtifact(
	const FMattekarLocalBootstrapSnapshot& SelectedSnapshot,
	const TCHAR* RelativeName,
	uint64 MaximumBytes,
	TArray<uint8>& OutBytes,
	FString& OutError)
{
	OutBytes.Reset();
	OutError.Reset();
	const FString Relative(RelativeName ? RelativeName : TEXT(""));
	const FMattekarLocalLooseArtifactSnapshot* Artifact = SelectedSnapshot.FindLooseArtifact(Relative);
	if (!SelectedSnapshot.HasAcceptedLocal() || !MattekarContentBootstrapPrivate::IsPortableRelative(Relative) ||
		!Artifact || Artifact->Bytes > MaximumBytes)
	{
		OutError = TEXT("loose artifact is not admitted or exceeds its read bound");
		return false;
	}
	const FString Candidate = FPaths::Combine(SelectedSnapshot.SetRoot, Relative);
	return MattekarContentBootstrapPrivate::LoadVerifiedLooseArtifact(
		SelectedSnapshot.SetRoot, Candidate, Artifact->Bytes, Artifact->Sha256,
		MaximumBytes, OutBytes, OutError);
}

#if WITH_DEV_AUTOMATION_TESTS
bool FMattekarContentBootstrap::OpenLeaseFileForTesting(const FString& Path, FString& OutError)
{
#if PLATFORM_WINDOWS
	const HANDLE Handle = OpenLeaseFile(Path, TEXT("install.lock"), OutError);
	if (Handle == INVALID_HANDLE_VALUE)
	{
		return false;
	}
	OVERLAPPED Exclusive = {};
	const bool bLocked = LockFileEx(Handle, LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY, 0, 1, 0, &Exclusive) != 0;
	if (bLocked)
	{
		UnlockFileEx(Handle, 0, 1, 0, &Exclusive);
	}
	else
	{
		OutError = TEXT("the lease handle could not take its lock");
	}
	CloseHandle(Handle);
	return bLocked;
#else
	OutError = TEXT("Local activation is Win64-only");
	return false;
#endif
}

bool FMattekarContentBootstrap::LoadLooseArtifactForTesting(
	const FString& Path,
	uint64 ExpectedBytes,
	const FString& ExpectedSha256,
	uint64 MaximumBytes,
	TArray<uint8>& OutBytes,
	FString& OutError)
{
	return MattekarContentBootstrapPrivate::LoadVerifiedLooseArtifact(
		FPaths::GetPath(Path), Path, ExpectedBytes, ExpectedSha256,
		MaximumBytes, OutBytes, OutError);
}
#endif

class FMattekarContentBootstrapModule final : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		const double StartSeconds = FPlatformTime::Seconds();
		Bootstrap();
		UE_LOG(LogMattekarContentBootstrap, Log, TEXT("content bootstrap finished in %.1f ms"),
			(FPlatformTime::Seconds() - StartSeconds) * 1000.0);
		if (FMattekarContentBootstrap::IsCooklessFirstEditorLaunch())
		{
			// IsCooklessFirstEditorLaunch() now means the snapshot is cookless (issue #1008), so this
			// is always the accepted zero-container case -- there is no "requested but unavailable"
			// arm left, because there is no launch flag to request it without the set being present.
			UE_LOG(LogMattekarContentBootstrap, Display,
				TEXT("Cookless editor active: zero-container Local %s generation %llu; legacy Classic world-art fallbacks are diagnosed"),
				*Snapshot.ContentId, Snapshot.CommitGeneration);
		}
		if (Snapshot.State == EMattekarLocalBootstrapState::RepairRequired)
		{
			UE_LOG(LogMattekarContentBootstrap, Error, TEXT("%s"), *Snapshot.Diagnostic);
		}
		else if (Snapshot.State == EMattekarLocalBootstrapState::LegacyClassicNeedsMigration)
		{
			UE_LOG(LogMattekarContentBootstrap, Warning, TEXT("%s"), *Snapshot.Diagnostic);
		}
		else if (Snapshot.HasAcceptedLocal())
		{
			if (!Snapshot.Diagnostic.IsEmpty())
			{
				UE_LOG(LogMattekarContentBootstrap, Warning, TEXT("%s"), *Snapshot.Diagnostic);
			}
			UE_LOG(LogMattekarContentBootstrap, Display,
				TEXT("Local rendition mounted: %s generation %llu"),
				*Snapshot.ContentId, Snapshot.CommitGeneration);
		}
	}
};

IMPLEMENT_MODULE(FMattekarContentBootstrapModule, MattekarContentBootstrap);
