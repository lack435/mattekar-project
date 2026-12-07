// intro_skip.h -- skip acclient's intro movies at the launch boundary (ADR 0006).
//
// Mattekar hides the client and enters the world through the bridge mailbox, so the
// retail intro movies are pure dead time between CreateProcess and the character list.
// Decal offers the same skip as an option; here it is unconditional -- every acclient
// this repo spawns gets it, the way every spawn is already forced through ForceRodatOn.
//
// The patch is one byte in gmIntroUI's constructor; what it is and why it is safe is
// documented in bridge/src/intro_skip_policy.h (and re/offsets/intro-movies.md).
//
// TIMING: the constructor runs during the client's own startup, so the write has to
// land before the client executes anything. Callers create the process SUSPENDED, call
// AcSkipIntroMovies(), and only then resume.
//
// It FAILS OPEN. Every failure path leaves the client untouched and returns a reason:
// an intro movie is a nuisance, a launch that did not happen is not.
#pragma once

#include <windows.h>
#include <stddef.h>
#include <stdint.h>
#include <vector>

#include "../src/intro_skip_policy.h"

// acclient.exe is linked without /DYNAMICBASE (DllCharacteristics 0x0000), so it always
// maps at its preferred base -- the same fixed base every RVA in re/offsets is relative
// to. The mapped headers are re-validated below rather than trusted, so a rebased or
// substituted image is skipped instead of written into blind.
const uintptr_t AC_CLIENT_IMAGE_BASE = 0x400000;

struct AcIntroSkipOutcome {
    bool applied;        // we wrote the byte on this call
    bool already;        // the site was already patched (Decal's own SplashDisable)
    const char* detail;  // one-line reason, always non-null, safe to log
};

namespace intro_skip_detail {

inline bool ReadAt(HANDLE process, uintptr_t address, void* out, SIZE_T size) {
    SIZE_T got = 0;
    return ReadProcessMemory(process, (LPCVOID)address, out, size, &got) && got == size;
}

// The mapped image really is a 32-bit acclient-shaped PE at AC_CLIENT_IMAGE_BASE.
// Returns its SizeOfImage, or 0 when anything does not line up.
inline DWORD ValidateClientImage(HANDLE process) {
    IMAGE_DOS_HEADER dos;
    if (!ReadAt(process, AC_CLIENT_IMAGE_BASE, &dos, sizeof(dos))) return 0;
    if (dos.e_magic != IMAGE_DOS_SIGNATURE) return 0;
    if (dos.e_lfanew <= 0 || dos.e_lfanew > 0x1000) return 0;
    IMAGE_NT_HEADERS32 nt;
    if (!ReadAt(process, AC_CLIENT_IMAGE_BASE + (uintptr_t)dos.e_lfanew, &nt, sizeof(nt)))
        return 0;
    if (nt.Signature != IMAGE_NT_SIGNATURE) return 0;
    if (nt.FileHeader.Machine != IMAGE_FILE_MACHINE_I386) return 0;
    if (nt.OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR32_MAGIC) return 0;
    // A rebased image would put every offset we scan somewhere else.
    if (nt.OptionalHeader.ImageBase != (DWORD)AC_CLIENT_IMAGE_BASE) return 0;
    return nt.OptionalHeader.SizeOfImage;
}

// Read the first `scanBytes` of the validated client image into OutImage. Returns null on
// success, else a one-line reason (safe to log) and the client is to be left alone.
inline const char* ReadClientImage(HANDLE process, size_t scanBytes,
                                   std::vector<unsigned char>& OutImage) {
    const DWORD imageSize = ValidateClientImage(process);
    if (imageSize == 0) {
        return "acclient image header did not validate at its fixed base -- left alone";
    }
    if (scanBytes > (size_t)imageSize) scanBytes = (size_t)imageSize;
    OutImage.assign(scanBytes, 0);
    if (!ReadAt(process, AC_CLIENT_IMAGE_BASE, OutImage.data(), scanBytes)) {
        return "could not read the client image -- left alone";
    }
    return nullptr;
}

enum class CodeByteWrite { Written, ProtectFailed, WriteFailed, ReadBackFailed };

// Write one code byte of the (suspended) client and read it back rather than trusting the
// write: a silent no-op would show up only as the patch "not working", with nothing in the
// log to explain it.
inline CodeByteWrite WriteCodeByte(HANDLE process, uintptr_t target, unsigned char value) {
    DWORD old = 0;
    if (!VirtualProtectEx(process, (LPVOID)target, 1, PAGE_EXECUTE_READWRITE, &old)) {
        return CodeByteWrite::ProtectFailed;
    }
    SIZE_T wrote = 0;
    const bool ok = WriteProcessMemory(process, (LPVOID)target, &value, 1, &wrote) != 0
                    && wrote == 1;
    DWORD restored = 0;
    VirtualProtectEx(process, (LPVOID)target, 1, old, &restored);
    if (!ok) return CodeByteWrite::WriteFailed;
    unsigned char verify = 0;
    if (!ReadAt(process, target, &verify, 1) || verify != value) {
        return CodeByteWrite::ReadBackFailed;
    }
    FlushInstructionCache(process, (LPCVOID)target, 1);
    return CodeByteWrite::Written;
}

} // namespace intro_skip_detail

// Patch the intro-movie branch in `process` (an acclient created SUSPENDED). Safe to
// call twice and safe to call on a client Decal already patched.
inline AcIntroSkipOutcome AcSkipIntroMovies(HANDLE process) {
    AcIntroSkipOutcome out = { false, false, "unknown" };
    if (!process) { out.detail = "no process handle"; return out; }

    std::vector<unsigned char> image;
    if (const char* failure = intro_skip_detail::ReadClientImage(process,
            AC_INTRO_SKIP_SCAN_BYTES, image)) {
        out.detail = failure;
        return out;
    }

    const AcIntroSkipSite site = AcFindIntroSkipSite(image.data(), image.size());
    switch (site.state) {
    case AC_INTRO_SKIP_ALREADY:
        out.already = true;
        out.detail = "already skipped (Decal's SplashDisable patch is in place)";
        return out;
    case AC_INTRO_SKIP_NOT_FOUND:
        out.detail = "intro-movie site not found in this client build -- left alone";
        return out;
    case AC_INTRO_SKIP_AMBIGUOUS:
        out.detail = "intro-movie signature matched more than once -- left alone";
        return out;
    case AC_INTRO_SKIP_UNKNOWN_BRANCH:
        out.detail = "intro-movie branch is neither JE nor JNE -- left alone";
        return out;
    case AC_INTRO_SKIP_UNPATCHED:
        break;
    }

    const uintptr_t target = AC_CLIENT_IMAGE_BASE + site.branch_offset;
    switch (intro_skip_detail::WriteCodeByte(process, target, AC_INTRO_SKIP_PATCH_BYTE)) {
    case intro_skip_detail::CodeByteWrite::ProtectFailed:
        out.detail = "VirtualProtectEx on the intro-movie branch failed -- left alone";
        return out;
    case intro_skip_detail::CodeByteWrite::WriteFailed:
        out.detail = "WriteProcessMemory on the intro-movie branch failed -- left alone";
        return out;
    case intro_skip_detail::CodeByteWrite::ReadBackFailed:
        out.detail = "intro-movie patch did not read back -- movies may still play";
        return out;
    case intro_skip_detail::CodeByteWrite::Written:
        break;
    }
    out.applied = true;
    out.detail = "skipped (intro-movie branch patched)";
    return out;
}
