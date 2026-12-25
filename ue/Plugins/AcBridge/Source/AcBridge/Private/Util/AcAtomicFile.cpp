#include "Util/AcAtomicFile.h"

#include "AcBridgeLog.h"
#include "AcFirstUseWaits.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"

#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <Windows.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

// Antivirus scanners and backup tools hold a freshly written file open for a moment; a few short
// retries ride that out without stalling a save noticeably.
static constexpr int32 AcFileRetryAttempts = 5;
static constexpr float AcFileRetryDelaySeconds = 0.05f;

#if PLATFORM_WINDOWS
static bool IsTransientFileError(const DWORD Error)
{
	return Error == ERROR_SHARING_VIOLATION || Error == ERROR_LOCK_VIOLATION || Error == ERROR_ACCESS_DENIED;
}
#endif

static bool ReplaceWithFlushedTemporary(const FString& Destination, const FString& Source)
{
#if PLATFORM_WINDOWS
	DWORD Error = ERROR_SUCCESS;
	for (int32 Attempt = 0; Attempt < AcFileRetryAttempts; ++Attempt)
	{
		if (::MoveFileExW(*Source, *Destination, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0)
		{
			return true;
		}
		Error = ::GetLastError();
		if (!IsTransientFileError(Error))
		{
			break;
		}
		FPlatformProcess::Sleep(AcFileRetryDelaySeconds);
	}
	UE_LOG(LogAcBridge, Warning, TEXT("AtomicFile: could not replace %s (Win32 error %u)"), *Destination,
		static_cast<uint32>(Error));
	return false;
#else
	return IFileManager::Get().Move(*Destination, *Source, true, true, false, true);
#endif
}

FString AcUtil::AcUniqueTemporaryPath(const FString& Destination)
{
	// Unique per process and write, so a temporary an earlier (perhaps elevated) run left behind can
	// never block this one.
	return FString::Printf(TEXT("%s.%u.%s.tmp"), *Destination, FPlatformProcess::GetCurrentProcessId(),
		*FGuid::NewGuid().ToString(EGuidFormats::Digits));
}

bool AcUtil::AcReadFileWithRetry(const FString& Path, TArray<uint8>& OutBytes, int64 MaximumBytes)
{
	OutBytes.Reset();
	IPlatformFile& Files = FPlatformFileManager::Get().GetPlatformFile();
	for (int32 Attempt = 0; Attempt < AcFileRetryAttempts; ++Attempt)
	{
		if (Attempt > 0)
		{
			FPlatformProcess::Sleep(AcFileRetryDelaySeconds);
		}
		TUniquePtr<IFileHandle> Handle(Files.OpenRead(*Path));
		if (!Handle)
		{
			if (!Files.FileExists(*Path))
			{
				return false;
			}
			continue;
		}
		const int64 Size = Handle->Size();
		if (Size < 0 || Size > MaximumBytes)
		{
			return false;
		}
		OutBytes.SetNumUninitialized(static_cast<int32>(Size));
		if (Size == 0 || Handle->Read(OutBytes.GetData(), Size))
		{
			return true;
		}
		OutBytes.Reset();
	}
	return false;
}

AcUtil::EAcAtomicWriteResult AcUtil::AcWriteFileAtomically(
	const FString& Path, TArrayView<const uint8> Bytes)
{
	const AcFirstUseWaits::FFileWrite Timed(Path);
	// Resolve relative segments once, before both the platform-file write and the native rename.
	const FString Destination = FPaths::ConvertRelativePathToFull(Path);
	IPlatformFile& Files = FPlatformFileManager::Get().GetPlatformFile();
	if (!Files.CreateDirectoryTree(*FPaths::GetPath(Destination)))
	{
		return EAcAtomicWriteResult::DirectoryFailed;
	}
	const FString Temporary = AcUniqueTemporaryPath(Destination);
	TUniquePtr<IFileHandle> Handle(Files.OpenWrite(*Temporary, false, false));
	if (!Handle || !Handle->Write(Bytes.GetData(), Bytes.Num()) || !Handle->Flush(true))
	{
		Handle.Reset();
		Files.DeleteFile(*Temporary);
		return EAcAtomicWriteResult::WriteFailed;
	}
	Handle.Reset();
	if (!ReplaceWithFlushedTemporary(Destination, Temporary))
	{
		Files.DeleteFile(*Temporary);
		return EAcAtomicWriteResult::PublishFailed;
	}
	return EAcAtomicWriteResult::Written;
}
