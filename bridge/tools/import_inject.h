// import_inject.h -- write a copy of the retail client that imports one extra DLL (#3127).
//
// MattekarHost's loader launch replaces today's remote injection (acinject's CreateRemoteThread +
// LoadLibraryW) with the ordinary Windows loader: a copy of acclient.exe, beside the original,
// carries one added import descriptor for the boot DLL, so the loader maps and initializes it
// before the client's entry point runs. The original acclient.exe is never modified and a plain
// retail launch is unaffected.
//
// The transform is a pure function over the PE file bytes (no process, no filesystem, no system
// calls) so bridge/tests/import_inject_test.cpp exercises it on a PE the test builds. It appends a
// new section holding a relocated copy of the import-descriptor array (the originals verbatim, so
// their thunks still point at the original tables in .rdata, plus one new descriptor and the null
// terminator), the new descriptor's lookup/address tables and name strings, then repoints the
// import data directory at the copy and grows the image. It is conservative: anything it does not
// recognize leaves OutError set and the buffer untouched, so the caller falls back rather than
// shipping a malformed client.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace import_inject {

struct Result {
    bool bOk = false;
    std::string Detail;  // one line, always set, safe to log (never a credential or a path)
};

namespace detail {

inline uint16_t Read16(const std::vector<unsigned char>& Image, size_t Offset) {
    return static_cast<uint16_t>(Image[Offset] | (Image[Offset + 1] << 8));
}

inline uint32_t Read32(const std::vector<unsigned char>& Image, size_t Offset) {
    return static_cast<uint32_t>(Image[Offset]) | (static_cast<uint32_t>(Image[Offset + 1]) << 8) |
           (static_cast<uint32_t>(Image[Offset + 2]) << 16) |
           (static_cast<uint32_t>(Image[Offset + 3]) << 24);
}

inline void Write16(std::vector<unsigned char>& Image, size_t Offset, uint16_t Value) {
    Image[Offset] = static_cast<unsigned char>(Value & 0xFF);
    Image[Offset + 1] = static_cast<unsigned char>((Value >> 8) & 0xFF);
}

inline void Write32(std::vector<unsigned char>& Image, size_t Offset, uint32_t Value) {
    Image[Offset] = static_cast<unsigned char>(Value & 0xFF);
    Image[Offset + 1] = static_cast<unsigned char>((Value >> 8) & 0xFF);
    Image[Offset + 2] = static_cast<unsigned char>((Value >> 16) & 0xFF);
    Image[Offset + 3] = static_cast<unsigned char>((Value >> 24) & 0xFF);
}

inline uint32_t AlignUp(uint32_t Value, uint32_t Alignment) {
    if (Alignment == 0) {
        return Value;
    }
    return (Value + Alignment - 1) / Alignment * Alignment;
}

// The subset of the PE header this transform needs, already bounds-checked against the buffer.
struct Layout {
    size_t NtHeaders = 0;        // offset of the PE signature
    size_t FileHeader = 0;       // offset of IMAGE_FILE_HEADER
    size_t OptionalHeader = 0;   // offset of IMAGE_OPTIONAL_HEADER32
    size_t SectionTable = 0;     // offset of the first IMAGE_SECTION_HEADER
    uint16_t SectionCount = 0;
    uint16_t OptionalHeaderSize = 0;
    uint32_t SectionAlignment = 0;
    uint32_t FileAlignment = 0;
    uint32_t SizeOfImage = 0;
    uint32_t SizeOfHeaders = 0;
    uint32_t ImportDirectoryRva = 0;
    uint32_t ImportDirectorySize = 0;
};

// Offsets within IMAGE_OPTIONAL_HEADER32 (PE32), from its start.
constexpr size_t kOptMagic = 0;
constexpr size_t kOptSectionAlignment = 32;
constexpr size_t kOptFileAlignment = 36;
constexpr size_t kOptSizeOfImage = 56;
constexpr size_t kOptSizeOfHeaders = 60;
constexpr size_t kOptCheckSum = 64;
constexpr size_t kOptNumberOfRvaAndSizes = 92;
constexpr size_t kOptDataDirectory = 96;          // array of {Rva, Size}
constexpr size_t kDirectoryEntryImport = 1;
constexpr size_t kDirectoryEntryBoundImport = 11;
constexpr size_t kSectionHeaderSize = 40;
constexpr size_t kImportDescriptorSize = 20;      // IMAGE_IMPORT_DESCRIPTOR
constexpr uint16_t kOptMagicPe32 = 0x10B;

inline bool Parse(const std::vector<unsigned char>& Image, Layout& Out, std::string& OutError) {
    if (Image.size() < 0x40) {
        OutError = "file is too small to be a PE";
        return false;
    }
    if (Image[0] != 'M' || Image[1] != 'Z') {
        OutError = "missing MZ signature";
        return false;
    }
    const uint32_t PeOffset = Read32(Image, 0x3C);
    // Widen to uint64_t -- genuinely 64-bit even in the Win32 host, where size_t is 32-bit -- so a
    // near-UINT32_MAX e_lfanew cannot wrap past this check and reach an out-of-range Read32 below.
    if (PeOffset == 0 || static_cast<uint64_t>(PeOffset) + 24 > Image.size()) {
        OutError = "PE header offset is out of range";
        return false;
    }
    if (Read32(Image, PeOffset) != 0x00004550) {  // "PE\0\0"
        OutError = "missing PE signature";
        return false;
    }
    Out.NtHeaders = PeOffset;
    Out.FileHeader = PeOffset + 4;
    Out.SectionCount = Read16(Image, Out.FileHeader + 2);
    Out.OptionalHeaderSize = Read16(Image, Out.FileHeader + 16);
    Out.OptionalHeader = Out.FileHeader + 20;
    if (Out.OptionalHeader + Out.OptionalHeaderSize > Image.size()) {
        OutError = "optional header runs past the end of the file";
        return false;
    }
    if (Out.OptionalHeaderSize < kOptDataDirectory + 16 * 8) {
        OutError = "optional header is too small for a full data directory";
        return false;
    }
    if (Read16(Image, Out.OptionalHeader + kOptMagic) != kOptMagicPe32) {
        OutError = "not a 32-bit (PE32) image";
        return false;
    }
    Out.SectionAlignment = Read32(Image, Out.OptionalHeader + kOptSectionAlignment);
    Out.FileAlignment = Read32(Image, Out.OptionalHeader + kOptFileAlignment);
    Out.SizeOfImage = Read32(Image, Out.OptionalHeader + kOptSizeOfImage);
    Out.SizeOfHeaders = Read32(Image, Out.OptionalHeader + kOptSizeOfHeaders);
    if (Out.SectionAlignment == 0 || Out.FileAlignment == 0 ||
            Out.SectionAlignment < Out.FileAlignment) {
        OutError = "implausible section/file alignment";
        return false;
    }
    const uint32_t DirectoryCount = Read32(Image, Out.OptionalHeader + kOptNumberOfRvaAndSizes);
    if (DirectoryCount <= kDirectoryEntryImport) {
        OutError = "no import data directory";
        return false;
    }
    const size_t ImportEntry = Out.OptionalHeader + kOptDataDirectory + kDirectoryEntryImport * 8;
    Out.ImportDirectoryRva = Read32(Image, ImportEntry);
    Out.ImportDirectorySize = Read32(Image, ImportEntry + 4);
    if (Out.ImportDirectoryRva == 0 || Out.ImportDirectorySize < kImportDescriptorSize) {
        OutError = "import directory is empty";
        return false;
    }
    Out.SectionTable = Out.OptionalHeader + Out.OptionalHeaderSize;
    if (Out.SectionTable + static_cast<size_t>(Out.SectionCount) * kSectionHeaderSize >
            Image.size()) {
        OutError = "section table runs past the end of the file";
        return false;
    }
    return true;
}

// Translate a section's fields; returns false on an out-of-range section index.
inline bool SectionField(const std::vector<unsigned char>& Image, const Layout& L, uint16_t Index,
                         size_t FieldOffset, uint32_t& OutValue) {
    if (Index >= L.SectionCount) {
        return false;
    }
    const size_t Header = L.SectionTable + static_cast<size_t>(Index) * kSectionHeaderSize;
    OutValue = Read32(Image, Header + FieldOffset);
    return true;
}

}  // namespace detail

// Produce, in place, a copy of a PE32 that imports `Export` from `DllName` in addition to its
// existing imports. `DllName` is an ASCII module file name ("acbridge_boot.dll"); `Export` is an
// ASCII exported function the loader binds (its address is written into the added IAT, nothing
// more -- the boot DLL does its work from DllMain). On failure the buffer is unchanged.
inline Result AddImport(std::vector<unsigned char>& Image, const std::string& DllName,
                        const std::string& Export) {
    using namespace detail;
    Result Out;
    if (DllName.empty() || Export.empty()) {
        Out.Detail = "empty DLL name or export";
        return Out;
    }

    Layout L;
    if (!Parse(Image, L, Out.Detail)) {
        return Out;
    }

    // Count the existing import descriptors (null-terminated array).
    const size_t FirstRawOfSections = L.SizeOfHeaders;
    // Walk the descriptor array in file space via the section map.
    auto RvaToOffset = [&](uint32_t Rva, uint32_t& OutOffset) -> bool {
        for (uint16_t Index = 0; Index < L.SectionCount; ++Index) {
            uint32_t VirtualAddress = 0;
            uint32_t VirtualSize = 0;
            uint32_t RawPointer = 0;
            uint32_t RawSize = 0;
            SectionField(Image, L, Index, 12, VirtualAddress);
            SectionField(Image, L, Index, 8, VirtualSize);
            SectionField(Image, L, Index, 20, RawPointer);
            SectionField(Image, L, Index, 16, RawSize);
            const uint32_t Span = VirtualSize > RawSize ? VirtualSize : RawSize;
            if (Rva >= VirtualAddress && Rva < VirtualAddress + Span) {
                OutOffset = RawPointer + (Rva - VirtualAddress);
                return true;
            }
        }
        return false;
    };

    uint32_t DescriptorOffset = 0;
    if (!RvaToOffset(L.ImportDirectoryRva, DescriptorOffset)) {
        Out.Detail = "import directory RVA is not inside any section";
        return Out;
    }
    size_t ExistingCount = 0;
    for (;; ++ExistingCount) {
        const size_t Entry = DescriptorOffset + ExistingCount * kImportDescriptorSize;
        if (Entry + kImportDescriptorSize > Image.size()) {
            Out.Detail = "import descriptor array runs past the end of the file";
            return Out;
        }
        bool bAllZero = true;
        for (size_t Byte = 0; Byte < kImportDescriptorSize; ++Byte) {
            if (Image[Entry + Byte] != 0) {
                bAllZero = false;
                break;
            }
        }
        if (bAllZero) {
            break;  // the null terminator
        }
        if (ExistingCount > 4096) {
            Out.Detail = "import descriptor array is implausibly long";
            return Out;
        }
    }
    if (ExistingCount == 0) {
        Out.Detail = "import descriptor array is empty";
        return Out;
    }

    // There must be room in the headers for one more section header. The first section's raw data
    // begins at SizeOfHeaders; the gap between the section table end and there must hold 40 bytes.
    const size_t SectionTableEnd =
        L.SectionTable + static_cast<size_t>(L.SectionCount) * kSectionHeaderSize;
    if (SectionTableEnd + kSectionHeaderSize > FirstRawOfSections) {
        Out.Detail = "no room in the PE headers for another section";
        return Out;
    }

    // Highest VA end and highest raw end across sections: where the new section goes.
    uint32_t HighestVaEnd = 0;
    uint32_t HighestRawEnd = 0;
    for (uint16_t Index = 0; Index < L.SectionCount; ++Index) {
        uint32_t VirtualAddress = 0;
        uint32_t VirtualSize = 0;
        uint32_t RawPointer = 0;
        uint32_t RawSize = 0;
        SectionField(Image, L, Index, 12, VirtualAddress);
        SectionField(Image, L, Index, 8, VirtualSize);
        SectionField(Image, L, Index, 20, RawPointer);
        SectionField(Image, L, Index, 16, RawSize);
        const uint32_t VaEnd = VirtualAddress + AlignUp(VirtualSize, L.SectionAlignment);
        const uint32_t RawEnd = RawPointer + RawSize;
        HighestVaEnd = VaEnd > HighestVaEnd ? VaEnd : HighestVaEnd;
        HighestRawEnd = RawEnd > HighestRawEnd ? RawEnd : HighestRawEnd;
    }
    const uint32_t NewSectionRva = AlignUp(HighestVaEnd, L.SectionAlignment);
    const uint32_t NewSectionRawPointer = AlignUp(HighestRawEnd, L.FileAlignment);
    // The transform appends the new section at the end of the file. Data past the last section (an
    // overlay, or a gap) would be detached from or overwritten by the append, so refuse it rather
    // than produce a malformed image. Retail acclient ends exactly at its last section.
    if (Image.size() != HighestRawEnd) {
        Out.Detail = "the file has data past its last section (an overlay); not patched";
        return Out;
    }

    // Build the new section's content at known relative offsets.
    //   [0]                    new import descriptor array: (ExistingCount + 1 new + 1 null)
    //   AfterDescriptors       the added descriptor's import lookup table (2 thunks: name, null)
    //   +8                     its import address table (2 thunks: name, null)
    //   +8                     IMAGE_IMPORT_BY_NAME (WORD hint 0, export name, null), WORD-aligned
    //   after that             the DLL name string, null-terminated
    const uint32_t DescriptorsBytes =
        static_cast<uint32_t>((ExistingCount + 2) * kImportDescriptorSize);
    const uint32_t LookupTableOffset = DescriptorsBytes;
    const uint32_t AddressTableOffset = LookupTableOffset + 8;   // two 32-bit thunks
    const uint32_t ImportByNameOffset = AddressTableOffset + 8;  // two 32-bit thunks
    uint32_t HintNameBytes = static_cast<uint32_t>(2 + Export.size() + 1);
    HintNameBytes = AlignUp(HintNameBytes, 2);
    const uint32_t DllNameOffset = ImportByNameOffset + HintNameBytes;
    const uint32_t DllNameBytes = static_cast<uint32_t>(DllName.size() + 1);
    const uint32_t ContentBytes = DllNameOffset + DllNameBytes;

    std::vector<unsigned char> Section(AlignUp(ContentBytes, L.FileAlignment), 0);

    // Copy the existing descriptors verbatim (their internal RVAs still point at the original
    // tables in .rdata), then the new descriptor, then leave the terminator zeroed.
    for (size_t Byte = 0; Byte < ExistingCount * kImportDescriptorSize; ++Byte) {
        Section[Byte] = Image[DescriptorOffset + Byte];
    }
    const size_t NewDescriptor = ExistingCount * kImportDescriptorSize;
    auto SectionWrite32 = [&](uint32_t Offset, uint32_t Value) {
        Section[Offset] = static_cast<unsigned char>(Value & 0xFF);
        Section[Offset + 1] = static_cast<unsigned char>((Value >> 8) & 0xFF);
        Section[Offset + 2] = static_cast<unsigned char>((Value >> 16) & 0xFF);
        Section[Offset + 3] = static_cast<unsigned char>((Value >> 24) & 0xFF);
    };
    const uint32_t ThunkRva = NewSectionRva + ImportByNameOffset;
    SectionWrite32(static_cast<uint32_t>(NewDescriptor) + 0, NewSectionRva + LookupTableOffset);
    SectionWrite32(static_cast<uint32_t>(NewDescriptor) + 4, 0);                        // TimeDateStamp
    SectionWrite32(static_cast<uint32_t>(NewDescriptor) + 8, 0);                        // ForwarderChain
    SectionWrite32(static_cast<uint32_t>(NewDescriptor) + 12, NewSectionRva + DllNameOffset);
    SectionWrite32(static_cast<uint32_t>(NewDescriptor) + 16, NewSectionRva + AddressTableOffset);
    SectionWrite32(LookupTableOffset, ThunkRva);        // lookup thunk -> hint/name
    SectionWrite32(LookupTableOffset + 4, 0);           // null-terminated
    SectionWrite32(AddressTableOffset, ThunkRva);       // IAT thunk (loader overwrites with address)
    SectionWrite32(AddressTableOffset + 4, 0);
    // IMAGE_IMPORT_BY_NAME: WORD hint (0) then the ASCII export name.
    Section[ImportByNameOffset] = 0;
    Section[ImportByNameOffset + 1] = 0;
    for (size_t Byte = 0; Byte < Export.size(); ++Byte) {
        Section[ImportByNameOffset + 2 + Byte] = static_cast<unsigned char>(Export[Byte]);
    }
    for (size_t Byte = 0; Byte < DllName.size(); ++Byte) {
        Section[DllNameOffset + Byte] = static_cast<unsigned char>(DllName[Byte]);
    }

    // Append the section's raw bytes (padding the file up to its raw pointer first).
    if (Image.size() < NewSectionRawPointer) {
        Image.resize(NewSectionRawPointer, 0);
    }
    Image.insert(Image.end(), Section.begin(), Section.end());

    // Write the new section header.
    const size_t NewHeader = SectionTableEnd;
    const char Name[8] = {'.', 'm', 'b', 'r', 'd', 'g', 0, 0};
    for (size_t Byte = 0; Byte < 8; ++Byte) {
        Image[NewHeader + Byte] = static_cast<unsigned char>(Name[Byte]);
    }
    Write32(Image, NewHeader + 8, ContentBytes);                    // VirtualSize
    Write32(Image, NewHeader + 12, NewSectionRva);                  // VirtualAddress
    Write32(Image, NewHeader + 16, static_cast<uint32_t>(Section.size()));  // SizeOfRawData
    Write32(Image, NewHeader + 20, NewSectionRawPointer);           // PointerToRawData
    Write32(Image, NewHeader + 24, 0);                              // PointerToRelocations
    Write32(Image, NewHeader + 28, 0);                              // PointerToLinenumbers
    Write16(Image, NewHeader + 32, 0);                              // NumberOfRelocations
    Write16(Image, NewHeader + 34, 0);                              // NumberOfLinenumbers
    // CNT_INITIALIZED_DATA | MEM_READ | MEM_WRITE: the loader writes the added IAT.
    Write32(Image, NewHeader + 36, 0x40000040u | 0x80000000u);

    // Grow the image and the section count, and repoint the import directory at the copy.
    Write16(Image, L.FileHeader + 2, static_cast<uint16_t>(L.SectionCount + 1));
    Write32(Image, L.OptionalHeader + kOptSizeOfImage,
            NewSectionRva + AlignUp(ContentBytes, L.SectionAlignment));
    const size_t ImportEntry = L.OptionalHeader + kOptDataDirectory + kDirectoryEntryImport * 8;
    Write32(Image, ImportEntry, NewSectionRva);
    Write32(Image, ImportEntry + 4, static_cast<uint32_t>((ExistingCount + 1) * kImportDescriptorSize));
    // A stale bound-import directory would make the loader skip our new descriptor. Retail acclient
    // has none; clear it if present so the loader always binds from the descriptors.
    const uint32_t DirectoryCount = Read32(Image, L.OptionalHeader + kOptNumberOfRvaAndSizes);
    if (DirectoryCount > kDirectoryEntryBoundImport) {
        const size_t BoundEntry =
            L.OptionalHeader + kOptDataDirectory + kDirectoryEntryBoundImport * 8;
        Write32(Image, BoundEntry, 0);
        Write32(Image, BoundEntry + 4, 0);
    }
    // Windows does not verify an EXE's checksum, but a stale one is an anomaly; zero it so no reader
    // trusts a wrong value. (Recomputation is not needed for a user-mode image.)
    Write32(Image, L.OptionalHeader + kOptCheckSum, 0);

    Out.bOk = true;
    Out.Detail = "added import descriptor for " + DllName;
    return Out;
}

}  // namespace import_inject
