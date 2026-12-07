// Where the host reads its config (#1828): the install root in an ADR 0047 player install, so it
// survives updates; beside the host anywhere else. Only MattekarHost.cfg is read (#1827). And
// which acclient.exe it starts: the config's, else the game folder setup recorded (#1869).
#include "../tools/host_config.h"

#include <cassert>
#include <cstdio>
#include <set>

int wmain() {
    using host_config::ChooseConfig;
    using host_config::InstallRoot;
    auto folderWith = [](std::set<std::wstring> files) {
        return [files](const std::wstring& path) { return files.count(path) != 0; };
    };
    const std::wstring root = L"C:\\Users\\p\\AppData\\Local\\Mattekar";
    const std::wstring game = root + L"\\versions\\2026.09.27.1\\game";
    const std::wstring rootConfig = root + L"\\MattekarHost.cfg";

    // A player install: the host in versions\<v>\game\ reads <root>\MattekarHost.cfg, however it
    // was started (the front door, or a launcher pointed straight at the version's host).
    assert(InstallRoot(game) == root);
    auto choice = ChooseConfig(game, folderWith({rootConfig}));
    assert(choice.found && choice.path == rootConfig);
    assert(choice.note == L"read " + rootConfig);
    // Every version reads the same file, so an update keeps the player's settings.
    assert(ChooseConfig(root + L"\\versions\\2026.10.02.3\\game", folderWith({rootConfig})).path ==
           rootConfig);
    // Folder names are case-insensitive on Windows.
    assert(InstallRoot(root + L"\\Versions\\2026.09.27.1\\Game") == root);

    // A copy left in the version folder is not the config: only the root's is.
    choice = ChooseConfig(game, folderWith({game + L"\\MattekarHost.cfg"}));
    assert(!choice.found && choice.path == rootConfig);

    // Missing: the defaults apply, and the log names where the file would be.
    choice = ChooseConfig(game, folderWith({}));
    assert(!choice.found);
    assert(choice.note == L"no MattekarHost.cfg at " + rootConfig + L"; using defaults");

    // The name before the rename, achost.cfg, is not read, beside the host or at the root.
    choice = ChooseConfig(game, folderWith({game + L"\\achost.cfg", root + L"\\achost.cfg"}));
    assert(!choice.found);
    assert(choice.note == L"no MattekarHost.cfg at " + rootConfig + L"; using defaults");

    // Anywhere else (a developer's bridge\Release, a product bundle's game\): beside the host.
    const std::wstring release = L"C:\\src\\mattekar\\bridge\\Release";
    assert(InstallRoot(release).empty());
    choice = ChooseConfig(release, folderWith({release + L"\\MattekarHost.cfg"}));
    assert(choice.found && choice.path == release + L"\\MattekarHost.cfg");
    choice = ChooseConfig(release, folderWith({release + L"\\achost.cfg"}));
    assert(!choice.found && choice.path == release + L"\\MattekarHost.cfg");
    const std::wstring bundleGame = L"D:\\dist\\bundle\\game";
    assert(ChooseConfig(bundleGame, folderWith({})).path == bundleGame + L"\\MattekarHost.cfg");

    // Only the exact layout names a root: a folder that is not a version, a retiring version, a
    // host outside game\, or a path with nothing above versions\.
    for (const std::wstring& notInstall :
         {root + L"\\versions\\latest\\game", root + L"\\versions\\.retiring-2026.09.27.1\\game",
          root + L"\\versions\\2026.09.27.1\\setup", root + L"\\other\\2026.09.27.1\\game",
          std::wstring(L"versions\\2026.09.27.1\\game"), std::wstring(L"game"), std::wstring()}) {
        assert(InstallRoot(notInstall).empty());
    }

    // Setup's Utf8JsonWriter stores backslashes, apostrophes and Unicode as JSON escapes.
    using host_config::ParseDatDirectory;
    using host_config::ChooseClient;
    const std::wstring dat = L"D:\\G\u00e4mes\\Asheron's Call";
    assert(ParseDatDirectory(LR"({"base_url":"https://example.test/", "checks":false,
        "dat":"D:\\G\u00E4mes\\Asheron\u0027s Call", "skipped_version":null})") == dat);
    assert(ParseDatDirectory(LR"({"dat":"\\\\server\\share\\AC\\"})") == L"\\\\server\\share\\AC\\");
    assert(ParseDatDirectory(LR"({"dat":"D:/Games/AC"})") == L"D:/Games/AC");
    assert(ParseDatDirectory(LR"({"dat":"D:\uD83D\uDE00"})") == L"D:\xD83D\xDE00");
    for (const wchar_t* json : {L"", L"{}", LR"({"dat":null})", LR"({"dat":false})",
         LR"({"channel":"dat"})", LR"({"dat":"D:\q"})", LR"({"dat":"D:\uZZZZ"})",
         LR"({"dat":"D:\u0000hidden"})", LR"({"dat":"D:\u123"})",
         LR"({"dat":"D:/AC",})", LR"({"dat":"D:/AC")", LR"({"dat":"D:/AC"}junk)"}) {
        assert(ParseDatDirectory(json).empty());
    }

    // Setup's whole update.json for a Typical install, byte for byte as the wizard test
    // "update.json records the game folder as setup writes it" pins it: the retail folder's
    // apostrophe arrives as \u0027. Read literally, the folder would not exist and the host
    // would quietly fall back to the retail default, hiding a broken Custom install.
    assert(ParseDatDirectory(L"{\n  \"base_url\": \"https://example.test/player/\",\n"
        L"  \"channel\": \"stable\",\n  \"checks\": true,\n"
        L"  \"dat\": \"C:\\\\Turbine\\\\Asheron\\u0027s Call\",\n  \"mods\": true,\n"
        L"  \"skipped_version\": null,\n  \"trust_key\": null\n}\n") ==
        L"C:\\Turbine\\Asheron's Call");

    // Which client the host starts (#1869).
    const std::wstring config = root + L"\\MattekarHost.cfg";
    const std::wstring update = root + L"\\update.json";
    const std::wstring recordedClient = dat + L"\\acclient.exe";
    const std::wstring overrideClient = L"E:\\Custom AC\\acclient.exe";
    const std::wstring defaultClient = host_config::kDefaultClient;
    const auto clients = folderWith({overrideClient, recordedClient, defaultClient});
    // acclient= wins, even over a game folder that has a client.
    choice = ChooseClient(overrideClient, config, dat, update, clients);
    assert(choice.found && choice.path == overrideClient);
    assert(choice.note == L"acclient " + overrideClient + L" (acclient= in " + config + L")");
    // The game folder chosen in setup, when it has acclient.exe (a trailing separator is fine).
    choice = ChooseClient(L"", config, dat + L"\\", update, clients);
    assert(choice.found && choice.path == recordedClient);
    assert(choice.note == L"acclient " + recordedClient +
        L" (the game folder chosen in setup, recorded in " + update + L")");
    choice = ChooseClient(L"", config, L"E:\\", update, folderWith({L"E:\\acclient.exe"}));
    assert(choice.found && choice.path == L"E:\\acclient.exe");
    // A game folder without a client (a copy of the DATs) stays chosen and is reported missing,
    // even with the retail client installed: another installation's client would read other
    // DATs than the ones Mattekar built its content from.
    choice = ChooseClient(L"", config, dat, update, folderWith({defaultClient}));
    assert(!choice.found && choice.path == recordedClient);
    // No game folder recorded (a developer's host, no update.json, "dat": null).
    choice = ChooseClient(L"", config, L"", update, clients);
    assert(choice.found && choice.path == defaultClient);
    assert(choice.note == L"acclient " + defaultClient + L" (the retail default)");
    choice = ChooseClient(L"", config, L"", update, folderWith({}));
    assert(!choice.found && choice.path == defaultClient);
    // A configured client that is missing stays chosen: the player set it on purpose, so the
    // host reports it rather than starting another client.
    choice = ChooseClient(overrideClient, config, dat, update, folderWith({recordedClient, defaultClient}));
    assert(!choice.found && choice.path == overrideClient);

    // #3779: only a 64-bit image is taken for the game; the 32-bit front door beside a
    // developer's host is passed over. A PE header at 0x80 with the given machine.
    auto image = [](unsigned machine) {
        std::string bytes(0x100, '\0');
        bytes[0] = 'M'; bytes[1] = 'Z';
        bytes[0x3C] = static_cast<char>(0x80);
        bytes[0x80] = 'P'; bytes[0x81] = 'E';
        bytes[0x84] = static_cast<char>(machine & 0xFF);
        bytes[0x85] = static_cast<char>(machine >> 8);
        return bytes;
    };
    auto isWin64 = [](const std::string& bytes, size_t size) {
        return host_config::IsWin64Image(reinterpret_cast<const unsigned char*>(bytes.data()), size);
    };
    assert(isWin64(image(0x8664), 0x100));   // x64: the game
    assert(isWin64(image(0xAA64), 0x100));   // ARM64
    assert(!isWin64(image(0x014C), 0x100));  // x86: the front door
    assert(!isWin64(image(0x8664), 0x84));   // cut off before the machine field
    std::string notPe = image(0x8664);
    notPe[0x80] = 'N';
    assert(!isWin64(notPe, 0x100));
    std::string farHeader = image(0x8664);
    farHeader[0x3F] = static_cast<char>(0x7F);  // e_lfanew past the bytes read
    assert(!isWin64(farHeader, 0x100));
    assert(!isWin64(std::string("MZ"), 2));

    std::puts("host_config_test: ok");
    return 0;
}
