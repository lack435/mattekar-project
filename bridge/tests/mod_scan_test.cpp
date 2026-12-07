// Which of the player's UI mods the host passes to the game (ADR 0050 section 4), and why it
// skips the rest.
#include "../tools/mod_scan.h"

#include <cassert>
#include <cstdio>
#include <map>

int wmain() {
	using namespace mod_scan;
	const std::wstring root = L"C:\\Users\\p\\AppData\\Local\\Mattekar";
	const std::wstring mods = root + L"\\Mods";
	const BuildPlugins build{L"5.8.3", {L"AcBridge", L"Paper2D"}};

	auto descriptor = [](const std::wstring& extra) {
		return L"{\"FileVersion\": 3, \"CanContainContent\": true, \"Modules\": [],"
			L" \"EnabledByDefault\": true, \"EngineVersion\": \"5.8.3\"" + extra + L"}";
	};
	std::map<std::wstring, std::wstring> files;
	auto put = [&](const std::wstring& name, const std::wstring& text) {
		files[mods + L"\\" + name + L"\\" + name + L".uplugin"] = text;
	};
	std::vector<std::wstring> folders;
	auto list = [&](const std::wstring& path) {
		assert(path == mods);
		return folders;
	};
	auto read = [&](const std::wstring& path) -> std::optional<std::wstring> {
		const auto found = files.find(path);
		return found == files.end() ? std::nullopt : std::optional<std::wstring>(found->second);
	};

	// A good mod loads; the scan names its descriptor, in folder-name order.
	folders = {L"Zeta", L"alpha"};
	put(L"Zeta", descriptor(L""));
	put(L"alpha", descriptor(L", \"Plugins\": [{\"Name\": \"AcBridge\", \"Enabled\": true}]"));
	Scan scan = ScanMods(root, build, L"", list, read);
	assert(scan.descriptors.size() == 2);
	assert(scan.descriptors[0] == mods + L"\\alpha\\alpha.uplugin");
	assert(scan.descriptors[1] == mods + L"\\Zeta\\Zeta.uplugin");
	assert(PluginArguments(scan.descriptors) ==
		L" -PLUGIN=\"" + mods + L"\\alpha\\alpha.uplugin\" -PLUGIN=\"" + mods +
		L"\\Zeta\\Zeta.uplugin\"");

	// Every skip rule, each with its reason; the good mod beside them still loads.
	folders = {L"Good", L"Coded", L"Off", L"OldEngine", L"NoEngine", L"Broken", L"paper2d",
		L"Empty"};
	files.clear();
	put(L"Good", descriptor(L""));
	put(L"Coded", L"{\"Modules\": [{\"Name\": \"Coded\", \"Type\": \"Runtime\"}],"
		L" \"EngineVersion\": \"5.8.3\"}");
	put(L"Off", L"{\"EnabledByDefault\": false, \"EngineVersion\": \"5.8.3\"}");
	put(L"OldEngine", L"{\"EngineVersion\": \"5.7.4\"}");
	put(L"NoEngine", L"{\"CanContainContent\": true}");
	put(L"Broken", L"{\"EngineVersion\": \"5.8.3\",");
	put(L"paper2d", descriptor(L""));
	scan = ScanMods(root, build, L"", list, read);
	assert(scan.descriptors.size() == 1 && scan.descriptors[0] == mods + L"\\Good\\Good.uplugin");
	auto noted = [&](const std::wstring& line) {
		return std::find(scan.notes.begin(), scan.notes.end(), line) != scan.notes.end();
	};
	assert(noted(L"mods: loading Good"));
	assert(noted(L"mods: skipped Coded: it declares a module (a mod is content only)"));
	assert(noted(L"mods: skipped Off: it disables itself (\"EnabledByDefault\": false)"));
	assert(noted(L"mods: skipped OldEngine: it was cooked by engine 5.7.4; this build is 5.8.3"));
	assert(noted(L"mods: skipped NoEngine: it names no engine version (cook it with "
		L"tools/ui_mod_pak.py)"));
	assert(noted(L"mods: skipped Broken: its descriptor does not parse"));
	assert(noted(L"mods: skipped paper2d: it takes the name of a plugin this build ships"));
	assert(noted(L"mods: skipped Empty: it has no Empty.uplugin"));
	assert(scan.notes.size() == folders.size());

	// No readable shipped_plugins.json: nothing loads, and the log says why.
	scan = ScanMods(root, std::nullopt, L"", list, read);
	assert(scan.descriptors.empty() && scan.notes.size() == 1);
	assert(scan.notes[0] == L"mods: this build has no readable shipped_plugins.json; none of 8 "
		L"loaded from " + mods);

	// -nomods: the recovery path loads none, whatever is installed.
	assert(IsNoModsArg(L"-nomods") && IsNoModsArg(L"-NoMods") && !IsNoModsArg(L"-nomod"));
	scan = ScanMods(root, build, L"-nomods given", list, read);
	assert(scan.descriptors.empty() && scan.notes.size() == 1 &&
		scan.notes[0] == L"mods: -nomods given; none loaded from " + mods);

	// The player's saved choice in setup (update.json "mods": false) turns mods off until it is
	// turned back on; anything else, absent included, leaves them on.
	assert(ModsTurnedOff(L"{\"channel\": \"stable\", \"mods\": false}"));
	assert(!ModsTurnedOff(L"{\"channel\": \"stable\", \"mods\": true}"));
	assert(!ModsTurnedOff(L"{\"channel\": \"stable\"}"));
	assert(!ModsTurnedOff(L"{\"mods\": \"false\"}") && !ModsTurnedOff(L"not json"));
	scan = ScanMods(root, build, L"turned off in setup", list, read);
	assert(scan.descriptors.empty() && scan.notes.size() == 1 &&
		scan.notes[0] == L"mods: turned off in setup; none loaded from " + mods);

	// -nomods is a switch only where it stands alone: the value of a client option that takes
	// one (a password) is the client's and is never the switch.
	auto valueOption = [](const wchar_t* token) {
		return _wcsicmp(token, L"-a") == 0 || _wcsicmp(token, L"-v") == 0 ||
			_wcsicmp(token, L"-h") == 0 || _wcsicmp(token, L"-p") == 0 ||
			_wcsicmp(token, L"-user") == 0;
	};
	const std::vector<std::wstring> passwordArgs = {L"-a", L"acct", L"-v", L"-nomods", L"-h",
		L"host:9000"};
	auto switches = NoModsSwitches(passwordArgs, valueOption);
	assert(std::find(switches.begin(), switches.end(), true) == switches.end());
	const std::vector<std::wstring> recoveryArgs = {L"-a", L"acct", L"-NoMods", L"-user", L"Re"};
	switches = NoModsSwitches(recoveryArgs, valueOption);
	assert(switches == std::vector<bool>({false, false, true, false, false}));

	// Unreal reads descriptor keys case-insensitively, so the host does too.
	files.clear();
	folders = {L"Lower"};
	put(L"Lower", L"{\"enabledbydefault\": false, \"engineversion\": \"5.8.3\"}");
	scan = ScanMods(root, build, L"", list, read);
	assert(scan.descriptors.empty() &&
		scan.notes[0] == L"mods: skipped Lower: it disables itself (\"EnabledByDefault\": false)");

	// A key named twice (in any case) is ambiguous between the host and the game: a hidden
	// "Modules" behind an empty "modules" must not slip a code module through.
	files.clear();
	folders = {L"Twice"};
	put(L"Twice", L"{\"modules\": [], \"Modules\": [{\"Name\": \"X\", \"Type\": \"Runtime\"}],"
		L" \"EngineVersion\": \"5.8.3\"}");
	scan = ScanMods(root, build, L"", list, read);
	assert(scan.descriptors.empty() &&
		scan.notes[0] == L"mods: skipped Twice: its descriptor names \"Modules\" twice");
	// Many distinct keys stay cheap to check, and their repeat is still found.
	std::wstring manyKeys = L"{\"EngineVersion\": \"5.8.3\"";
	for (int key = 0; key < 20000; ++key) {
		manyKeys += L", \"k" + std::to_wstring(key) + L"\": 0";
	}
	put(L"Twice", manyKeys + L", \"K19999\": 1}");
	scan = ScanMods(root, build, L"", list, read);
	assert(scan.descriptors.empty() &&
		scan.notes[0].find(L"names \"") != std::wstring::npos);

	// No mods installed: nothing to pass and nothing to say.
	folders.clear();
	scan = ScanMods(root, build, L"", list, read);
	assert(scan.descriptors.empty() && scan.notes.empty());

	// The shipped list the release writes; anything else is unreadable.
	const auto parsed = ParseBuildPlugins(
		L"\xFEFF{\"engine_version\": \"5.8.3\", \"plugins\": [\"AcBridge\", \"Paper2D\"]}\r\n");
	assert(parsed && parsed->engineVersion == L"5.8.3" && parsed->plugins.size() == 2);
	assert(!ParseBuildPlugins(L"{\"plugins\": []}"));
	assert(!ParseBuildPlugins(L"{\"engine_version\": \"5.8.3\", \"plugins\": [1]}"));
	assert(!ParseBuildPlugins(L"not json"));

	// The reader handles what real descriptors hold: escapes, numbers, nesting, nothing trailing.
	const auto json = ParseJson(L"{\"a\": \"x\\\"\\u0041\", \"n\": -1.5e3, \"o\": {\"k\": [null, "
		L"false]}}");
	assert(json && json->Find(L"a")->text == L"x\"A" && json->Find(L"n")->text == L"-1.5e3");
	assert(json->Find(L"o")->Find(L"k")->items.size() == 2);
	assert(!ParseJson(L"{} {}") && !ParseJson(L"[1,]") && !ParseJson(L"{\"a\" 1}"));
	// JSON's number grammar, not any run of number characters.
	assert(ParseJson(L"[0, -0, 12, 1.5, 2e10, 3E-2, -4.25e+3]"));
	assert(!ParseJson(L"[1+2]") && !ParseJson(L"[1e]") && !ParseJson(L"[01]") &&
		!ParseJson(L"[1.]") && !ParseJson(L"[-]") && !ParseJson(L"[.5]"));

	std::puts("mod_scan_test: OK");
	return 0;
}
