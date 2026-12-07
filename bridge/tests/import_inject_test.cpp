// import_inject adds one import descriptor to a PE32 (#3127). The transform is pure, so this
// builds a minimal but valid 32-bit PE with one existing import, patches it, and checks the result
// parses: the directory points at a copy with the originals plus the new descriptor, a new section
// carries the added name/thunks, and the image grew. Also checks it refuses non-PE and PE32+ input.
#include "../tools/import_inject.h"

#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using import_inject::AddImport;
using import_inject::Result;
namespace detail = import_inject::detail;

namespace {

constexpr uint32_t kFileAlignment = 0x200;
constexpr uint32_t kSectionAlignment = 0x1000;

void Put16(std::vector<unsigned char>& Image, size_t Offset, uint16_t Value) {
    Image[Offset] = static_cast<unsigned char>(Value & 0xFF);
    Image[Offset + 1] = static_cast<unsigned char>((Value >> 8) & 0xFF);
}

void Put32(std::vector<unsigned char>& Image, size_t Offset, uint32_t Value) {
    Image[Offset] = static_cast<unsigned char>(Value & 0xFF);
    Image[Offset + 1] = static_cast<unsigned char>((Value >> 8) & 0xFF);
    Image[Offset + 2] = static_cast<unsigned char>((Value >> 16) & 0xFF);
    Image[Offset + 3] = static_cast<unsigned char>((Value >> 24) & 0xFF);
}

// A single-section PE32 whose ".rdata" section holds one import descriptor for GDI32.dll!Foo,
// null-terminated, plus its lookup/address thunks and strings. Returns the bytes.
std::vector<unsigned char> BuildPe() {
    constexpr size_t kPeOffset = 0x80;
    constexpr size_t kOptSize = 0xE0;  // room for the full 16-entry data directory
    constexpr size_t kHeaders = 0x400;
    const size_t SectionTable = kPeOffset + 4 + 20 + kOptSize;

    std::vector<unsigned char> Image(kHeaders, 0);
    Image[0] = 'M';
    Image[1] = 'Z';
    Put32(Image, 0x3C, static_cast<uint32_t>(kPeOffset));
    Put32(Image, kPeOffset, 0x00004550);  // "PE\0\0"
    const size_t FileHeader = kPeOffset + 4;
    Put16(Image, FileHeader + 0, 0x14C);   // Machine i386
    Put16(Image, FileHeader + 2, 1);       // NumberOfSections
    Put16(Image, FileHeader + 16, kOptSize);
    Put16(Image, FileHeader + 18, 0x2102); // EXECUTABLE_IMAGE | 32BIT_MACHINE

    const size_t Opt = FileHeader + 20;
    Put16(Image, Opt + 0, 0x10B);          // PE32
    Put32(Image, Opt + 28, 0x400000);      // ImageBase
    Put32(Image, Opt + 32, kSectionAlignment);
    Put32(Image, Opt + 36, kFileAlignment);
    Put32(Image, Opt + 60, kHeaders);      // SizeOfHeaders
    Put32(Image, Opt + 92, 16);            // NumberOfRvaAndSizes

    // One section, ".rdata", one page of content at RVA 0x1000 / raw 0x400.
    const uint32_t SectionRva = 0x1000;
    const uint32_t SectionRaw = kHeaders;
    const uint32_t SectionSize = kFileAlignment;  // 0x200 of content
    const char Name[8] = {'.', 'r', 'd', 'a', 't', 'a', 0, 0};
    for (size_t Byte = 0; Byte < 8; ++Byte) {
        Image[SectionTable + Byte] = static_cast<unsigned char>(Name[Byte]);
    }
    Put32(Image, SectionTable + 8, SectionSize);   // VirtualSize
    Put32(Image, SectionTable + 12, SectionRva);
    Put32(Image, SectionTable + 16, SectionSize);  // SizeOfRawData
    Put32(Image, SectionTable + 20, SectionRaw);
    Put32(Image, SectionTable + 36, 0x40000040);   // CNT_INITIALIZED_DATA | MEM_READ

    Image.resize(SectionRaw + SectionSize, 0);

    // Lay the import data out inside the section. Offsets are relative to the section start.
    const uint32_t DescriptorsAt = 0;                 // two descriptors: GDI32, null
    const uint32_t LookupAt = 40;                     // ILT: name-thunk, null
    const uint32_t AddressAt = LookupAt + 8;          // IAT: name-thunk, null
    const uint32_t HintNameAt = AddressAt + 8;        // hint(0) + "Foo"
    const uint32_t DllNameAt = HintNameAt + 8;        // "GDI32.dll"

    auto WriteAt = [&](uint32_t RelOffset, uint32_t Value) {
        Put32(Image, SectionRaw + RelOffset, Value);
    };
    WriteAt(DescriptorsAt + 0, SectionRva + LookupAt);     // OriginalFirstThunk
    WriteAt(DescriptorsAt + 12, SectionRva + DllNameAt);   // Name
    WriteAt(DescriptorsAt + 16, SectionRva + AddressAt);   // FirstThunk
    WriteAt(LookupAt, SectionRva + HintNameAt);
    WriteAt(AddressAt, SectionRva + HintNameAt);
    std::memcpy(&Image[SectionRaw + HintNameAt + 2], "Foo", 3);
    std::memcpy(&Image[SectionRaw + DllNameAt], "GDI32.dll", 9);

    Put32(Image, Opt + 56, SectionRva + kSectionAlignment);  // SizeOfImage
    const size_t ImportEntry = Opt + 96 + 1 * 8;
    Put32(Image, ImportEntry, SectionRva + DescriptorsAt);
    Put32(Image, ImportEntry + 4, 2 * 20);  // one descriptor + terminator
    return Image;
}

// Count non-null import descriptors the directory points at, and whether `DllName` is among them.
size_t CountImports(const std::vector<unsigned char>& Image, const std::string& DllName,
                    bool& bFound) {
    detail::Layout L;
    std::string Error;
    const bool bParsed = detail::Parse(Image, L, Error);
    assert(bParsed);
    (void)bParsed;
    auto RvaToOffset = [&](uint32_t Rva) -> uint32_t {
        for (uint16_t Index = 0; Index < L.SectionCount; ++Index) {
            uint32_t VirtualAddress = 0;
            uint32_t VirtualSize = 0;
            uint32_t RawPointer = 0;
            uint32_t RawSize = 0;
            detail::SectionField(Image, L, Index, 12, VirtualAddress);
            detail::SectionField(Image, L, Index, 8, VirtualSize);
            detail::SectionField(Image, L, Index, 20, RawPointer);
            detail::SectionField(Image, L, Index, 16, RawSize);
            const uint32_t Span = VirtualSize > RawSize ? VirtualSize : RawSize;
            if (Rva >= VirtualAddress && Rva < VirtualAddress + Span) {
                return RawPointer + (Rva - VirtualAddress);
            }
        }
        return 0;
    };
    bFound = false;
    const uint32_t Base = RvaToOffset(L.ImportDirectoryRva);
    assert(Base != 0);
    size_t Count = 0;
    for (;; ++Count) {
        const uint32_t Entry = Base + static_cast<uint32_t>(Count) * 20;
        bool bAllZero = true;
        for (size_t Byte = 0; Byte < 20; ++Byte) {
            if (Image[Entry + Byte] != 0) {
                bAllZero = false;
                break;
            }
        }
        if (bAllZero) {
            break;
        }
        const uint32_t NameRva = detail::Read32(Image, Entry + 12);
        const uint32_t NameOffset = RvaToOffset(NameRva);
        if (NameOffset != 0) {
            const char* Text = reinterpret_cast<const char*>(&Image[NameOffset]);
            if (DllName == Text) {
                bFound = true;
            }
        }
    }
    return Count;
}

void TestAddsImport() {
    std::vector<unsigned char> Image = BuildPe();
    bool bFound = false;
    assert(CountImports(Image, "acbridge_boot.dll", bFound) == 1);
    assert(!bFound);
    const uint32_t SizeBefore = detail::Read32(Image, 0x80 + 4 + 20 + 56);
    const size_t BytesBefore = Image.size();

    const Result Out = AddImport(Image, "acbridge_boot.dll", "AcBridgeBoot");
    assert(Out.bOk);

    assert(CountImports(Image, "acbridge_boot.dll", bFound) == 2);
    assert(bFound);
    // The original import survived the relocation of the descriptor array.
    bool bGdi = false;
    CountImports(Image, "GDI32.dll", bGdi);
    assert(bGdi);
    // The section count grew by one and the image is larger both on disk and in memory.
    detail::Layout L;
    std::string Error;
    assert(detail::Parse(Image, L, Error));
    assert(L.SectionCount == 2);
    const uint32_t SizeAfter = detail::Read32(Image, L.OptionalHeader + 56);
    assert(SizeAfter > SizeBefore);
    assert(Image.size() > BytesBefore);
    // The added export name is present in the new section's bytes.
    const std::string Bytes(Image.begin(), Image.end());
    assert(Bytes.find("AcBridgeBoot") != std::string::npos);
    std::printf("TestAddsImport: ok (%u descriptors, image %u -> %u)\n", 2u, SizeBefore, SizeAfter);
}

void TestIdempotentShape() {
    // Patching twice adds two descriptors (the transform does not dedupe); the result still parses
    // and both the second and the original imports are present. This documents that the host must
    // not re-patch an already-patched copy -- it keys off the file's existence, not a re-scan.
    std::vector<unsigned char> Image = BuildPe();
    assert(AddImport(Image, "acbridge_boot.dll", "AcBridgeBoot").bOk);
    assert(AddImport(Image, "second.dll", "Second").bOk);
    bool bFirst = false;
    bool bSecond = false;
    bool bGdi = false;
    CountImports(Image, "acbridge_boot.dll", bFirst);
    CountImports(Image, "second.dll", bSecond);
    CountImports(Image, "GDI32.dll", bGdi);
    assert(bFirst && bSecond && bGdi);
    std::printf("TestIdempotentShape: ok\n");
}

void TestRejectsJunk() {
    std::vector<unsigned char> NotPe(64, 0);
    Result Out = AddImport(NotPe, "x.dll", "X");
    assert(!Out.bOk);
    assert(!Out.Detail.empty());

    // A PE32+ (64-bit) image must be refused: its optional-header magic is 0x20B.
    std::vector<unsigned char> Pe64 = BuildPe();
    Put16(Pe64, 0x80 + 4 + 20 + 0, 0x20B);
    Out = AddImport(Pe64, "x.dll", "X");
    assert(!Out.bOk);

    // Empty names are refused.
    std::vector<unsigned char> Image = BuildPe();
    assert(!AddImport(Image, "", "X").bOk);
    assert(!AddImport(Image, "x.dll", "").bOk);
    std::printf("TestRejectsJunk: ok\n");
}

}  // namespace

int main() {
    TestAddsImport();
    TestIdempotentShape();
    TestRejectsJunk();
    std::printf("import_inject_test: all passed\n");
    return 0;
}
