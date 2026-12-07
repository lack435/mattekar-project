#include "MattekarSettingsApplyStorage.h"

#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"

DEFINE_LOG_CATEGORY_STATIC(LogMattekarSettingsBootstrap, Log, All);

#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <Windows.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

#if !PLATFORM_WINDOWS
#error FMattekarSettingsApplyTransaction is a Windows-only durability implementation.
#endif

namespace MattekarSettingsApplyStorage
{
	bool TransactionFail(FString& OutError, const FString& Message)
	{
		OutError = Message;
		return false;
	}

	FString NormalizeRoot(const FString& RootDirectory)
	{
		FString Root = FPaths::ConvertRelativePathToFull(RootDirectory);
		FPaths::NormalizeDirectoryName(Root);
		return Root;
	}

	FString RootPath(const FString& Root, const FString& Relative)
	{
		return FPaths::Combine(Root, Relative);
	}

	FString JournalPath(const FString& Root)
	{
		return RootPath(Root, FMattekarSettingsApplyJournal::JournalName());
	}

	bool PathExists(const FString& Path)
	{
		return IFileManager::Get().FileExists(*Path) ||
			IFileManager::Get().DirectoryExists(*Path);
	}

	bool EnsureDirectory(
		const FString& Directory,
		FString& OutError,
		bool* bOutStructuralConflict)
	{
		if (bOutStructuralConflict != nullptr) { *bOutStructuralConflict = false; }
		IFileManager& Files = IFileManager::Get();
		if (Files.DirectoryExists(*Directory))
		{
			return true;
		}
		Files.MakeDirectory(*Directory, true);
		if (Files.DirectoryExists(*Directory)) { return true; }
		FString Probe = Directory;
		while (!Probe.IsEmpty())
		{
			if (Files.FileExists(*Probe))
			{
				if (bOutStructuralConflict != nullptr) { *bOutStructuralConflict = true; }
				return TransactionFail(OutError, FString::Printf(
					TEXT("settings directory path is occupied by a file: %s"), *Probe));
			}
			const FString Parent = FPaths::GetPath(Probe);
			if (Parent == Probe) { break; }
			Probe = Parent;
		}
		return TransactionFail(OutError, FString::Printf(
			TEXT("settings directory could not be created: %s"), *Directory));
	}

	bool ReadOptionalFile(
		const FString& Path,
		uint64 MaximumBytes,
		FOptionalBytes& OutBytes,
		FString& OutError,
		bool* bOutCorrupt)
	{
		OutBytes.Reset();
		if (bOutCorrupt != nullptr) { *bOutCorrupt = false; }
#if PLATFORM_WINDOWS
		HANDLE Handle = INVALID_HANDLE_VALUE;
		for (int32 Attempt = 0; Attempt < 3; ++Attempt)
		{
			Handle = ::CreateFileW(
				*Path, GENERIC_READ,
				FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
				nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
			if (Handle != INVALID_HANDLE_VALUE) { break; }
			const DWORD Error = ::GetLastError();
			if (Error == ERROR_FILE_NOT_FOUND || Error == ERROR_PATH_NOT_FOUND)
			{
				return true;
			}
			const DWORD Attributes = ::GetFileAttributesW(*Path);
			if (Attributes != INVALID_FILE_ATTRIBUTES &&
				(Attributes & FILE_ATTRIBUTE_DIRECTORY) != 0)
			{
				if (bOutCorrupt != nullptr) { *bOutCorrupt = true; }
				return TransactionFail(OutError, FString::Printf(
					TEXT("settings path is not a regular file: %s"), *Path));
			}
			if ((Error != ERROR_SHARING_VIOLATION && Error != ERROR_LOCK_VIOLATION) ||
				Attempt == 2)
			{
				return TransactionFail(OutError, FString::Printf(
					TEXT("settings file could not be opened (%lu): %s"),
					static_cast<uint32>(Error), *Path));
			}
			FPlatformProcess::SleepNoStats(0.025f);
		}
		BY_HANDLE_FILE_INFORMATION Information{};
		if (::GetFileType(Handle) != FILE_TYPE_DISK ||
			!::GetFileInformationByHandle(Handle, &Information) ||
			(Information.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0)
		{
			::CloseHandle(Handle);
			if (bOutCorrupt != nullptr) { *bOutCorrupt = true; }
			return TransactionFail(OutError, FString::Printf(
				TEXT("settings path is not a regular file: %s"), *Path));
		}
		const uint64 StatedSize =
			(static_cast<uint64>(Information.nFileSizeHigh) << 32) |
			Information.nFileSizeLow;
		if (StatedSize > MaximumBytes || StatedSize > static_cast<uint64>(MAX_int32))
		{
			::CloseHandle(Handle);
			if (bOutCorrupt != nullptr) { *bOutCorrupt = true; }
			return TransactionFail(OutError, FString::Printf(
				TEXT("settings file exceeds its v1 bound: %s"), *Path));
		}
		TArray<uint8> Bytes;
		Bytes.SetNumUninitialized(static_cast<int32>(StatedSize));
		DWORD TotalRead = 0;
		bool bRead = true;
		while (TotalRead < static_cast<DWORD>(StatedSize))
		{
			DWORD ReadCount = 0;
			if (::ReadFile(
					Handle, Bytes.GetData() + TotalRead,
					static_cast<DWORD>(StatedSize) - TotalRead,
					&ReadCount, nullptr) == 0 || ReadCount == 0)
			{
				bRead = false;
				break;
			}
			TotalRead += ReadCount;
		}
		::CloseHandle(Handle);
		if (!bRead || TotalRead != static_cast<DWORD>(StatedSize))
		{
			return TransactionFail(OutError, FString::Printf(
				TEXT("settings file could not be read completely: %s"), *Path));
		}
		OutBytes = MoveTemp(Bytes);
		return true;
#else
		const int64 Size = IFileManager::Get().FileSize(*Path);
		if (Size == INDEX_NONE) { return true; }
		if (Size < 0 || static_cast<uint64>(Size) > MaximumBytes || Size > MAX_int32)
		{
			return TransactionFail(OutError, TEXT("settings file exceeds its v1 bound"));
		}
		TArray<uint8> Bytes;
		if (!FFileHelper::LoadFileToArray(Bytes, *Path))
		{
			return TransactionFail(OutError, TEXT("settings file could not be read"));
		}
		OutBytes = MoveTemp(Bytes);
		return true;
#endif
	}

	bool AtomicWrite(
		const FString& Path,
		const TArray<uint8>& Bytes,
		FString& OutError,
		bool* bOutStructuralConflict)
	{
		if (!EnsureDirectory(
				FPaths::GetPath(Path), OutError, bOutStructuralConflict)) { return false; }
		const FString Temporary = FString::Printf(
			TEXT("%s.%u.%s.tmp"), *Path, FPlatformProcess::GetCurrentProcessId(),
			*FGuid::NewGuid().ToString(EGuidFormats::Digits));
#if PLATFORM_WINDOWS
		HANDLE Handle = ::CreateFileW(
			*Temporary, GENERIC_WRITE, 0, nullptr, CREATE_NEW,
			FILE_ATTRIBUTE_NORMAL, nullptr);
		if (Handle == INVALID_HANDLE_VALUE)
		{
			return TransactionFail(OutError, FString::Printf(
				TEXT("settings temporary file could not be created (%lu)"),
				static_cast<uint32>(::GetLastError())));
		}
		DWORD TotalWritten = 0;
		bool bWritten = true;
		while (TotalWritten < static_cast<DWORD>(Bytes.Num()))
		{
			DWORD Written = 0;
			if (::WriteFile(
					Handle, Bytes.GetData() + TotalWritten,
					static_cast<DWORD>(Bytes.Num()) - TotalWritten,
					&Written, nullptr) == 0 || Written == 0)
			{
				bWritten = false;
				break;
			}
			TotalWritten += Written;
		}
		const bool bFlushed = bWritten &&
			TotalWritten == static_cast<DWORD>(Bytes.Num()) &&
			::FlushFileBuffers(Handle) != 0;
		::CloseHandle(Handle);
		if (!bFlushed || ::MoveFileExW(
				*Temporary, *Path,
				MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) == 0)
		{
			::DeleteFileW(*Temporary);
			return TransactionFail(OutError, FString::Printf(
				TEXT("settings durable replacement failed: %s"), *Path));
		}
		return true;
#else
		if (!FFileHelper::SaveArrayToFile(Bytes, *Temporary) ||
			!IFileManager::Get().Move(*Path, *Temporary, true, true, false, true))
		{
			IFileManager::Get().Delete(*Temporary, false, true, true);
			return TransactionFail(OutError, TEXT("settings atomic replacement failed"));
		}
		return true;
#endif
	}

	bool DeleteOptional(const FString& Path, FString& OutError)
	{
#if PLATFORM_WINDOWS
		if (::DeleteFileW(*Path) != 0) { return true; }
		const DWORD Error = ::GetLastError();
		if (Error == ERROR_FILE_NOT_FOUND || Error == ERROR_PATH_NOT_FOUND) { return true; }
		return TransactionFail(OutError, FString::Printf(
			TEXT("settings file could not be removed (%lu): %s"),
			static_cast<uint32>(Error), *Path));
#else
		if (!IFileManager::Get().FileExists(*Path) ||
			IFileManager::Get().Delete(*Path, false, true, true)) { return true; }
		return TransactionFail(OutError, TEXT("settings file could not be removed"));
#endif
	}

	bool MoveNoReplace(const FString& Source, const FString& Destination, FString& OutError)
	{
#if PLATFORM_WINDOWS
		if (::MoveFileExW(*Source, *Destination, MOVEFILE_WRITE_THROUGH) != 0)
		{
			HANDLE Handle = ::CreateFileW(
				*Destination, FILE_WRITE_ATTRIBUTES,
				FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
				nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
			DWORD TimestampError = ERROR_SUCCESS;
			if (Handle != INVALID_HANDLE_VALUE)
			{
				FILETIME Now;
				::GetSystemTimeAsFileTime(&Now);
				if (::SetFileTime(Handle, nullptr, nullptr, &Now) == 0)
				{
					TimestampError = ::GetLastError();
				}
				::CloseHandle(Handle);
			}
			else
			{
				TimestampError = ::GetLastError();
			}
			if (TimestampError != ERROR_SUCCESS)
			{
				UE_LOG(LogMattekarSettingsBootstrap, Warning,
					TEXT("Settings quarantine timestamp refresh failed (%lu): %s"),
					static_cast<uint32>(TimestampError), *Destination);
			}
			return true;
		}
		return TransactionFail(OutError, FString::Printf(
			TEXT("settings quarantine move failed (%lu): %s"),
			static_cast<uint32>(::GetLastError()), *Source));
#else
		if (IFileManager::Get().Move(*Destination, *Source, false, true, false, true))
		{
			IFileManager::Get().SetTimeStamp(*Destination, FDateTime::UtcNow());
			return true;
		}
		return TransactionFail(OutError, TEXT("settings quarantine move failed"));
#endif
	}

	bool RestoreQuarantine(
		const FString& Root,
		const FString& Suffix,
		bool bGameUser,
		bool bMattekarUser,
		bool bJournal,
		FString& OutError)
	{
		const FString Names[] = {
			FMattekarSettingsApplyJournal::GameUserName(),
			FMattekarSettingsApplyJournal::MattekarUserName(),
			FMattekarSettingsApplyJournal::JournalName()};
		const bool Selected[] = {bGameUser, bMattekarUser, bJournal};
		for (int32 Index = 0; Index < UE_ARRAY_COUNT(Names); ++Index)
		{
			if (!Selected[Index]) { continue; }
			const FString QuarantinePath = RootPath(
				Root, Names[Index] + TEXT(".quarantine.") + Suffix);
			if (!PathExists(QuarantinePath)) { continue; }
			const FString ActivePath = RootPath(Root, Names[Index]);
			if (IFileManager::Get().DirectoryExists(*ActivePath))
			{
				if (!IFileManager::Get().DeleteDirectory(*ActivePath, false, true))
				{
					return TransactionFail(OutError, FString::Printf(
						TEXT("settings quarantine rollback could not remove active directory: %s"),
						*ActivePath));
				}
			}
			else if (!DeleteOptional(ActivePath, OutError))
			{
				return false;
			}
			if (::MoveFileExW(*QuarantinePath, *ActivePath, MOVEFILE_WRITE_THROUGH) == 0)
			{
				return TransactionFail(OutError, FString::Printf(
					TEXT("settings quarantine rollback failed (%lu): %s"),
					static_cast<uint32>(::GetLastError()), *QuarantinePath));
			}
		}
		return true;
	}

	bool ReadActivePair(
		const FString& Root,
		FPairBytes& Out,
		FString& OutError,
		bool* bOutCorrupt)
	{
		bool bGameCorrupt = false;
		bool bMattekarCorrupt = false;
		const bool bRead = ReadOptionalFile(
			RootPath(Root, FMattekarSettingsApplyJournal::GameUserName()),
			FMattekarSettingsApplyJournal::MaximumSettingsFileBytes,
			Out.GameUser, OutError, &bGameCorrupt) &&
			ReadOptionalFile(
				RootPath(Root, FMattekarSettingsApplyJournal::MattekarUserName()),
				FMattekarSettingsApplyJournal::MaximumSettingsFileBytes,
				Out.MattekarUser, OutError, &bMattekarCorrupt);
		if (bOutCorrupt != nullptr)
		{
			*bOutCorrupt = bGameCorrupt || bMattekarCorrupt;
		}
		return bRead;
	}

	bool PublishRecord(
		const FString& Root,
		const FMattekarSettingsApplyRecord& Record,
		FString& OutError)
	{
		TArray<uint8> Bytes;
		return FMattekarSettingsApplyJournal::EncodeRecord(Record, Bytes, OutError) &&
			AtomicWrite(JournalPath(Root), Bytes, OutError);
	}

	bool ReadRecord(
		const FString& Root,
		FMattekarSettingsApplyRecord& OutRecord,
		bool& bOutExists,
		FString& OutError,
		bool* bOutCorrupt)
	{
		if (bOutCorrupt != nullptr) { *bOutCorrupt = false; }
		FOptionalBytes Bytes;
		bool bFileCorrupt = false;
		if (!ReadOptionalFile(
			JournalPath(Root), FMattekarSettingsApplyJournal::MaximumJournalBytes,
			Bytes, OutError, &bFileCorrupt))
		{
			if (bOutCorrupt != nullptr) { *bOutCorrupt = bFileCorrupt; }
			return false;
		}
		bOutExists = Bytes.IsSet();
		if (!bOutExists) { return true; }
		if (!FMattekarSettingsApplyJournal::ParseRecord(
			Bytes.GetValue(), OutRecord, OutError))
		{
			if (bOutCorrupt != nullptr) { *bOutCorrupt = true; }
			return false;
		}
		return true;
	}

	bool ReadRetainedPair(
		const FString& Root,
		uint64 TransactionId,
		const TCHAR* Kind,
		FPairBytes& Out,
		FString& OutError)
	{
		FString GamePath;
		FString MattekarPath;
		FMattekarSettingsApplyJournal::GetTransactionPairPaths(
			TransactionId, Kind, GamePath, MattekarPath);
		bool bGameCorrupt = false;
		if (!ReadOptionalFile(
				RootPath(Root, GamePath),
				FMattekarSettingsApplyJournal::MaximumSettingsFileBytes,
				Out.GameUser, OutError, &bGameCorrupt))
		{
			if (bGameCorrupt) { OutError.Reset(); }
			return bGameCorrupt;
		}
		bool bMattekarCorrupt = false;
		if (!ReadOptionalFile(
				RootPath(Root, MattekarPath),
				FMattekarSettingsApplyJournal::MaximumSettingsFileBytes,
				Out.MattekarUser, OutError, &bMattekarCorrupt))
		{
			if (bMattekarCorrupt) { OutError.Reset(); }
			return bMattekarCorrupt;
		}
		return true;
	}
}
