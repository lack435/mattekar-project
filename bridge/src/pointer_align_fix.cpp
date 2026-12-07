// pointer_align_fix.cpp -- unsigned cursor alignment in acclient.exe (issue #4059).
//
// Each site is MSVC's expansion of a signed `ptr % 4` that pads a pack/unpack cursor
// (re/offsets/pointer-alignment.md); PStringBase<char>::UnPack's, at 0x4FD52B, is:
//
//     0x4FD527  mov  eax, [ebx]          ; cursor
//     0x4FD529  mov  ecx, eax
//     0x4FD52B  and  ecx, 0x80000003     ; 81 E1 03 00 00 80
//     0x4FD531  jns  0x4FD538            ; 79 05
//     0x4FD533  dec  ecx                 ; 49        \  sign fix-up: a negative
//     0x4FD534  or   ecx, 0xFFFFFFFC     ; 83 C9 FC   | operand gets a remainder
//     0x4FD537  inc  ecx                 ; 41        /  in -3..-1
//     0x4FD538  je   0x4FD541            ; already aligned
//     0x4FD53A  sub  eax, ecx
//     0x4FD53C  add  eax, 4
//     0x4FD53F  mov  [ebx], eax
//
// A cursor at 0x85274A91 gives -3, so it lands on 0x85274A98, not 0x85274A94. The fix
// clears the mask's top byte (80 -> 00): the `and` then yields 0..3, the `jns` is always
// taken and the sign fix-up never runs. For an operand below 0x80000000 the `and` produced
// the same value before, so ordinary low-address decoding is untouched.
//
// Live code patching: each store is one immediate byte of an instruction whose length and
// encoding are otherwise unchanged, so another thread fetches the old or the new
// instruction, never a torn one (fps_unthrottle.cpp makes the same one-byte change).
// FlushInstructionCache covers cross-core coherence.

#include <windows.h>
#include "client_module.h"
#include <cstdint>
#include <cstring>
#include "pointer_align_fix.h"
#include "diag_log.h"

// RVAs (off the fixed 0x400000 base) of each alignment site's `and r32, 0x80000003`, as
// re/tools/pointer_align_census.py lists them for the 2015 client.
static const uint32_t SiteRvas[] = {
	0x0FD1B6, 0x0FD42D, 0x0FD52B, 0x0FD6E1, 0x100616, 0x100BA1, 0x100C92, 0x101018,
	0x101201, 0x10A284, 0x11E8A4, 0x11ED62, 0x11FEDC, 0x12009F, 0x12173C, 0x121ED3,
	0x122382, 0x122483, 0x12709D, 0x1271A6, 0x132085, 0x132E78, 0x13481C, 0x1348D2,
	0x134B48, 0x134C96, 0x152911, 0x152C36, 0x1A7CC1, 0x1A7D2C, 0x1A7DAD, 0x1ACD64,
	0x1ACFCC, 0x1B0183, 0x1D5725, 0x1D5DC3, 0x2A1E06, 0x2A1E40, 0x2A1E80, 0x2A20A6,
	0x2A20E0, 0x2A2120, 0x2A23A6, 0x2A23E2, 0x2A24B8, 0x2A2588, 0x2A2658, 0x2A2726,
	0x2A2762, 0x2A28C8, 0x2A2D56, 0x2A2D90, 0x2A2DCE, 0x2A2E0E, 0x2A2E4E, 0x2A2E8E,
	0x2A2ECE, 0x2A2F0E, 0x2A2F4E, 0x2A2F8E, 0x2A2FCE, 0x2A300E, 0x2A304E, 0x2A308E,
	0x2A30CE, 0x2A3110, 0x2A31E6, 0x2A3222, 0x2A3905, 0x2A3ED6, 0x2A3F12, 0x2A3FE8,
	0x2A40B8, 0x2A4968, 0x2A4AC8, 0x2A4B96, 0x2A4BD2, 0x2A4CA8, 0x2A4D78, 0x2A4ED9,
	0x2A5089, 0x2A5179, 0x2A51B3, 0x2A5207, 0x2A5542, 0x2A64C8, 0x2A6628, 0x2A66F8,
	0x2A6F48, 0x2A7018, 0x2A70E8, 0x2A71B8, 0x2A7288, 0x2A7358, 0x2A77A2, 0x2A7958,
	0x2A7C68, 0x2A7D38, 0x2A8168, 0x2A8238, 0x2A86C2, 0x2A8882, 0x2A8C82, 0x2A8D69,
	0x2A8F06, 0x2A8F42, 0x2A9016, 0x2A9052, 0x2A9126, 0x2A9162, 0x2A9236, 0x2A9272,
	0x2A9518, 0x2A95E8, 0x2A99C6, 0x2A9A02, 0x2A9AD6, 0x2A9B10, 0x2A9B4E, 0x2A9B90,
	0x2A9D88, 0x2AA208, 0x2AA2D8, 0x2AA3A6, 0x2AA3E2, 0x2AA4B6, 0x2AA4F2, 0x2AA769,
	0x2AA7A3, 0x2AA899, 0x2AAA48, 0x2AAB18, 0x2AABE6, 0x2AAC20, 0x2AAC60, 0x2AAD36,
	0x2AAD70, 0x2AADB0, 0x2AAFE9, 0x2AB0D9, 0x2AB12C, 0x2AB689, 0x2AB768, 0x2AB838,
	0x2AB908, 0x2ABA68, 0x2ABC69, 0x2ABDD8, 0x2ABEA8, 0x2AC3E2, 0x2AC819, 0x2AC8F8,
	0x2AC9C6, 0x2ACA02, 0x2ACAD6, 0x2ACB10, 0x2ACB50, 0x2ACC28, 0x2ACCF6, 0x2ACD30,
	0x2ACD70, 0x2ACE46, 0x2ACE80, 0x2ACEC0, 0x2ACF96, 0x2ACFD2, 0x2AD0A6, 0x2AD0E0,
	0x2AD11E, 0x2AD160, 0x2AD236, 0x2AD270, 0x2AD2B0, 0x2AD388, 0x2AD456, 0x2AD492,
	0x2AE0A6, 0x2AE0E2, 0x2AE2D8, 0x2AE9F9, 0x2AEB22, 0x2AEB5E, 0x2B0798, 0x2B0866,
	0x2B08A0, 0x2B08E0, 0x2B0A78, 0x2B0C06, 0x2B0C42, 0x2B394E,
};
static const size_t SiteCount = sizeof(SiteRvas) / sizeof(SiteRvas[0]);
static const uint8_t SignedMaskHighByte = 0x80;
static const uint8_t UnsignedMaskHighByte = 0x00;
// The site rule, the same as re/tools/pointer_align_census.py's. The sign fix-up tail may
// follow the `and` after one interleaved mov, push or pop of at most MaxTailGap bytes; the
// `je` that skips an aligned cursor follows the tail directly or after one `pop`, and jumps
// past the padding; `mov r, 4` starts the padding after at most MaxPadGap bytes (a stack
// load) past the `je`. Every interleaved instruction leaves the flags the jumps test alone.
static const size_t MaxTailGap = 5;
static const size_t MaxPadGap = 4;

static uintptr_t ClientBase = 0;
static uint8_t HighByteOffsets[SiteCount]{};
static bool bSitePatched[SiteCount]{};
static bool bApplied = false;
static volatile bool bShuttingDown = false; // set by Stop; blocks a late Start

static bool IsPushOrPop(uint8_t Opcode)
{
	return Opcode >= 0x50 && Opcode <= 0x5F;
}

static bool IsPop(uint8_t Opcode)
{
	return Opcode >= 0x58 && Opcode <= 0x5F;
}

static bool IsMove(uint8_t Opcode)
{
	return Opcode >= 0x88 && Opcode <= 0x8B;
}

// The end of the padding `Code` computes from the remainder in `Register` -- `mov r, 4 ;
// sub r, Register` (after at most MaxPadGap bytes) or `sub cursor, Register ; add cursor, 4`
// -- or null when it computes none.
static const uint8_t* FindPaddingEnd(const uint8_t* Code, uint8_t Register)
{
	for (size_t Gap = 0; Gap <= MaxPadGap; ++Gap)
	{
		const uint8_t* Mov = Code + Gap;
		if (Mov[0] >= 0xB8 && Mov[0] <= 0xBF && Mov[1] == 0x04 && Mov[2] == 0x00 && Mov[3] == 0x00
			&& Mov[4] == 0x00)
		{
			const uint8_t Pad = static_cast<uint8_t>(Mov[0] - 0xB8);
			if (Mov[5] == 0x2B && Mov[6] == (0xC0 | (Pad << 3) | Register))
			{
				return Mov + 7;
			}
		}
	}
	if (Code[0] == 0x2B && (Code[1] & 0xC7) == (0xC0 | Register))
	{
		const uint8_t Cursor = static_cast<uint8_t>((Code[1] >> 3) & 7);
		if (Code[2] == 0x83 && Code[3] == 0xC0 + Cursor && Code[4] == 0x04)
		{
			return Code + 5;
		}
	}
	return nullptr;
}

// Whether `Je` is a `je rel8` that skips the padding computed from `Register` after it.
static bool SkipsPadding(const uint8_t* Je, uint8_t Register)
{
	if (Je[0] != 0x74)
	{
		return false;
	}
	const uint8_t* PaddingEnd = FindPaddingEnd(Je + 2, Register);
	const uint8_t* Target = Je + 2 + static_cast<int8_t>(Je[1]);
	return PaddingEnd && Target >= PaddingEnd;
}

// Whether `Site` is `and r32, 0x80000003` (or an already-cleared 0x00000003), the sign fix-up
// on the same register, the `je` past an aligned cursor and the padding computed from the
// remainder; OutHighByteOffset is where the mask's top byte is.
static bool ReadSite(const uint8_t* Site, uint8_t& OutHighByteOffset)
{
	uint8_t Register = 0;
	size_t Length = 0;
	if (Site[0] == 0x25 && Site[1] == 0x03 && Site[2] == 0x00 && Site[3] == 0x00)
	{
		Length = 5;
	}
	else if (Site[0] == 0x81 && Site[1] >= 0xE0 && Site[1] <= 0xE7 && Site[2] == 0x03
			 && Site[3] == 0x00 && Site[4] == 0x00)
	{
		Register = static_cast<uint8_t>(Site[1] - 0xE0);
		Length = 6;
	}
	else
	{
		return false;
	}
	const uint8_t HighByte = Site[Length - 1];
	if (HighByte != SignedMaskHighByte && HighByte != UnsignedMaskHighByte)
	{
		return false;
	}
	const uint8_t Tail[] = {0x79, 0x05, static_cast<uint8_t>(0x48 + Register), 0x83,
							static_cast<uint8_t>(0xC8 + Register), 0xFC,
							static_cast<uint8_t>(0x40 + Register)};
	const uint8_t* AfterMask = Site + Length;
	for (size_t Gap = 0; Gap <= MaxTailGap; ++Gap)
	{
		const uint8_t* TailStart = AfterMask + Gap;
		if (std::memcmp(TailStart, Tail, sizeof(Tail)) != 0)
		{
			continue;
		}
		const bool bGapKeepsFlags = Gap == 0 || IsPushOrPop(AfterMask[0]) || IsMove(AfterMask[0])
									|| (AfterMask[0] == 0x66 && IsMove(AfterMask[1]));
		const uint8_t* TailEnd = TailStart + sizeof(Tail);
		const bool bSkipsPadding = SkipsPadding(TailEnd, Register)
								   || (IsPop(TailEnd[0]) && SkipsPadding(TailEnd + 1, Register));
		if (bGapKeepsFlags && bSkipsPadding)
		{
			OutHighByteOffset = static_cast<uint8_t>(Length - 1);
			return true;
		}
		return false;
	}
	return false;
}

static bool WriteCodeByte(uintptr_t Address, uint8_t Value)
{
	uint8_t* Byte = reinterpret_cast<uint8_t*>(Address);
	DWORD OldProtect = 0;
	if (!VirtualProtect(Byte, 1, PAGE_EXECUTE_READWRITE, &OldProtect))
	{
		return false;
	}
	*Byte = Value;
	DWORD Ignored = 0;
	VirtualProtect(Byte, 1, OldProtect, &Ignored);
	FlushInstructionCache(GetCurrentProcess(), Byte, 1);
	return true;
}

// The index of the first site that does not hold the idiom, or SiteCount when all do;
// a site the client cannot read counts as not holding it.
static size_t FindMismatchedSite()
{
	for (size_t Index = 0; Index < SiteCount; ++Index)
	{
		bool bMatched = false;
		__try
		{
			bMatched = ReadSite(reinterpret_cast<const uint8_t*>(ClientBase + SiteRvas[Index]),
								HighByteOffsets[Index]);
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			bMatched = false;
		}
		if (!bMatched)
		{
			return Index;
		}
	}
	return SiteCount;
}

void AcBridge_StartPointerAlignFix()
{
	if (bApplied || bShuttingDown)
	{
		return;
	}
	ClientBase = reinterpret_cast<uintptr_t>(AcClientModule());
	// GetModuleHandleA takes the loader lock, so it can wait out an unload in progress;
	// a Stop that ran meanwhile wins (fps_unthrottle.cpp has the same ordering).
	if (!ClientBase || bShuttingDown)
	{
		return;
	}
	const size_t Mismatch = FindMismatchedSite();
	if (Mismatch != SiteCount)
	{
		AcBridge_DiagLogf("pointer-align fix refused: site %u (rva 0x%06X) does not hold the "
						  "expected instructions; nothing patched",
						  static_cast<unsigned>(Mismatch), SiteRvas[Mismatch]);
		return;
	}
	size_t Patched = 0;
	size_t Failed = 0;
	for (size_t Index = 0; Index < SiteCount; ++Index)
	{
		const uintptr_t HighByte = ClientBase + SiteRvas[Index] + HighByteOffsets[Index];
		if (*reinterpret_cast<const uint8_t*>(HighByte) != SignedMaskHighByte)
		{
			continue; // already unsigned, from an earlier bridge that could not revert
		}
		if (WriteCodeByte(HighByte, UnsignedMaskHighByte))
		{
			bSitePatched[Index] = true;
			++Patched;
		}
		else
		{
			++Failed;
		}
	}
	bApplied = true;
	AcBridge_DiagLogf("pointer-align fix: %u of %u sites patched (%u failed)",
					  static_cast<unsigned>(Patched), static_cast<unsigned>(SiteCount),
					  static_cast<unsigned>(Failed));
}

void AcBridge_StopPointerAlignFix()
{
	bShuttingDown = true;
	if (!bApplied)
	{
		return;
	}
	for (size_t Index = 0; Index < SiteCount; ++Index)
	{
		if (!bSitePatched[Index])
		{
			continue;
		}
		const uintptr_t HighByte = ClientBase + SiteRvas[Index] + HighByteOffsets[Index];
		if (*reinterpret_cast<const uint8_t*>(HighByte) == UnsignedMaskHighByte)
		{
			WriteCodeByte(HighByte, SignedMaskHighByte);
		}
		bSitePatched[Index] = false;
	}
	bApplied = false;
}
