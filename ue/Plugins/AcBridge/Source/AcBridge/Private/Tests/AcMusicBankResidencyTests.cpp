#if WITH_DEV_AUTOMATION_TESTS && PLATFORM_WINDOWS
#include "AcMusicBankResidency.h"
#include "Containers/Array.h"
#include "HAL/UnrealMemory.h"
#include "Misc/AutomationTest.h"
#include "Windows/WindowsHWrapper.h"
#include <psapi.h>

// How many of the block's pages this process can read without a page fault.
static int32 CountResidentPages(const uint8* Block, int32 Pages, int32 PageSize)
{
	TArray<PSAPI_WORKING_SET_EX_INFORMATION> Entries;
	Entries.SetNumZeroed(Pages);
	for (int32 Page = 0; Page < Pages; ++Page)
	{
		Entries[Page].VirtualAddress = const_cast<uint8*>(Block + static_cast<int64>(Page) * PageSize);
	}
	if (!::K32QueryWorkingSetEx(::GetCurrentProcess(), Entries.GetData(),
		static_cast<DWORD>(Entries.Num() * sizeof(PSAPI_WORKING_SET_EX_INFORMATION))))
	{
		return -1;
	}
	int32 Resident = 0;
	for (const PSAPI_WORKING_SET_EX_INFORMATION& Entry : Entries)
	{
		Resident += Entry.VirtualAttributes.Valid ? 1 : 0;
	}
	return Resident;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicBankResidencyTest,
	"Mattekar.Audio.Music.Samples.LockingTheBankLeavesTheWorkingSetAlone",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicBankResidencyTest::RunTest(const FString&)
{
	// #10168: raising the quota trimmed the whole process to about the bank's size, and so did giving
	// it back. A block standing for the rest of the game must stay resident through both.
	SYSTEM_INFO System{};
	::GetSystemInfo(&System);
	const int32 PageSize = static_cast<int32>(System.dwPageSize);
	constexpr int32 BlockPages = 16384;
	const SIZE_T BlockBytes = static_cast<SIZE_T>(BlockPages) * PageSize;
	uint8* Block = static_cast<uint8*>(::VirtualAlloc(nullptr, BlockBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
	uint8* Opening = static_cast<uint8*>(::VirtualAlloc(nullptr, PageSize * 4, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
	if (!TestNotNull(TEXT("The game's block is allocated"), Block) || !TestNotNull(TEXT("The opening is allocated"), Opening))
	{
		return false;
	}
	FMemory::Memset(Block, 1, BlockBytes);
	FMemory::Memset(Opening, 1, PageSize * 4);
	// Windows itself may take a few pages meanwhile; the trim took nearly all.
	constexpr int32 MostPages = BlockPages * 9 / 10;
	TestTrue(TEXT("The block starts resident"), CountResidentPages(Block, BlockPages, PageSize) > MostPages);

	const TConstArrayView<uint8> OpeningView(Opening, PageSize * 4);
	const int64 PinnedBytes = PinAcMusicBankPages(MakeArrayView(&OpeningView, 1));
	const int32 AfterPin = CountResidentPages(Block, BlockPages, PageSize);
	TestTrue(TEXT("The opening is locked"), PinnedBytes > 0);
	TestTrue(FString::Printf(TEXT("Locking leaves the block resident (%d of %d pages)"), AfterPin, BlockPages), AfterPin > MostPages);

	FMemory::Memset(Block, 2, BlockBytes);
	::VirtualFree(Opening, 0, MEM_RELEASE);
	UnpinAcMusicBankPages(PinnedBytes);
	const int32 AfterUnpin = CountResidentPages(Block, BlockPages, PageSize);
	TestTrue(FString::Printf(TEXT("Giving the quota back leaves the block resident (%d of %d pages)"), AfterUnpin, BlockPages),
		AfterUnpin > MostPages);
	::VirtualFree(Block, 0, MEM_RELEASE);
	return true;
}

#endif
