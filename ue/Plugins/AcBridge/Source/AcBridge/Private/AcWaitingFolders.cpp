#include "AcWaitingFolders.h"

#include "AcBridgeLog.h"
#include "Algo/AllOf.h"
#include "Algo/AnyOf.h"
#include "Async/Async.h"
#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFile.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"
#endif

static FString AcFolderKey(const FString& Directory)
{
	FString Key = FPaths::ConvertRelativePathToFull(Directory);
	FPaths::NormalizeDirectoryName(Key);
	return Key;
}

/** The whole file, opened so that Setup can replace it meanwhile. */
static bool AcReadShared(const FString& Path, FString& OutText)
{
	FFileOpenResult Opened = IPlatformFile::GetPlatformPhysical().OpenRead(*Path,
		IPlatformFile::EOpenReadFlags::AllowWrite | IPlatformFile::EOpenReadFlags::AllowDelete);
	if (Opened.HasError())
	{
		return false;
	}
	const TUniquePtr<IFileHandle> File = Opened.StealValue();
	static constexpr int64 LargestFile = 1 << 20;
	const int64 Size = File->Size();
	if (Size <= 0 || Size > LargestFile)
	{
		return false;
	}
	TArray<uint8> Bytes;
	Bytes.SetNumUninitialized(static_cast<int32>(Size));
	if (!File->Read(Bytes.GetData(), Size))
	{
		return false;
	}
	FFileHelper::BufferToString(OutText, Bytes.GetData(), Bytes.Num());
	return true;
}

FAcWaitingFolders::FAcWaitingFolders(const FString& InInstallRoot, const FString& InVersionDirectory,
	const FString& InSetupPath)
	: InstallRoot(InInstallRoot)
	, StatusFile(InVersionDirectory / TEXT("prepare-folders.json"))
	, SetupPath(InSetupPath)
{
	Refresh();
}

FAcWaitingFolders::~FAcWaitingFolders()
{
	if (Worker.IsValid())
	{
		// By design it goes on by itself after the game closes; the game only stops watching it.
		FPlatformProcess::CloseProc(Worker);
	}
	Say(ESays::Nothing);
}

bool FAcWaitingFolders::HasWork() const
{
	return bUnknown || Algo::AnyOf(Entries, [](const FEntry& Entry) { return Entry.Status.State != EAcFolderState::Failed; });
}

bool FAcWaitingFolders::Refresh()
{
	FString Text;
	if (!AcReadShared(StatusFile, Text))
	{
		// Never there: the feature is off. Lost or unreadable later: nothing is ready until Setup wrote it anew.
		const bool bNews = !bUnknown && (bOn || IFileManager::Get().FileExists(*StatusFile));
		if (bNews)
		{
			bOn = bUnknown = true;
		}
		return bNews;
	}
	if (bOn && !bUnknown && Text.Equals(StatusText, ESearchCase::CaseSensitive))
	{
		return false;
	}
	TSharedPtr<FJsonObject> Root;
	const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Root) || !Root ||
		!Root->TryGetArrayField(TEXT("folders"), Rows))
	{
		// Setup's worker writes a damaged list anew, with every folder on it.
		const bool bNews = !bOn || !bUnknown;
		bOn = bUnknown = true;
		return bNews;
	}
	TArray<FEntry> Read;
	bool bDamaged = false;
	for (const TSharedPtr<FJsonValue>& Value : *Rows)
	{
		const TSharedPtr<FJsonObject>* Row = nullptr;
		FEntry Entry;
		if (!Value || !Value->TryGetObject(Row) || !(*Row)->TryGetStringField(TEXT("path"), Entry.Directory) ||
			Entry.Directory.IsEmpty())
		{
			// Some folder is not ready, and nobody knows which.
			bDamaged = true;
			continue;
		}
		Entry.Directory = AcFolderKey(Entry.Directory);
		FString State;
		(*Row)->TryGetStringField(TEXT("state"), State);
		// Any other word still means that the folder is not ready.
		Entry.Status.State = State == TEXT("preparing") ? EAcFolderState::Preparing
			: State == TEXT("failed") ? EAcFolderState::Failed : EAcFolderState::Waiting;
		(*Row)->TryGetNumberField(TEXT("percent"), Entry.Status.Percent);
		Entry.Status.Percent = FMath::Clamp(Entry.Status.Percent, 0, 100);
		(*Row)->TryGetStringField(TEXT("step"), Entry.Status.Step);
		(*Row)->TryGetStringField(TEXT("reason"), Entry.Status.Reason);
		(*Row)->TryGetStringField(TEXT("failed_at"), Entry.Status.FailedAt);
		Read.Add(MoveTemp(Entry));
	}
	Entries = MoveTemp(Read);
	StatusText = MoveTemp(Text);
	bOn = true;
	bUnknown = bDamaged;
	return true;
}

const FAcWaitingFolders::FEntry* FAcWaitingFolders::FindEntry(const FString& Directory) const
{
	const FString Key = AcFolderKey(Directory);
	return Entries.FindByPredicate(
		[&Key](const FEntry& Known) { return Known.Directory.Equals(Key, ESearchCase::IgnoreCase); });
}

bool FAcWaitingFolders::ListsOnly(const TArray<FString>& Configured) const
{
	return Algo::AllOf(Entries, [&Configured](const FEntry& Entry)
	{
		return Configured.ContainsByPredicate([&Entry](const FString& Directory)
		{
			return AcFolderKey(Directory).Equals(Entry.Directory, ESearchCase::IgnoreCase);
		});
	});
}

FAcFolderStatus FAcWaitingFolders::FindStatus(const FString& Directory, bool bHasSlot) const
{
	if (const FEntry* const Entry = FindEntry(Directory))
	{
		return Entry->Status;
	}
	FAcFolderStatus Status;
	Status.State = bHasSlot && !bUnknown ? EAcFolderState::Ready : EAcFolderState::Waiting;
	return Status;
}

FString FAcWaitingFolders::FindWantedFile() const
{
	return InstallRoot / TEXT("prepare-folders.wanted");
}

bool FAcWaitingFolders::Want(const FString& Directory) const
{
	FString Path = AcFolderKey(Directory);
	FPaths::MakePlatformFilename(Path);
	const FString File = FindWantedFile();
	// Two games may ask at once: the later one is prepared first, and the other asks again (TickFolderWait).
	const FString Fresh = FString::Printf(TEXT("%s.%u"), *File, FPlatformProcess::GetCurrentProcessId());
	const bool bSaved = FFileHelper::SaveStringToFile(Path, *Fresh, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM) &&
		IFileManager::Get().Move(*File, *Fresh, true, true);
	if (!bSaved)
	{
		IFileManager::Get().Delete(*Fresh, false, true, true);
	}
	return bSaved;
}

bool FAcWaitingFolders::IsWanted() const
{
	return IFileManager::Get().FileExists(*FindWantedFile());
}

void FAcWaitingFolders::ForgetWanted(const FString& Directory) const
{
	const FString File = FindWantedFile();
	const auto Names = [&Directory](const FString& Path)
	{
		FString Wanted;
		return AcReadShared(Path, Wanted) &&
			AcFolderKey(Wanted.TrimStartAndEnd()).Equals(AcFolderKey(Directory), ESearchCase::IgnoreCase);
	};
	// Moved aside before it is judged for good, as Setup does: a request another game writes meanwhile is never deleted.
	const FString Aside = FString::Printf(TEXT("%s.%u.done"), *File, FPlatformProcess::GetCurrentProcessId());
	if (!Names(File) || !IFileManager::Get().Move(*Aside, *File, true, true))
	{
		return;
	}
	// Another game's goes back, unless a still newer one is there: that game then asks again (TickFolderWait).
	if (Names(Aside) || !IFileManager::Get().Move(*File, *Aside, false, true))
	{
		IFileManager::Get().Delete(*Aside, false, true, true);
	}
}

FString FAcWaitingFolders::MakeWorkerArguments() const
{
	FString Root = InstallRoot;
	FPaths::NormalizeDirectoryName(Root);
	return FString::Printf(TEXT("--prepare-folders --root \"%s\""), *Root);
}

bool FAcWaitingFolders::StartWorker()
{
	if (IsWorkerRunning())
	{
		return true;
	}
	if (SetupPath.IsEmpty())
	{
		return false;
	}
	Worker = FPlatformProcess::CreateProc(*SetupPath, *MakeWorkerArguments(), true, true, true, nullptr, 0, *FPaths::GetPath(SetupPath), nullptr);
	UE_LOG(LogAcUi, Log, TEXT("Lobby: Setup's folder worker %s"), Worker.IsValid() ? TEXT("started") : TEXT("did not start"));
	return Worker.IsValid();
}

bool FAcWaitingFolders::IsWorkerRunning()
{
	if (!Worker.IsValid())
	{
		return false;
	}
	if (FPlatformProcess::IsProcRunning(Worker))
	{
		return true;
	}
	FPlatformProcess::CloseProc(Worker);
	Worker.Reset();
	return false;
}

bool FAcWaitingFolders::IsAnyWorkerRunning()
{
	if (IsWorkerRunning())
	{
		return true;
	}
	// A worker lets nobody else open its lock.
	const FString Lock = InstallRoot / TEXT("prepare-folders.lock");
	return IFileManager::Get().FileExists(*Lock) && IPlatformFile::GetPlatformPhysical().OpenRead(*Lock,
		IPlatformFile::EOpenReadFlags::AllowWrite | IPlatformFile::EOpenReadFlags::AllowDelete).HasError();
}

FString FAcWaitingFolders::FindEventSuffix(const FString& InstallRoot)
{
	FString Root = FPaths::ConvertRelativePathToFull(InstallRoot).Replace(TEXT("/"), TEXT("\\"));
	while (Root.Len() > 3 && Root.EndsWith(TEXT("\\")))
	{
		Root.LeftChopInline(1);
	}
	uint64 Hash = 0xcbf29ce484222325ull;
	const auto Add = [&Hash](uint8 Byte) { Hash = (Hash ^ Byte) * 0x100000001b3ull; };
	for (const TCHAR Letter : Root)
	{
		// Only a to z change, whatever the PC's language, as in Setup and the front door.
		const uint16 Code = static_cast<uint16>(Letter >= TEXT('a') && Letter <= TEXT('z') ? Letter - 32 : Letter);
		Add(static_cast<uint8>(Code & 0xFF));
		Add(static_cast<uint8>(Code >> 8));
	}
	return FString::Printf(TEXT("%016llx"), Hash);
}

FString FAcWaitingFolders::FindSignName(ESign Sign) const
{
	// The same names as in Setup (QuietWork.cs).
	const TCHAR* const Name = Sign == ESign::LoginWaits ? TEXT("LoginWaits") : Sign == ESign::Hold ? TEXT("Hold") : TEXT("Playing");
	return FString::Printf(TEXT("Local\\MattekarBg%s-%s"), Name, *FindEventSuffix(InstallRoot));
}

void FAcWaitingFolders::Show(ESign Sign, bool bShown)
{
#if PLATFORM_WINDOWS
	void*& Handle = Signs[static_cast<uint32>(Sign)];
	if (bShown && !Handle)
	{
		Handle = ::CreateEventW(nullptr, 1, 0, *FindSignName(Sign));
	}
	else if (!bShown && Handle)
	{
		::CloseHandle(Handle);
		Handle = nullptr;
	}
#endif
}

void FAcWaitingFolders::Say(ESays What)
{
	if (What == Said)
	{
		return;
	}
	Said = What;
	const bool bPlaying = What == ESays::Playing || What == ESays::PlayingHold;
	// In an order in which no worker sees more leave than is meant.
	Show(ESign::LoginWaits, What == ESays::LoginWaits);
	if (bPlaying)
	{
		Show(ESign::Hold, What == ESays::PlayingHold);
		Show(ESign::Playing, true);
	}
	else
	{
		Show(ESign::Playing, false);
		Show(ESign::Hold, false);
	}
}

void FAcWaitingFolders::StartWorkerBesidePlay()
{
#if PLATFORM_WINDOWS
	if (SetupPath.IsEmpty() || IsAnyWorkerRunning())
	{
		return;
	}
	if (const HANDLE Held = ::OpenEventW(SYNCHRONIZE, 0, *FindSignName(ESign::Hold)))
	{
		::CloseHandle(Held);
		return;
	}
	UE_LOG(LogAcUi, Log, TEXT("Lobby: Setup goes on with the game data folders beside the game"));
	// Starting a program can take longer than a frame.
	Async(EAsyncExecution::ThreadPool, [Path = SetupPath, Arguments = MakeWorkerArguments()]
	{
		FProcHandle Started = FPlatformProcess::CreateProc(*Path, *Arguments, true, true, true, nullptr, 0, *FPaths::GetPath(Path), nullptr);
		if (Started.IsValid())
		{
			FPlatformProcess::CloseProc(Started);
		}
	});
#endif
}
