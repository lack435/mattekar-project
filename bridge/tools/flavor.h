// The host's -flavor <test|beta|stable> switch: play the installed build with another channel's
// defaults, to try a test build as beta players would get it after promotion. It changes defaults
// only: the updater, current.json, saved settings and the crash reports' channel keep the install's
// own. The front door forwards it untouched; the host hands the game -MattekarFlavor=<channel>
// (AcInstallRelease::Find) and never forwards the switch to acclient.
#pragma once

#include <windows.h>

#include <cwchar>
#include <optional>
#include <string>
#include <vector>

#include "rodat.h"

namespace flavor {

struct Switch {
	std::vector<bool> Positions;  // which arguments are the switch and its value
	std::optional<std::wstring> Value;  // the last switch's value, empty when it has none
};

// Finds the switch among the host's arguments (argv after the program). An option's value never is
// one, so a password of "-flavor" stays the client's; and a switch without a value never takes the
// option that follows it.
inline Switch Find(const std::vector<std::wstring>& Arguments) {
	Switch Found;
	Found.Positions.assign(Arguments.size(), false);
	for (size_t Index = 0; Index < Arguments.size(); ++Index) {
		if (rodat_detail::IsValueOption(Arguments[Index].c_str())) {
			++Index;  // its value is the client's, whatever it looks like
			continue;
		}
		if (_wcsicmp(Arguments[Index].c_str(), L"-flavor") != 0) {
			continue;
		}
		Found.Positions[Index] = true;
		Found.Value = std::wstring();
		if (Index + 1 < Arguments.size() && !Arguments[Index + 1].empty() && Arguments[Index + 1][0] != L'-') {
			++Index;
			Found.Positions[Index] = true;
			Found.Value = Arguments[Index];
		}
	}
	return Found;
}

// The game's argument for a switch value, or empty for a value that names no channel.
inline std::wstring GameArgument(const std::wstring& Value) {
	for (const wchar_t* Channel : {L"test", L"beta", L"stable"}) {
		if (_wcsicmp(Value.c_str(), Channel) == 0) {
			return std::wstring(L" -MattekarFlavor=") + Channel;
		}
	}
	return std::wstring();
}

} // namespace flavor
