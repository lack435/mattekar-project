#include <windows.h>
#include <cassert>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>

// Run the real fix against a fake client image holding the alignment idiom at every site.
// On x86 one site also holds a callable copy of PStringBase<char>::UnPack's alignment
// (0x4FD527-0x4FD53F), so the test runs the bytes it patches on cursors above 2 GiB.
static HMODULE TestClientModule = nullptr;
static char LastLog[256]{};

static HMODULE WINAPI TestGetModuleHandleA(LPCSTR)
{
	return TestClientModule;
}

void AcBridge_DiagLogf(const char* Format, ...)
{
	va_list Arguments;
	va_start(Arguments, Format);
	vsnprintf(LastLog, sizeof(LastLog), Format, Arguments);
	va_end(Arguments);
}

#define GetModuleHandleA TestGetModuleHandleA
#include "../src/pointer_align_fix.cpp"
#undef GetModuleHandleA

static uint8_t* Image = nullptr;

// and ecx, 0x80000003 ; jns +5 ; dec ecx ; or ecx, -4 ; inc ecx
static const uint8_t EcxIdiom[] = {0x81, 0xE1, 0x03, 0x00, 0x00, 0x80, 0x79, 0x05, 0x49, 0x83, 0xC9, 0xFC, 0x41};
// and eax, 0x80000003 ; mov [esp+0xC], ecx ; jns +5 ; dec eax ; or eax, -4 ; inc eax
static const uint8_t EaxIdiomWithGap[] = {0x25, 0x03, 0x00, 0x00, 0x80, 0x89, 0x4C, 0x24, 0x0C,
										  0x79, 0x05, 0x48, 0x83, 0xC8, 0xFC, 0x40};
// je +7 ; mov eax, 4 ; sub eax, ecx -- the padding from the remainder
static const uint8_t EcxPad[] = {0x74, 0x07, 0xB8, 0x04, 0x00, 0x00, 0x00, 0x2B, 0xC1};
// je +11 ; mov esi, [esp+0xC] ; mov ecx, 4 ; sub ecx, eax
static const uint8_t EaxPadWithGap[] = {0x74, 0x0B, 0x8B, 0x74, 0x24, 0x0C, 0xB9, 0x04, 0x00, 0x00, 0x00, 0x2B, 0xC8};
static const uint32_t PStringAlignRva = 0x0FD52B;

static uint8_t MaskHighByte(size_t Index)
{
	const uint8_t* Site = Image + SiteRvas[Index];
	return Site[Site[0] == 0x25 ? 4 : 5];
}

static bool AllMasks(uint8_t Value)
{
	for (size_t Index = 0; Index < SiteCount; ++Index)
	{
		if (MaskHighByte(Index) != Value)
		{
			return false;
		}
	}
	return true;
}

#if defined(_M_IX86)
using AlignFunction = uint32_t(__cdecl*)(uint32_t);

static AlignFunction PStringAlign()
{
	return reinterpret_cast<AlignFunction>(Image + PStringAlignRva - 6);
}

static void CheckAlignment(bool bExpectFixed)
{
	const uint32_t Bases[] = {0x00274A90u, 0x7FFFFFF0u, 0x80000000u, 0x85274A90u, 0xFFFFFFE0u};
	for (const uint32_t Base : Bases)
	{
		for (uint32_t Residue = 0; Residue < 4; ++Residue)
		{
			const uint32_t Cursor = Base + Residue;
			const uint32_t Aligned = (Cursor + 3u) & ~3u;
			const bool bHigh = Cursor >= 0x80000000u;
			// Retail overshoots by 4 only for a misaligned cursor above 2 GiB.
			const uint32_t Expected = (bHigh && Residue != 0 && !bExpectFixed) ? Aligned + 4u : Aligned;
			assert(PStringAlign()(Cursor) == Expected);
		}
	}
	// The cursor end from the dump in #4059.
	assert(PStringAlign()(0x85274A91u) == (bExpectFixed ? 0x85274A94u : 0x85274A98u));
}
#endif

int main()
{
	const size_t ImageSize = SiteRvas[SiteCount - 1] + 64;
	Image = static_cast<uint8_t*>(
		VirtualAlloc(nullptr, ImageSize, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
	assert(Image);
	TestClientModule = reinterpret_cast<HMODULE>(Image);
	size_t EaxSite = 0;
	for (size_t Index = 0; Index < SiteCount; ++Index)
	{
		if (Index % 7 == 3)
		{
			std::memcpy(Image + SiteRvas[Index], EaxIdiomWithGap, sizeof(EaxIdiomWithGap));
			std::memcpy(Image + SiteRvas[Index] + sizeof(EaxIdiomWithGap), EaxPadWithGap, sizeof(EaxPadWithGap));
			EaxSite = Index;
		}
		else
		{
			std::memcpy(Image + SiteRvas[Index], EcxIdiom, sizeof(EcxIdiom));
			std::memcpy(Image + SiteRvas[Index] + sizeof(EcxIdiom), EcxPad, sizeof(EcxPad));
		}
	}
	// mov eax, [esp+4] ; mov ecx, eax ; <idiom> ; je +5 ; sub eax, ecx ; add eax, 4 ; ret
	const uint8_t Prologue[] = {0x8B, 0x44, 0x24, 0x04, 0x8B, 0xC8};
	const uint8_t Epilogue[] = {0x74, 0x05, 0x2B, 0xC1, 0x83, 0xC0, 0x04, 0xC3};
	std::memcpy(Image + PStringAlignRva - sizeof(Prologue), Prologue, sizeof(Prologue));
	std::memcpy(Image + PStringAlignRva, EcxIdiom, sizeof(EcxIdiom));
	std::memcpy(Image + PStringAlignRva + sizeof(EcxIdiom), Epilogue, sizeof(Epilogue));
	FlushInstructionCache(GetCurrentProcess(), Image, ImageSize);
	assert(AllMasks(0x80));
#if defined(_M_IX86)
	CheckAlignment(false);
#endif

	// A site that is not the idiom (another client build) refuses the whole fix.
	uint8_t* Corrupt = Image + SiteRvas[SiteCount - 1] + sizeof(EcxIdiom) - 1;
	*Corrupt = 0x90;
	AcBridge_StartPointerAlignFix();
	assert(AllMasks(0x80));
	assert(std::strstr(LastLog, "refused") && std::strstr(LastLog, "0x2B394E"));
	*Corrupt = 0x41;

	// So does the same idiom whose remainder is not used as an alignment pad.
	uint8_t* Consumer = Image + SiteRvas[SiteCount - 1] + sizeof(EcxIdiom) + sizeof(EcxPad) - 1;
	*Consumer = 0xC2; // sub eax, edx
	AcBridge_StartPointerAlignFix();
	assert(AllMasks(0x80));
	assert(std::strstr(LastLog, "refused") && std::strstr(LastLog, "0x2B394E"));
	*Consumer = 0xC1;

	// ...a je that lands inside the padding it should skip...
	uint8_t* JeDisplacement = Image + SiteRvas[SiteCount - 1] + sizeof(EcxIdiom) + 1;
	*JeDisplacement = 0x03;
	AcBridge_StartPointerAlignFix();
	assert(AllMasks(0x80));
	assert(std::strstr(LastLog, "refused") && std::strstr(LastLog, "0x2B394E"));
	*JeDisplacement = 0x07;

	// ...and an interleaved instruction that sets the flags the jns tests (test ecx, ecx).
	uint8_t* Interleaved = Image + SiteRvas[3] + 5;
	assert(Image[SiteRvas[3]] == 0x25);
	Interleaved[0] = 0x85;
	AcBridge_StartPointerAlignFix();
	assert(AllMasks(0x80));
	assert(std::strstr(LastLog, "refused"));
	Interleaved[0] = 0x89;

	// A site an earlier bridge left unsigned is accepted, and not reverted as ours.
	const size_t LeftOver = 11; // an ecx-form site: its mask byte is at +5
	Image[SiteRvas[LeftOver] + 5] = 0x00;

	AcBridge_StartPointerAlignFix();
	assert(AllMasks(0x00));
	assert(std::strstr(LastLog, "189 of 190 sites patched (0 failed)"));
	assert(MaskHighByte(EaxSite) == 0x00);
#if defined(_M_IX86)
	CheckAlignment(true);
#endif

	AcBridge_StopPointerAlignFix();
	assert(MaskHighByte(LeftOver) == 0x00);
	Image[SiteRvas[LeftOver] + 5] = 0x80;
	assert(AllMasks(0x80));
#if defined(_M_IX86)
	CheckAlignment(false);
#endif

	// A Start after the unload's Stop leaves the client alone.
	AcBridge_StartPointerAlignFix();
	assert(AllMasks(0x80));

	VirtualFree(Image, 0, MEM_RELEASE);
	std::puts("pointer_align_fix_test: ok");
	return 0;
}
