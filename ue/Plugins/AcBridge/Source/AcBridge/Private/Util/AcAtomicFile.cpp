#include "Util/AcAtomicFile.h"

#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/Paths.h"

#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <Windows.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

namespace
{
	bool ReplaceWithFlushedTemporary(const FString& Destination, const FString& Source)
	{
#if PLATFORM_WINDOWS
		return ::MoveFileExW(*Source, *Destination,
			MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
#else
		return IFileManager::Get().Move(*Destination, *Source, true, true, false, true);
#endif
	}
}

AcUtil::EAcAtomicWriteResult AcUtil::AcWriteFileAtomically(
	const FString& Path, TArrayView<const uint8> Bytes)
{
	IPlatformFile& Files = FPlatformFileManager::Get().GetPlatformFile();
	if (!Files.CreateDirectoryTree(*FPaths::GetPath(Path)))
	{
		return EAcAtomicWriteResult::DirectoryFailed;
	}
	const FString Temporary = Path + TEXT(".tmp");
	TUniquePtr<IFileHandle> Handle(Files.OpenWrite(*Temporary, false, false));
	if (!Handle || !Handle->Write(Bytes.GetData(), Bytes.Num()) || !Handle->Flush(true))
	{
		Handle.Reset();
		Files.DeleteFile(*Temporary);
		return EAcAtomicWriteResult::WriteFailed;
	}
	Handle.Reset();
	if (!ReplaceWithFlushedTemporary(Path, Temporary))
	{
		Files.DeleteFile(*Temporary);
		return EAcAtomicWriteResult::PublishFailed;
	}
	return EAcAtomicWriteResult::Written;
}
