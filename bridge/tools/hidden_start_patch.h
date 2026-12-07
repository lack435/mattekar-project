// hidden_start_patch.h -- a hidden launch never shows the legacy window (#1939).
//
// The client makes its window visible twice before the bridge is injected at the character
// list and can hide it: Device::Init creates it visible and activates it, and the first
// Device::ChangePresentation rewrites its style with WS_VISIBLE. When the launcher is going
// to hide the client (AC_BRIDGE_HIDE=1), both are patched out -- one byte each -- so the
// window is created hidden, never takes the foreground and never shows. What the bytes are
// and why they are safe is documented in bridge/src/hidden_client_policy.h (and
// re/offsets/hidden-client.md); the injected bridge keeps later style rewrites in step with
// its own show/hide (window_hide.cpp).
//
// TIMING: both run during the client's own startup, so the writes have to land before the
// client executes anything. Callers create the process SUSPENDED, call AcStartHidden()
// next to AcSkipIntroMovies(), and only then resume -- and only for a launch that hides
// the client: a developer launch meant to be visible is left alone.
//
// It FAILS OPEN like the intro skip, per site: an unrecognized build is left untouched and
// the reason logged. The worst case is the old behaviour (the window shows until the
// bridge hides it), never a launch that did not happen.
#pragma once

#include "intro_skip.h"
#include "../src/hidden_client_policy.h"

struct AcHiddenStartOutcome {
    const char* start;  // Device::Init's show argument: one-line reason, never null
    const char* style;  // ChangePresentation's style: one-line reason, never null
};

namespace hidden_start_detail {

struct SiteText {
    const char* already;
    const char* not_found;
    const char* ambiguous;
    const char* unknown;
    const char* protect_failed;
    const char* write_failed;
    const char* read_back_failed;
    const char* done;
};

inline const char* PatchSite(HANDLE process, const std::vector<unsigned char>& image,
                             const AcCodeByteSpec& spec, const SiteText& text) {
    const AcCodeByteSite site = AcFindCodeByteSite(spec, image.data(), image.size());
    switch (site.state) {
    case AC_CODE_BYTE_ALREADY:
        return text.already;
    case AC_CODE_BYTE_NOT_FOUND:
        return text.not_found;
    case AC_CODE_BYTE_AMBIGUOUS:
        return text.ambiguous;
    case AC_CODE_BYTE_UNKNOWN:
        return text.unknown;
    case AC_CODE_BYTE_UNPATCHED:
        break;
    }
    const uintptr_t target = AC_CLIENT_IMAGE_BASE + site.patch_offset;
    switch (intro_skip_detail::WriteCodeByte(process, target, spec.patch_byte)) {
    case intro_skip_detail::CodeByteWrite::ProtectFailed:
        return text.protect_failed;
    case intro_skip_detail::CodeByteWrite::WriteFailed:
        return text.write_failed;
    case intro_skip_detail::CodeByteWrite::ReadBackFailed:
        return text.read_back_failed;
    case intro_skip_detail::CodeByteWrite::Written:
        break;
    }
    return text.done;
}

} // namespace hidden_start_detail

// Patch `process` (an acclient created SUSPENDED) so its window is never shown: Device::Init
// creates it hidden, and ChangePresentation's style rewrite leaves it hidden. Each site is
// independent and fails open; safe to call twice.
inline AcHiddenStartOutcome AcStartHidden(HANDLE process) {
    AcHiddenStartOutcome out = { "no process handle", "no process handle" };
    if (!process) {
        return out;
    }

    std::vector<unsigned char> image;
    if (const char* failure = intro_skip_detail::ReadClientImage(process,
            AC_HIDDEN_CLIENT_SCAN_BYTES, image)) {
        out.start = failure;
        out.style = failure;
        return out;
    }

    static const hidden_start_detail::SiteText kStart = {
        "already hidden (startup show argument already patched)",
        "startup show site not found in this client build -- left alone",
        "startup show signature matched more than once -- left alone",
        "startup show argument has an unexpected value -- left alone",
        "VirtualProtectEx on the startup show argument failed -- left alone",
        "WriteProcessMemory on the startup show argument failed -- left alone",
        "startup show patch did not read back -- the window may show until the bridge hides it",
        "hidden (startup show argument patched; the window is created hidden)",
    };
    static const hidden_start_detail::SiteText kStyle = {
        "already hidden (presentation style already patched)",
        "presentation style site not found in this client build -- left alone",
        "presentation style signature matched more than once -- left alone",
        "presentation style has an unexpected value -- left alone",
        "VirtualProtectEx on the presentation style failed -- left alone",
        "WriteProcessMemory on the presentation style failed -- left alone",
        "presentation style patch did not read back -- the window may show until the bridge "
        "hides it",
        "hidden (presentation style patched; style rewrites keep it hidden)",
    };
    out.start = hidden_start_detail::PatchSite(process, image, AC_HIDDEN_START_SITE, kStart);
    out.style = hidden_start_detail::PatchSite(process, image, AC_HIDDEN_STYLE_SITE, kStyle);
    return out;
}
