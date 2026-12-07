// multi_client_patch.h -- let a second client start on the same machine (#4238).
//
// What the patches are and why they are safe: bridge/src/multi_client_policy.h (and
// re/offsets/multi-client.md). Client_Init runs IsAlreadyRunning and opens the DATs before
// anything else, so callers create the client SUSPENDED, call AcAllowMultipleClients() beside
// AcForceWindowed(), and only then resume. Each patch FAILS OPEN: a client build its signature
// does not recognize is left untouched (and the reason is logged); that client then refuses to
// start beside another, exactly as retail does, which is better than a byte written into an
// unknown build. The one thing that is not safe to resume is a multi-byte patch that failed
// part-way and could not be put back: `unsafe` says so, and the caller must not resume.
#pragma once

#include "intro_skip.h"
#include "../src/multi_client_policy.h"

struct AcCodePatchOutcome {
    bool applied;        // we wrote the patch on this call
    bool already;        // the site was already patched
    bool unsafe;         // a failed write left the site neither stock nor patched: never resume
    const char* detail;  // one-line reason, always non-null, safe to log
};

struct AcCodePatchDetails {
    const char* patched;
    const char* already;
    const char* not_found;
    const char* ambiguous;
    const char* unknown;
    const char* write_failed;  // the site is back to stock
};

namespace multi_client_detail {

// Find and patch one site in `image` (the first bytes of the suspended client).
inline AcCodePatchOutcome Apply(HANDLE process, const std::vector<unsigned char>& image,
                                const AcCodePatchSpec& spec, const AcCodePatchDetails& details) {
    AcCodePatchOutcome out = { false, false, false, "unknown" };
    const AcCodePatchSite site = AcFindCodePatchSite(image.data(), image.size(), spec);
    switch (site.state) {
    case AC_CODE_PATCH_ALREADY:   out.already = true; out.detail = details.already; return out;
    case AC_CODE_PATCH_NOT_FOUND: out.detail = details.not_found; return out;
    case AC_CODE_PATCH_AMBIGUOUS: out.detail = details.ambiguous; return out;
    case AC_CODE_PATCH_UNKNOWN:   out.detail = details.unknown; return out;
    case AC_CODE_PATCH_UNPATCHED: break;
    }
    // The client is suspended, so writing the range one byte at a time is not observable. A
    // failure part-way puts back every byte up to and including the failing one (a read-back
    // failure may have written it): half an instruction would crash the client.
    const uintptr_t start = AC_CLIENT_IMAGE_BASE + site.patch_offset;
    for (size_t i = 0; i < spec.patch_size; ++i) {
        if (intro_skip_detail::WriteCodeByte(process, start + i, spec.patched[i]) ==
                intro_skip_detail::CodeByteWrite::Written) {
            continue;
        }
        bool bRestored = true;
        for (size_t undo = 0; undo <= i; ++undo) {
            bRestored = intro_skip_detail::WriteCodeByte(process, start + undo, spec.stock[undo]) ==
                intro_skip_detail::CodeByteWrite::Written && bRestored;
        }
        out.unsafe = !bRestored;
        out.detail = bRestored ? details.write_failed
                               : "a failed patch could not be put back -- the client must not run";
        return out;
    }
    out.applied = true;
    out.detail = details.patched;
    return out;
}

} // namespace multi_client_detail

struct AcDatSharingOutcome {
    AcCodePatchOutcome access;  // every DAT opens read-only
    AcCodePatchOutcome share;   // ...and lets other clients read and write it

    bool Unsafe() const { return access.unsafe || share.unsafe; }
};

// Only the DAT opens, for a launch that keeps the retail single-instance check as well as
// for every multi-client launch: the client opens each DAT read-only and
// shares it for reading and writing, so it starts beside any client already holding the files,
// read/write or not, and never locks a later one out.
inline AcDatSharingOutcome AcShareDats(HANDLE process) {
    AcDatSharingOutcome out = { { false, false, false, "no process handle" },
                                { false, false, false, "no process handle" } };
    if (!process) {
        return out;
    }
    std::vector<unsigned char> image;
    if (const char* failure = intro_skip_detail::ReadClientImage(process,
            AC_DAT_READONLY_SCAN_BYTES, image)) {
        out.access.detail = out.share.detail = failure;
        return out;
    }
    out.access = multi_client_detail::Apply(process, image, AC_DAT_READONLY_PATCH, {
        "read-only",
        "already read-only",
        "DAT open not found in this client build -- left alone",
        "DAT open matched more than once -- left alone",
        "DAT open has unexpected bytes -- left alone",
        "writing the read-only DAT patch failed -- this client cannot start beside another"});
    // Sharing writes is only safe for a read-only client: one that kept read/write access (the
    // access site unrecognized, or its write failed) is left exactly as retail has it.
    if (!out.access.applied && !out.access.already) {
        out.share.detail = "left as is (the access is not read-only)";
        return out;
    }
    out.share = multi_client_detail::Apply(process, image, AC_DAT_SHARE_PATCH, {
        "shared for reading and writing",
        "already shared for reading and writing",
        "DAT share mode not found in this client build -- left alone",
        "DAT share mode matched more than once -- left alone",
        "DAT share mode has unexpected bytes -- left alone",
        "writing the DAT share-mode patch failed -- this client cannot start beside a read/write one"});
    return out;
}

struct AcMultiClientOutcome {
    AcCodePatchOutcome running_check;  // IsAlreadyRunning never reports another client
    AcCodePatchOutcome unique_port;    // Client_Connect always computes a unique local port
    AcCodePatchOutcome cookie_confirmation;  // keep retries through unsequenced packets
    AcDatSharingOutcome dats;          // every DAT opens read-only, shared for reading and writing

    bool Unsafe() const {
        return running_check.unsafe || unique_port.unsafe || cookie_confirmation.unsafe || dats.Unsafe();
    }
};

// Patch `process` (an acclient created SUSPENDED) so it starts and connects beside another
// client. `bShareDats` is false when the client must write its DATs (allow_writable_dats=1);
// such a client cannot share them, so its DAT opens are left as they are. Safe to call twice.
inline AcMultiClientOutcome AcAllowMultipleClients(HANDLE process, bool bShareDats) {
    const AcCodePatchOutcome unknown = { false, false, false, "unknown" };
    AcMultiClientOutcome out = { unknown, unknown, unknown, { unknown, unknown } };
    if (!process) {
        out.running_check.detail = out.unique_port.detail = "no process handle";
        out.cookie_confirmation.detail = "no process handle";
        out.dats.access.detail = out.dats.share.detail = "no process handle";
        return out;
    }
    std::vector<unsigned char> image;
    if (const char* failure = intro_skip_detail::ReadClientImage(process,
            AC_MULTI_CLIENT_SCAN_BYTES, image)) {
        out.running_check.detail = out.unique_port.detail = failure;
        out.cookie_confirmation.detail = failure;
        out.dats.access.detail = out.dats.share.detail = failure;
        return out;
    }
    out.running_check = multi_client_detail::Apply(process, image, AC_RUNNING_CHECK_PATCH, {
        "patched (a client already running no longer stops this one)",
        "already patched",
        "single-instance check not found in this client build -- left alone",
        "single-instance check matched more than once -- left alone",
        "single-instance check has unexpected bytes -- left alone",
        "writing the single-instance patch failed -- this client cannot start beside another"});
    out.unique_port = multi_client_detail::Apply(process, image, AC_UNIQUE_PORT_PATCH, {
        "on (Client_Connect computes a unique local port; UserPreferences.ini untouched)",
        "already on",
        "unique-port read not found in this client build -- left alone",
        "unique-port read matched more than once -- left alone",
        "unique-port read has unexpected bytes -- left alone",
        "writing the unique-port patch failed -- a second client may not connect"});
    out.cookie_confirmation = multi_client_detail::Apply(process, image, AC_COOKIE_CONFIRMATION_PATCH, {
        "sequenced confirmation required",
        "sequenced confirmation already required",
        "cookie confirmation not found in this client build -- left alone",
        "cookie confirmation matched more than once -- left alone",
        "cookie confirmation has unexpected bytes -- left alone",
        "cookie confirmation write failed -- restored stock bytes"});
    if (!bShareDats) {
        out.dats.access.detail = "left writable (allow_writable_dats=1)";
        out.dats.share.detail = "not shared: this client cannot run beside another";
        return out;
    }
    out.dats = AcShareDats(process);
    return out;
}
