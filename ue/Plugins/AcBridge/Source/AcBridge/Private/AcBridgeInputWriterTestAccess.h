#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "AcBridgeInputWriter.h"

#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <windows.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

/** Points a writer at a caller-owned shared block, with an unnamed input mutex of its own. */
struct FAcBridgeInputWriterTestAccess
{
	static bool Attach(FAcBridgeInputWriter& Writer, AcBridgeShared* Shared)
	{
#if PLATFORM_WINDOWS
		Writer.Shared = Shared;
		Writer.InputMutexHandle = ::CreateMutexW(nullptr, 0, nullptr);
		return Writer.InputMutexHandle != nullptr;
#else
		return false;
#endif
	}

	static void Detach(FAcBridgeInputWriter& Writer)
	{
#if PLATFORM_WINDOWS
		Writer.Shared = nullptr;
		if (Writer.InputMutexHandle != nullptr)
		{
			::CloseHandle(static_cast<HANDLE>(Writer.InputMutexHandle));
			Writer.InputMutexHandle = nullptr;
		}
#endif
	}
};

#endif
