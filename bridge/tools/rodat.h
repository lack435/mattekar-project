// rodat.h -- force acclient's read-only-dat flag on at the launch boundary.
//
// acclient opens its client_*.dat files READ-WRITE when launched with `-rodat off`
// (and writes back to them). Decal's decaldat.dll opens the SAME dats read-write;
// the two handles collide and Decal's cDatLibrary::load throws
// ("Failed loading portal dat ... Unknown exception"). Forcing `-rodat on` makes
// acclient open the dats read-only, so Decal keeps its write handle and the shared
// game dats are never mutated. Verified live: `-rodat on` + Decal reaches in-world
// with no error. (Do NOT filesystem-read-only the dats instead: Decal REQUIRES
// write access and reproduces the same crash if denied.)
//
// Every acclient spawn boundary in this repo routes its command line through
// ForceRodatOn() so a caller passing `-rodat off` (e.g. ThwargLauncher, whose
// published ACE/GDL/PhatAC profiles default rodat off) cannot reintroduce the
// collision. An explicit opt-out is left to each caller for the rare server that
// genuinely needs client DAT patching.
#pragma once

#include <string>
#include <string.h>   // _stricmp
#include <wchar.h>    // _wcsicmp
#include <windows.h>
#include <shellapi.h>

namespace rodat_detail {

// Append `arg` to `out` quoted so CommandLineToArgvW recovers it byte-for-byte
// (the standard CommandLineToArgvW-inverse algorithm). Correct quoting here is what
// keeps the forwarded password (`-v <pw>`) intact through a tokenize/rejoin.
inline void AppendQuotedArg(std::wstring& out, const std::wstring& arg) {
    if (!arg.empty() && arg.find_first_of(L" \t\n\v\"") == std::wstring::npos) {
        out += arg;                      // no metacharacters -> no quoting needed
        return;
    }
    out += L'"';
    for (size_t i = 0;; ++i) {
        unsigned backslashes = 0;
        while (i < arg.size() && arg[i] == L'\\') { ++i; ++backslashes; }
        if (i == arg.size()) {
            out.append(backslashes * 2, L'\\');       // escape trailing backslashes
            break;
        } else if (arg[i] == L'"') {
            out.append(backslashes * 2 + 1, L'\\');   // escape backslashes + the quote
            out += L'"';
        } else {
            out.append(backslashes, L'\\');
            out += arg[i];
        }
    }
    out += L'"';
}

// acclient options that take a following value. Their value must be passed through
// verbatim -- never examined as a flag -- so a value that happens to look like an
// option (e.g. a password of "-rodat") is not misread and rewritten.
inline bool IsValueOption(const wchar_t* tok) {
    return _wcsicmp(tok, L"-a") == 0 || _wcsicmp(tok, L"-v") == 0 ||
           _wcsicmp(tok, L"-h") == 0 || _wcsicmp(tok, L"-p") == 0 ||
           _wcsicmp(tok, L"-user") == 0;
}

// Case-insensitive ASCII substring test (avoids locale/towlower + shlwapi).
inline bool ContainsNoCase(const wchar_t* hay, const wchar_t* needle) {
    auto lower = [](wchar_t c) -> wchar_t {
        return (c >= L'A' && c <= L'Z') ? (wchar_t)(c + 32) : c;
    };
    for (const wchar_t* h = hay; *h; ++h) {
        const wchar_t* a = h;
        const wchar_t* b = needle;
        while (*a && *b && lower(*a) == lower(*b)) { ++a; ++b; }
        if (!*b) return true;
    }
    return false;
}

} // namespace rodat_detail

// Return `cmdline` with acclient's `-rodat` flag normalized to `on`: an existing
// `-rodat <value>` is rewritten to `-rodat on`, and `-rodat on` is appended when the
// flag is absent. Returns the input unchanged if it cannot be parsed (fail open: a
// running client beats a wedged launch). Never log the result -- it carries `-v <pw>`.
inline std::wstring ForceRodatOn(const std::wstring& cmdline) {
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(cmdline.c_str(), &argc);
    if (!argv) return cmdline;
    std::wstring out;
    bool sawRodat = false;
    for (int i = 0; i < argc; ++i) {
        if (!out.empty()) out += L' ';
        if (_wcsicmp(argv[i], L"-rodat") == 0) {
            sawRodat = true;
            out += L"-rodat on";
            if (i + 1 < argc) ++i;       // drop the caller's value (off/0/1/...)
        } else if (rodat_detail::IsValueOption(argv[i]) && i + 1 < argc) {
            // Emit the option AND its value together, verbatim, so a value that
            // happens to look like -rodat (e.g. the password) is never rewritten.
            rodat_detail::AppendQuotedArg(out, argv[i]);
            out += L' ';
            rodat_detail::AppendQuotedArg(out, argv[i + 1]);
            ++i;
        } else {
            rodat_detail::AppendQuotedArg(out, argv[i]);
        }
    }
    LocalFree(argv);
    if (!sawRodat) {
        if (!out.empty()) out += L' ';
        out += L"-rodat on";
    }
    return out;
}

// True when this injection is bringing up Decal. Primary signal: the caller boots the
// DecalStartup export (nothing else does -- this is how every real Decal launch, incl.
// ac_login and ThwargLauncher, starts Decal). Fallback: the DLL is named Inject.dll
// AND sits under a Decal path -- the bare basename is too generic to key on alone (an
// unrelated Inject.dll on a generic --launch must NOT have its -rodat rewritten).
inline bool IsDecalLaunch(const wchar_t* dllPath, const char* callExport) {
    if (callExport && _stricmp(callExport, "DecalStartup") == 0) return true;
    if (dllPath) {
        const wchar_t* base = dllPath;
        for (const wchar_t* p = dllPath; *p; ++p)
            if (*p == L'\\' || *p == L'/') base = p + 1;
        if (_wcsicmp(base, L"Inject.dll") == 0 &&
            rodat_detail::ContainsNoCase(dllPath, L"decal"))
            return true;
    }
    return false;
}
