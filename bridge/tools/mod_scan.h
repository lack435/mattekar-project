#pragma once
// The player's UI mods (ADR 0050 section 4): in a player install the host lists
// <install root>\Mods\<Name>\<Name>.uplugin and passes each mod it accepts to the game as
// -PLUGIN="<descriptor>", so mods live beside Saved\ and survive updates. A mod is skipped,
// with the reason logged, when its descriptor does not parse, declares a module, disables
// itself, names another engine version than the build's, or takes the name of a plugin the
// build ships. The build's engine version and shipped plugin names come from a loose
// shipped_plugins.json beside the host (written by release bundling; the build's own plugin
// manifest is inside its pak). -nomods on the command line loads none: the recovery path when
// a mod breaks the game. Header-only, with file access injected, so
// bridge/tests/mod_scan_test.cpp exercises the rules.
#include <algorithm>
#include <cwchar>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace mod_scan {

inline constexpr wchar_t kModsFolder[] = L"Mods";
inline constexpr wchar_t kShippedPluginsName[] = L"shipped_plugins.json";
inline constexpr wchar_t kNoModsArg[] = L"-nomods";

// A JSON value, as much of one as a plugin descriptor needs.
struct Json {
	enum class Kind { Null, Bool, Number, String, Array, Object };
	Kind kind = Kind::Null;
	bool boolean = false;
	std::wstring text;  // a string's value, or a number's spelling
	std::vector<Json> items;
	std::vector<std::pair<std::wstring, Json>> members;

	// The member named Key in an object, or null when there is none. Case-insensitive, as
	// Unreal reads a plugin descriptor, so the host and the game agree on what a mod says.
	const Json* Find(const std::wstring& Key) const {
		for (const auto& Member : members) {
			if (_wcsicmp(Member.first.c_str(), Key.c_str()) == 0) {
				return &Member.second;
			}
		}
		return nullptr;
	}
};

namespace detail {

struct Parser {
	const std::wstring& Text;
	size_t Position = 0;
	int Depth = 0;

	void SkipSpace() {
		while (Position < Text.size() && (Text[Position] == L' ' || Text[Position] == L'\t' ||
			Text[Position] == L'\r' || Text[Position] == L'\n')) {
			++Position;
		}
	}

	bool ReadString(std::wstring& Out) {
		if (Position >= Text.size() || Text[Position++] != L'"') {
			return false;
		}
		Out.clear();
		while (Position < Text.size()) {
			wchar_t Character = Text[Position++];
			if (Character == L'"') {
				return true;
			}
			if (Character < 0x20) {
				return false;
			}
			if (Character == L'\\') {
				if (Position >= Text.size()) {
					return false;
				}
				Character = Text[Position++];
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
						if (Position >= Text.size()) {
							return false;
						}
						const wchar_t Hex = Text[Position++];
						const unsigned Value = Hex >= L'0' && Hex <= L'9' ? Hex - L'0'
							: Hex >= L'a' && Hex <= L'f' ? Hex - L'a' + 10
							: Hex >= L'A' && Hex <= L'F' ? Hex - L'A' + 10 : 16;
						if (Value == 16) {
							return false;
						}
						CodeUnit = CodeUnit * 16 + Value;
					}
					Character = static_cast<wchar_t>(CodeUnit);
					break;
				}
				default: return false;
				}
			}
			Out += Character;
		}
		return false;
	}

	bool ReadValue(Json& Out) {
		if (++Depth > 64) {
			return false;
		}
		SkipSpace();
		if (Position >= Text.size()) {
			return false;
		}
		const wchar_t First = Text[Position];
		bool bRead = false;
		if (First == L'{') {
			bRead = ReadObject(Out);
		} else if (First == L'[') {
			bRead = ReadArray(Out);
		} else if (First == L'"') {
			Out.kind = Json::Kind::String;
			bRead = ReadString(Out.text);
		} else if (Text.compare(Position, 4, L"true") == 0) {
			Out.kind = Json::Kind::Bool;
			Out.boolean = true;
			Position += 4;
			bRead = true;
		} else if (Text.compare(Position, 5, L"false") == 0) {
			Out.kind = Json::Kind::Bool;
			Position += 5;
			bRead = true;
		} else if (Text.compare(Position, 4, L"null") == 0) {
			Position += 4;
			bRead = true;
		} else if (First == L'-' || (First >= L'0' && First <= L'9')) {
			bRead = ReadNumber(Out);
		}
		--Depth;
		return bRead;
	}

	// JSON's number grammar: -?(0|[1-9][0-9]*)(\.[0-9]+)?([eE][+-]?[0-9]+)?
	bool ReadNumber(Json& Out) {
		const size_t Start = Position;
		auto IsDigit = [&](size_t At) { return At < Text.size() && Text[At] >= L'0' && Text[At] <= L'9'; };
		auto Digits = [&]() {
			const size_t From = Position;
			while (IsDigit(Position)) {
				++Position;
			}
			return Position > From;
		};
		if (Position < Text.size() && Text[Position] == L'-') {
			++Position;
		}
		if (Position < Text.size() && Text[Position] == L'0') {
			++Position;
		} else if (!Digits()) {
			return false;
		}
		if (Position < Text.size() && Text[Position] == L'.') {
			++Position;
			if (!Digits()) {
				return false;
			}
		}
		if (Position < Text.size() && (Text[Position] == L'e' || Text[Position] == L'E')) {
			++Position;
			if (Position < Text.size() && (Text[Position] == L'+' || Text[Position] == L'-')) {
				++Position;
			}
			if (!Digits()) {
				return false;
			}
		}
		Out.kind = Json::Kind::Number;
		Out.text = Text.substr(Start, Position - Start);
		return true;
	}

	bool ReadArray(Json& Out) {
		Out.kind = Json::Kind::Array;
		++Position;  // [
		SkipSpace();
		if (Position < Text.size() && Text[Position] == L']') {
			++Position;
			return true;
		}
		while (true) {
			Json Item;
			if (!ReadValue(Item)) {
				return false;
			}
			Out.items.push_back(std::move(Item));
			SkipSpace();
			if (Position < Text.size() && Text[Position] == L',') {
				++Position;
				continue;
			}
			if (Position < Text.size() && Text[Position] == L']') {
				++Position;
				return true;
			}
			return false;
		}
	}

	bool ReadObject(Json& Out) {
		Out.kind = Json::Kind::Object;
		++Position;  // {
		SkipSpace();
		if (Position < Text.size() && Text[Position] == L'}') {
			++Position;
			return true;
		}
		while (true) {
			SkipSpace();
			std::wstring Key;
			if (!ReadString(Key)) {
				return false;
			}
			SkipSpace();
			if (Position >= Text.size() || Text[Position++] != L':') {
				return false;
			}
			Json Value;
			if (!ReadValue(Value)) {
				return false;
			}
			Out.members.emplace_back(std::move(Key), std::move(Value));
			SkipSpace();
			if (Position < Text.size() && Text[Position] == L',') {
				++Position;
				continue;
			}
			if (Position < Text.size() && Text[Position] == L'}') {
				++Position;
				return true;
			}
			return false;
		}
	}
};

inline bool EqualsIgnoringCase(const std::wstring& Left, const std::wstring& Right) {
	return _wcsicmp(Left.c_str(), Right.c_str()) == 0;
}

}  // namespace detail

// The whole of Text as one JSON value (a leading byte-order mark is allowed), or nothing.
inline std::optional<Json> ParseJson(const std::wstring& Text) {
	detail::Parser Reader{Text};
	if (!Text.empty() && Text[0] == 0xFEFF) {
		Reader.Position = 1;
	}
	Json Value;
	if (!Reader.ReadValue(Value)) {
		return std::nullopt;
	}
	Reader.SkipSpace();
	if (Reader.Position != Text.size()) {
		return std::nullopt;
	}
	return Value;
}

// What the build says about itself: {"engine_version": "5.8.3", "plugins": ["AcBridge", ...]}.
struct BuildPlugins {
	std::wstring engineVersion;
	std::vector<std::wstring> plugins;
};

inline std::optional<BuildPlugins> ParseBuildPlugins(const std::wstring& Text) {
	const std::optional<Json> Root = ParseJson(Text);
	if (!Root || Root->kind != Json::Kind::Object) {
		return std::nullopt;
	}
	const Json* Version = Root->Find(L"engine_version");
	const Json* Plugins = Root->Find(L"plugins");
	if (!Version || Version->kind != Json::Kind::String || Version->text.empty() || !Plugins ||
		Plugins->kind != Json::Kind::Array) {
		return std::nullopt;
	}
	BuildPlugins Build;
	Build.engineVersion = Version->text;
	for (const Json& Name : Plugins->items) {
		if (Name.kind != Json::Kind::String) {
			return std::nullopt;
		}
		Build.plugins.push_back(Name.text);
	}
	return Build;
}

// Whether Argument is -nomods (any case).
inline bool IsNoModsArg(const wchar_t* Argument) {
	return Argument && _wcsicmp(Argument, kNoModsArg) == 0;
}

// Which of Arguments (the host's argv after the program) are the -nomods switch. The value of
// a client option that takes one (IsValueOption: -a, -v, -h, -p, -user; rodat.h) is never the
// switch, so a password of "-nomods" stays the client's password.
template <typename ValueOptionType>
std::vector<bool> NoModsSwitches(const std::vector<std::wstring>& Arguments,
	ValueOptionType IsValueOption) {
	std::vector<bool> Switches(Arguments.size(), false);
	for (size_t Index = 0; Index < Arguments.size(); ++Index) {
		if (IsValueOption(Arguments[Index].c_str())) {
			++Index;  // its value, verbatim
			continue;
		}
		Switches[Index] = IsNoModsArg(Arguments[Index].c_str());
	}
	return Switches;
}

// Why the descriptor Text of the mod in folder Name may not load, or nothing when it may.
inline std::optional<std::wstring> RejectReason(const std::wstring& Name, const std::wstring& Text,
	const BuildPlugins& Build) {
	const std::optional<Json> Root = ParseJson(Text);
	if (!Root || Root->kind != Json::Kind::Object) {
		return L"its descriptor does not parse";
	}
	// Unreal reads some descriptor keys exactly and some case-insensitively, so a key named
	// twice in different case could mean one thing to the host and another to the game.
	std::vector<const std::wstring*> Keys;
	Keys.reserve(Root->members.size());
	for (const auto& Member : Root->members) {
		Keys.push_back(&Member.first);
	}
	std::sort(Keys.begin(), Keys.end(), [](const std::wstring* Left, const std::wstring* Right) {
		return _wcsicmp(Left->c_str(), Right->c_str()) < 0;
	});
	for (size_t Index = 1; Index < Keys.size(); ++Index) {
		if (detail::EqualsIgnoringCase(*Keys[Index - 1], *Keys[Index])) {
			return L"its descriptor names \"" + *Keys[Index] + L"\" twice";
		}
	}
	if (const Json* Modules = Root->Find(L"Modules")) {
		if (Modules->kind != Json::Kind::Array) {
			return L"its descriptor does not parse";
		}
		if (!Modules->items.empty()) {
			return L"it declares a module (a mod is content only)";
		}
	}
	if (const Json* Enabled = Root->Find(L"EnabledByDefault")) {
		if (Enabled->kind != Json::Kind::Bool) {
			return L"its descriptor does not parse";
		}
		if (!Enabled->boolean) {
			return L"it disables itself (\"EnabledByDefault\": false)";
		}
	}
	const Json* Engine = Root->Find(L"EngineVersion");
	if (!Engine || Engine->kind != Json::Kind::String || Engine->text.empty()) {
		return L"it names no engine version (cook it with tools/ui_mod_pak.py)";
	}
	if (Engine->text != Build.engineVersion) {
		return L"it was cooked by engine " + Engine->text + L"; this build is " +
			Build.engineVersion;
	}
	for (const std::wstring& Shipped : Build.plugins) {
		if (detail::EqualsIgnoringCase(Shipped, Name)) {
			return L"it takes the name of a plugin this build ships";
		}
	}
	return std::nullopt;
}

// The mods the game gets, and one log line per mod (and per reason none load).
struct Scan {
	std::vector<std::wstring> descriptors;  // full paths, in folder-name order
	std::vector<std::wstring> notes;
};

// Whether the player turned mods off in setup: update.json's "mods" is false (absent is on).
inline bool ModsTurnedOff(const std::wstring& UpdateJson) {
	const std::optional<Json> Root = ParseJson(UpdateJson);
	if (!Root || Root->kind != Json::Kind::Object) {
		return false;
	}
	const Json* Mods = Root->Find(L"mods");
	return Mods && Mods->kind == Json::Kind::Bool && !Mods->boolean;
}

// Root is the install root; Build what shipped_plugins.json says, if it could be read; OffReason,
// when not empty, why no mod loads this launch (-nomods, or turned off in setup).
// ListFolders(path) gives the folder names directly under path; ReadText(path) a UTF-8 file's
// text, or nothing when it cannot be read.
template <typename ListType, typename ReadType>
Scan ScanMods(const std::wstring& Root, const std::optional<BuildPlugins>& Build,
	const std::wstring& OffReason, ListType ListFolders, ReadType ReadText) {
	Scan Result;
	const std::wstring Mods = Root + L"\\" + kModsFolder;
	if (!OffReason.empty()) {
		Result.notes.push_back(L"mods: " + OffReason + L"; none loaded from " + Mods);
		return Result;
	}
	std::vector<std::wstring> Names = ListFolders(Mods);
	if (Names.empty()) {
		return Result;
	}
	std::sort(Names.begin(), Names.end(), [](const std::wstring& Left, const std::wstring& Right) {
		return _wcsicmp(Left.c_str(), Right.c_str()) < 0;
	});
	if (!Build) {
		Result.notes.push_back(std::wstring(L"mods: this build has no readable ") +
			kShippedPluginsName + L"; none of " + std::to_wstring(Names.size()) +
			L" loaded from " + Mods);
		return Result;
	}
	for (const std::wstring& Name : Names) {
		const std::wstring Descriptor = Mods + L"\\" + Name + L"\\" + Name + L".uplugin";
		const std::optional<std::wstring> Text = ReadText(Descriptor);
		std::optional<std::wstring> Reason;
		if (!Text) {
			Reason = L"it has no " + Name + L".uplugin";
		} else {
			Reason = RejectReason(Name, *Text, *Build);
		}
		if (Reason) {
			Result.notes.push_back(L"mods: skipped " + Name + L": " + *Reason);
			continue;
		}
		Result.descriptors.push_back(Descriptor);
		Result.notes.push_back(L"mods: loading " + Name);
	}
	return Result;
}

// The game's command-line arguments for Descriptors: ` -PLUGIN="<path>"` each.
inline std::wstring PluginArguments(const std::vector<std::wstring>& Descriptors) {
	std::wstring Arguments;
	for (const std::wstring& Descriptor : Descriptors) {
		Arguments += L" -PLUGIN=\"" + Descriptor + L"\"";
	}
	return Arguments;
}

}  // namespace mod_scan
