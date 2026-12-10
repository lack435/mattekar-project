#pragma once

#include <optional>
#include <string>

#include "mod_scan.h"

namespace retail_dat_directory {

// No override for old settings. An empty override means a named assignment is unavailable.
inline std::optional<std::wstring> ForLauncher(const std::wstring& SettingsText,
    const std::wstring& LobbyText, const std::wstring& Endpoint) {
    using mod_scan::Json;
    const auto Settings = mod_scan::ParseJson(SettingsText);
    const Json* Encoded = Settings ? Settings->Find(L"dat_folders") : nullptr;
    if (!Encoded) return std::nullopt;
    if (Encoded->kind != Json::Kind::String) return std::wstring();
    const auto Folders = mod_scan::ParseJson(Encoded->text);
    if (!Folders || Folders->kind != Json::Kind::Array) return std::wstring();

    std::wstring Selected;
    const auto Lobby = mod_scan::ParseJson(LobbyText);
    const Json* Servers = Lobby ? Lobby->Find(L"servers") : nullptr;
    if (Servers && Servers->kind == Json::Kind::Array && !Endpoint.empty()) {
        for (const Json& Server : Servers->items) {
            const Json* Host = Server.Find(L"host");
            const Json* Port = Server.Find(L"port");
            if (Host && Host->kind == Json::Kind::String && Port && Port->kind == Json::Kind::Number &&
                _wcsicmp((Host->text + L":" + Port->text).c_str(), Endpoint.c_str()) == 0) {
                const Json* Folder = Server.Find(L"dat_folder");
                if (Folder && Folder->kind == Json::Kind::String) Selected = Folder->text;
                break;
            }
        }
    }

    const std::wstring Wanted = Selected.empty() ? L"retail" : Selected;
    std::wstring Legacy;
    for (const Json& Folder : Folders->items) {
        const Json* Id = Folder.Find(L"id");
        const Json* Path = Folder.Find(L"path");
        if (!Id || Id->kind != Json::Kind::String || !Path || Path->kind != Json::Kind::String) continue;
        if (Id->text == Wanted) return Path->text;
        if (Selected.empty() && Id->text == L"legacy") Legacy = Path->text;
    }
    return Legacy;
}

}  // namespace retail_dat_directory
