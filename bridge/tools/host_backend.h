#pragma once
// Which backend a MattekarHost launch runs (ADR 0059 stage 5): native, with no acclient.exe, or
// retail, the injected client. Native is the default. A developer's host picks retail for one
// launch with -MattekarBackend=retail, or for every launch with backend=retail in MattekarHost.cfg.
// A player install runs native only (#6607): its bundle has no injector or bridge, so a retail
// request there starts native and the host log says why. Launcher logins use a one-shot private
// pipe to the native lobby. Load Decal
// works on either backend: the native lobby starts the shipped Decal plugin host (#5875).
// Header-only and free of system calls so bridge/tests/host_backend_test.cpp exercises the choice.
#include <optional>
#include <string>
#include <vector>
#include <wchar.h>

#include "rodat.h"

namespace host_backend {

enum class Backend { Native, Retail };

// "native" or "retail", in any case; anything else is no choice.
inline std::optional<Backend> Parse(const std::wstring& Value) {
	if (_wcsicmp(Value.c_str(), L"native") == 0) {
		return Backend::Native;
	}
	if (_wcsicmp(Value.c_str(), L"retail") == 0) {
		return Backend::Retail;
	}
	return std::nullopt;
}

inline constexpr wchar_t SwitchPrefix[] = L"-MattekarBackend=";
inline constexpr size_t SwitchPrefixLength = sizeof(SwitchPrefix) / sizeof(SwitchPrefix[0]) - 1;

// A -MattekarBackend=<anything> token: the host's own switch, never the client's.
inline bool IsSwitch(const std::wstring& Argument) {
	return Argument.size() >= SwitchPrefixLength && _wcsnicmp(Argument.c_str(), SwitchPrefix, SwitchPrefixLength) == 0;
}

// For each argument, whether it is a backend switch (an option's value never is), so the host can
// leave them out of what it forwards to the client.
inline std::vector<bool> SwitchPositions(const std::vector<std::wstring>& Arguments) {
	std::vector<bool> Positions(Arguments.size(), false);
	for (size_t Index = 0; Index < Arguments.size(); ++Index) {
		if (rodat_detail::IsValueOption(Arguments[Index].c_str())) {
			++Index;  // its value is the client's, whatever it looks like
		} else {
			Positions[Index] = IsSwitch(Arguments[Index]);
		}
	}
	return Positions;
}

// The last -MattekarBackend=<backend> switch among the arguments, not counting option values.
inline std::optional<Backend> FindSwitch(const std::vector<std::wstring>& Arguments) {
	const std::vector<bool> Positions = SwitchPositions(Arguments);
	std::optional<Backend> Found;
	for (size_t Index = 0; Index < Arguments.size(); ++Index) {
		if (Positions[Index]) {
			if (const std::optional<Backend> Choice = Parse(Arguments[Index].substr(SwitchPrefixLength))) {
				Found = Choice;
			}
		}
	}
	return Found;
}

struct Choice {
	Backend Kind = Backend::Native;
	const wchar_t* Reason = L"";  // for the host log
};

// The launch's backend from its arguments and MattekarHost.cfg's backend= value (empty when unset).
// bPlayerInstall: the host runs from a player install's version folder (host_config::InstallRoot).
inline Choice Choose(const std::vector<std::wstring>& Arguments, const std::wstring& Configured,
                     bool bPlayerInstall) {
	if (const std::optional<Backend> Switch = FindSwitch(Arguments)) {
		if (bPlayerInstall && *Switch == Backend::Retail) {
			return {Backend::Native, L"-MattekarBackend=retail ignored: player builds run native only"};
		}
		return {*Switch, L"the -MattekarBackend switch"};
	}
	if (const std::optional<Backend> Setting = Parse(Configured)) {
		if (bPlayerInstall && *Setting == Backend::Retail) {
			return {Backend::Native, L"backend=retail in MattekarHost.cfg ignored: player builds run native only"};
		}
		return {*Setting, L"backend= in MattekarHost.cfg"};
	}
	return {Backend::Native, L"the default"};
}

}  // namespace host_backend
