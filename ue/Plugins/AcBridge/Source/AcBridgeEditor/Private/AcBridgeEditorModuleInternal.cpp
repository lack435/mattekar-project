#include "AcBridgeEditorModuleInternal.h"
#include "AcBridgeEditorLog.h"

#include "AcBridgeReaderTypes.h" // AC_BRIDGE_SHMEM_NAME* (the IPC contract's section names)
#include "Misc/Paths.h"

#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <windows.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

DEFINE_LOG_CATEGORY(LogAcBridgeHarness);
DEFINE_LOG_CATEGORY(LogAcBridgeEditor);

namespace AcBridgeEditorModulePrivate
{
	const FName AcBridgeHarnessTabName(TEXT("AcBridgeHarness"));

	FString RepoRoot()
	{
		FString Root = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectDir(), TEXT("..")));
		FPaths::NormalizeDirectoryName(Root);
		return Root;
	}

	bool IsProductionBridgePresent()
	{
#if PLATFORM_WINDOWS
		for (const char* SectionName : { AC_BRIDGE_SHMEM_NAME, AC_BRIDGE_SHMEM_NAME_LOCAL })
		{
			if (HANDLE Handle = OpenFileMappingA(FILE_MAP_READ, false, SectionName))
			{
				CloseHandle(Handle);
				return true;
			}
		}
#endif
		return false;
	}
}
