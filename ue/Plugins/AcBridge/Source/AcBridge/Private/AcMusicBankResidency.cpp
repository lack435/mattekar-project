#include "AcMusicBankResidency.h"

#include "Containers/Array.h"
#include "HAL/CriticalSection.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/ScopeLock.h"
#include "Templates/AlignmentTemplates.h"

#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"

// Banks load and release on their own tasks (tests load several), so each quota change is a
// read-modify-write of the process's working-set limits that must not interleave with another.
static FCriticalSection GAcMusicWorkingSetMutex;

// Moves the minimum only: VirtualLock may lock no more than that. Windows trims the process to the
// maximum inside this very call, even though the maximum is not enforced afterwards, so one near the
// minimum threw the whole game out of its working set and every thread, audio included, stalled on
// page faults (#10168). The machine's whole memory is a maximum no process can be over.
// Windows documents a limit of the available pages less 512 but takes this and far more (1 TB too), and
// a maximum from the memory free now would trim again on a full machine. If a Windows did refuse, the
// pages are only touched, as below.
static bool AdjustAcMusicWorkingSet(int64 DeltaBytes)
{
	FScopeLock Lock(&GAcMusicWorkingSetMutex);
	SIZE_T Minimum = 0;
	SIZE_T Maximum = 0;
	DWORD Flags = 0;
	if (!::GetProcessWorkingSetSizeEx(::GetCurrentProcess(), &Minimum, &Maximum, &Flags))
	{
		return false;
	}
	const int64 NewMinimum = FMath::Max<int64>(static_cast<int64>(Minimum) + DeltaBytes, 0);
	MEMORYSTATUSEX Memory{};
	Memory.dwLength = sizeof(Memory);
	if (!::GlobalMemoryStatusEx(&Memory))
	{
		return false;
	}
	const int64 NewMaximum = FMath::Max3(static_cast<int64>(Memory.ullTotalPhys), static_cast<int64>(Maximum), NewMinimum);
	return ::SetProcessWorkingSetSizeEx(::GetCurrentProcess(), static_cast<SIZE_T>(NewMinimum),
		static_cast<SIZE_T>(NewMaximum), Flags) != 0;
}
#endif

int64 PinAcMusicBankPages(TConstArrayView<TConstArrayView<uint8>> Openings)
{
#if PLATFORM_WINDOWS
	SYSTEM_INFO System{};
	::GetSystemInfo(&System);
	const int64 PageSize = System.dwPageSize;
	TArray<WIN32_MEMORY_RANGE_ENTRY> Ranges;
	Ranges.Reserve(Openings.Num());
	int64 QuotaBytes = 0;
	for (const TConstArrayView<uint8>& Opening : Openings)
	{
		WIN32_MEMORY_RANGE_ENTRY& Range = Ranges.AddDefaulted_GetRef();
		Range.VirtualAddress = const_cast<uint8*>(Opening.GetData());
		Range.NumberOfBytes = static_cast<SIZE_T>(Opening.Num());
		// A range that does not start on a page boundary spans one page more than its length.
		QuotaBytes += Align(static_cast<int64>(Opening.Num()), PageSize) + PageSize;
	}
	if (Ranges.IsEmpty())
	{
		return 0;
	}
	// Large concurrent reads instead of one fault per page; VirtualLock below waits for the rest.
	::PrefetchVirtualMemory(::GetCurrentProcess(), static_cast<ULONG_PTR>(Ranges.Num()), Ranges.GetData(), 0);
	if (AdjustAcMusicWorkingSet(QuotaBytes))
	{
		int32 Locked = 0;
		while (Locked < Ranges.Num() && ::VirtualLock(Ranges[Locked].VirtualAddress, Ranges[Locked].NumberOfBytes))
		{
			++Locked;
		}
		if (Locked == Ranges.Num())
		{
			return QuotaBytes;
		}
		for (int32 Index = 0; Index < Locked; ++Index)
		{
			::VirtualUnlock(Ranges[Index].VirtualAddress, Ranges[Index].NumberOfBytes);
		}
		AdjustAcMusicWorkingSet(-QuotaBytes);
	}
#endif
	for (const TConstArrayView<uint8>& Opening : Openings)
	{
		constexpr int32 SmallestPage = 4096;
		for (int32 Offset = 0; Offset < Opening.Num(); Offset += SmallestPage)
		{
			static_cast<void>(*static_cast<const volatile uint8*>(&Opening[Offset]));
		}
	}
	return 0;
}

void UnpinAcMusicBankPages(int64 PinnedBytes)
{
#if PLATFORM_WINDOWS
	if (PinnedBytes > 0)
	{
		AdjustAcMusicWorkingSet(-PinnedBytes);
	}
#endif
}
