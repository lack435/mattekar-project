// windowed_patch.h -- keep acclient's D3D9 device windowed at the launch boundary (#1937).
//
// A fullscreen-exclusive legacy client (the default of a fresh AC install) cannot run
// hidden under Mattekar: it takes over the screen and the bridge never becomes ready.
// Every acclient this repo spawns is therefore patched to create and reset its device
// windowed, without touching the player's UserPreferences.ini. The patch is one byte in
// Device::LoadDisplayPreferences; what it is and why it is safe is documented in
// bridge/src/windowed_policy.h (and re/offsets/windowed-mode.md).
//
// TIMING: Device::Init creates the device during the client's own startup, long before
// the bridge is injected at the character list, so the write has to land before the
// client executes anything. Callers create the process SUSPENDED, call
// AcForceWindowed() next to AcSkipIntroMovies(), and only then resume.
//
// Unlike the intro skip this patch is what makes a fullscreen player's launch work, but
// it still FAILS OPEN: a client build the signature does not recognize is left untouched
// (and the reason is logged), because a byte written into an unknown build is worse than
// a client that happens to be windowed already.
#pragma once

#include "intro_skip.h"
#include "../src/windowed_policy.h"

struct AcWindowedOutcome {
    bool applied;        // we wrote the byte on this call
    bool already;        // the site was already patched
    const char* detail;  // one-line reason, always non-null, safe to log
};

// Patch Device::LoadDisplayPreferences in `process` (an acclient created SUSPENDED) so
// every presentation it builds is windowed. Safe to call twice.
inline AcWindowedOutcome AcForceWindowed(HANDLE process) {
    AcWindowedOutcome out = { false, false, "unknown" };
    if (!process) { out.detail = "no process handle"; return out; }

    std::vector<unsigned char> image;
    if (const char* failure = intro_skip_detail::ReadClientImage(process,
            AC_WINDOWED_SCAN_BYTES, image)) {
        out.detail = failure;
        return out;
    }

    const AcWindowedSite site = AcFindWindowedSite(image.data(), image.size());
    switch (site.state) {
    case AC_WINDOWED_ALREADY:
        out.already = true;
        out.detail = "already windowed (display-preference gate already patched)";
        return out;
    case AC_WINDOWED_NOT_FOUND:
        out.detail = "display-preference site not found in this client build -- left alone";
        return out;
    case AC_WINDOWED_AMBIGUOUS:
        out.detail = "display-preference signature matched more than once -- left alone";
        return out;
    case AC_WINDOWED_UNKNOWN_BRANCH:
        out.detail = "display-preference branch has an unexpected displacement -- left alone";
        return out;
    case AC_WINDOWED_UNPATCHED:
        break;
    }

    const uintptr_t target = AC_CLIENT_IMAGE_BASE + site.patch_offset;
    switch (intro_skip_detail::WriteCodeByte(process, target, AC_WINDOWED_PATCH_BYTE)) {
    case intro_skip_detail::CodeByteWrite::ProtectFailed:
        out.detail = "VirtualProtectEx on the display-preference branch failed -- left alone";
        return out;
    case intro_skip_detail::CodeByteWrite::WriteFailed:
        out.detail = "WriteProcessMemory on the display-preference branch failed -- left alone";
        return out;
    case intro_skip_detail::CodeByteWrite::ReadBackFailed:
        out.detail = "display-preference patch did not read back -- the client may go fullscreen";
        return out;
    case intro_skip_detail::CodeByteWrite::Written:
        break;
    }
    out.applied = true;
    out.detail = "windowed (display-preference gate patched; UserPreferences.ini untouched)";
    return out;
}
