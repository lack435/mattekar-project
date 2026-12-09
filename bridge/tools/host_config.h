#pragma once
// The inner host's own files (#1751): achost.vcxproj builds MattekarHost.exe (the project and
// its sources keep the achost name). Its log sits beside it. Its optional config belongs to the
// player, not to a release, so in an ADR 0047 install it lives at the install root (#1828),
// beside current.json and the front door, where an update, a repair or the retirement of the
// version folder never touches it. Header-only so bridge/tests/host_config_test.cpp exercises
// the choice.
#include <optional>
#include <string>

#include "front_door.h"

namespace host_config {

inline constexpr wchar_t kInstallRootEnvironment[] = L"MATTEKAR_INSTALL_ROOT";

inline constexpr wchar_t kConfigName[] = L"MattekarHost.cfg";
inline constexpr wchar_t kLogName[] = L"MattekarHost.log";
inline constexpr wchar_t kDefaultClient[] = L"C:\\Turbine\\Asheron's Call\\acclient.exe";

// Setup owns update.json: a flat object of strings, booleans and nulls. Decode its
// string escapes (Utf8JsonWriter escapes non-ASCII names and apostrophes too).
// An absent/null dat or unreadable settings file leaves the legacy default in use.
inline std::wstring ParseDatDirectory(const std::wstring& Json) {
	size_t Position = 0;
	auto SkipSpace = [&]() {
		while (Position < Json.size() &&
			(Json[Position] == L' ' || Json[Position] == L'\t' ||
			 Json[Position] == L'\r' || Json[Position] == L'\n')) {
			++Position;
		}
	};
	auto ReadString = [&]() -> std::optional<std::wstring> {
		if (Position >= Json.size() || Json[Position++] != L'"') {
			return std::nullopt;
		}
		std::wstring Value;
		while (Position < Json.size()) {
			wchar_t Character = Json[Position++];
			if (Character == L'"') {
				return Value;
			}
			if (Character < 0x20) {
				return std::nullopt;
			}
			if (Character == L'\\') {
				if (Position >= Json.size()) {
					return std::nullopt;
				}
				Character = Json[Position++];
				switch (Character) {
				case L'"': case L'\\': case L'/': break;
				case L'b': Character = L'\b'; break;
				case L'f': Character = L'\f'; break;
				case L'n': Character = L'\n'; break;
				case L'r': Character = L'\r'; break;
				case L't': Character = L'\t'; break;
				case L'u': {
					unsigned CodeUnit = 0;
					for (int Digit = 0; Digit < 4; ++Digit) {
						if (Position >= Json.size()) {
							return std::nullopt;
						}
						const wchar_t Hex = Json[Position++];
						const unsigned ValueDigit = Hex >= L'0' && Hex <= L'9' ? Hex - L'0'
							: Hex >= L'a' && Hex <= L'f' ? Hex - L'a' + 10
							: Hex >= L'A' && Hex <= L'F' ? Hex - L'A' + 10 : 16;
						if (ValueDigit == 16) {
							return std::nullopt;
						}
						CodeUnit = CodeUnit * 16 + ValueDigit;
					}
					Character = static_cast<wchar_t>(CodeUnit);
					break;
				}
				default: return std::nullopt;
				}
			}
			Value += Character;
		}
		return std::nullopt;
	};
	SkipSpace();
	if (Position >= Json.size() || Json[Position++] != L'{') {
		return {};
	}
	SkipSpace();
	std::wstring Directory;
	while (Position < Json.size() && Json[Position] != L'}') {
		const std::optional<std::wstring> Key = ReadString();
		SkipSpace();
		if (!Key || Position >= Json.size() || Json[Position++] != L':') {
			return {};
		}
		SkipSpace();
		std::wstring Value;
		if (Position < Json.size() && Json[Position] == L'"') {
			const std::optional<std::wstring> Text = ReadString();
			if (!Text) {
				return {};
			}
			Value = *Text;
		} else {
			const size_t Start = Position;
			while (Position < Json.size() && Json[Position] >= L'a' && Json[Position] <= L'z') {
				++Position;
			}
			const std::wstring Literal = Json.substr(Start, Position - Start);
			if (Literal != L"null" && Literal != L"true" && Literal != L"false") {
				return {};
			}
		}
		if (*Key == L"dat") {
			Directory = Value;
		}
		SkipSpace();
		if (Position < Json.size() && Json[Position] == L',') {
			++Position;
			SkipSpace();
			if (Position >= Json.size() || Json[Position] != L'"') {
				return {};
			}
		} else {
			break;
		}
	}
	if (Position >= Json.size() || Json[Position++] != L'}') {
		return {};
	}
	SkipSpace();
	return Position == Json.size() && Directory.find(L'\0') == std::wstring::npos
		? Directory : std::wstring();
}

// The install root when `hostDirectory` is a version's game folder,
// <root>\versions\<YYYY.MM.DD.N>\game (ADR 0047); empty for any other folder (a developer's
// bridge\Release, a product bundle's game\). Read from the host's own path, so it holds however
// the host was started: by the front door (whichever version of it is running) or directly.
inline std::wstring InstallRoot(std::wstring hostDirectory) {
    auto isSeparator = [](wchar_t c) { return c == L'\\' || c == L'/'; };
    while (!hostDirectory.empty() && isSeparator(hostDirectory.back())) {
        hostDirectory.pop_back();
    }
    // Splits off the last path component; false when there is no separator to split at.
    auto popComponent = [&](std::wstring& path, std::wstring& component) {
        const size_t slash = path.find_last_of(L"\\/");
        if (slash == std::wstring::npos) {
            return false;
        }
        component = path.substr(slash + 1);
        path.erase(slash);
        return true;
    };
    std::wstring path = hostDirectory;
    std::wstring game, version, versions;
    if (!popComponent(path, game) || !popComponent(path, version) ||
        !popComponent(path, versions) || path.empty()) {
        return std::wstring();
    }
    if (_wcsicmp(game.c_str(), L"game") != 0 || _wcsicmp(versions.c_str(), L"versions") != 0 ||
        !front_door::IsVersion(version)) {
        return std::wstring();
    }
    return path;
}

// The config the host reads, and the line it logs about it (naming the full path, so a player
// or support can find it).
struct Choice {
    std::wstring path;  // where the config is, or would be
    bool found = false;
    std::wstring note;
};

// The real client the host starts (#1869), and the line it logs about the choice. It is chosen
// first and checked after: a missing chosen client fails the launch and is never replaced by
// another installation's, because the client must read the DATs Mattekar built its content from.
//   1. acclient= in MattekarHost.cfg (ConfigPath), used as given;
//   2. else acclient.exe in the game folder chosen in setup (the "dat" UpdatePath records) --
//      a retail install keeps acclient.exe beside its client_*.dat;
//   3. else, with no folder recorded (a developer's host, an install from before the field),
//      the retail default, kDefaultClient.
// `found` says whether the chosen file exists; `ExistsFile(path)` is injected for the tests.
template <typename ExistsType>
Choice ChooseClient(const std::wstring& Override, const std::wstring& ConfigPath,
	std::wstring GameFolder, const std::wstring& UpdatePath, ExistsType ExistsFile) {
	Choice Client;
	std::wstring Source;
	while (!GameFolder.empty() && (GameFolder.back() == L'\\' || GameFolder.back() == L'/')) {
		GameFolder.pop_back();
	}
	if (!Override.empty()) {
		Client.path = Override;
		Source = L"acclient= in " + ConfigPath;
	} else if (!GameFolder.empty()) {
		Client.path = GameFolder + L"\\acclient.exe";
		Source = L"the game folder chosen in setup, recorded in " + UpdatePath;
	} else {
		Client.path = kDefaultClient;
		Source = L"the retail default";
	}
	Client.found = ExistsFile(Client.path);
	Client.note = L"acclient " + Client.path + L" (" + Source + L")";
	return Client;
}

// <root>\MattekarHost.cfg in a player install, else MattekarHost.cfg beside the host (a
// developer's bridge\Release). Only that one file: any other name, or a copy in the other place,
// is not read. `exists(path)` says whether a file is there; injected so the rule is testable.
template <typename Exists>
Choice ChooseConfig(const std::wstring& hostDirectory, Exists exists) {
    const std::wstring root = InstallRoot(hostDirectory);
    Choice choice;
    choice.path = (root.empty() ? hostDirectory : root) + L"\\" + kConfigName;
    choice.found = exists(choice.path);
    choice.note = choice.found ? L"read " + choice.path
                               : std::wstring(L"no ") + kConfigName + L" at " + choice.path +
                                     L"; using defaults";
    return choice;
}

// Whether the first bytes of an executable are a 64-bit PE image (x64 or ARM64). The game is
// built only for Win64 and the front door is 32-bit, so a 32-bit Mattekar.exe beside a developer's
// host is the front door (#3779), never the game.
inline bool IsWin64Image(const unsigned char* Bytes, size_t Size) {
	if (!Bytes || Size < 0x40 || Bytes[0] != 'M' || Bytes[1] != 'Z') {
		return false;
	}
	const size_t Header = static_cast<size_t>(Bytes[0x3C]) | (static_cast<size_t>(Bytes[0x3D]) << 8) |
		(static_cast<size_t>(Bytes[0x3E]) << 16) | (static_cast<size_t>(Bytes[0x3F]) << 24);
	if (Header > Size || Size - Header < 6 || Bytes[Header] != 'P' || Bytes[Header + 1] != 'E' ||
		Bytes[Header + 2] != 0 || Bytes[Header + 3] != 0) {
		return false;
	}
	const unsigned Machine = static_cast<unsigned>(Bytes[Header + 4]) |
		(static_cast<unsigned>(Bytes[Header + 5]) << 8);
	return Machine == 0x8664u || Machine == 0xAA64u;  // IMAGE_FILE_MACHINE_AMD64, _ARM64
}

}  // namespace host_config
