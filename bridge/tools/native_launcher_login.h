#pragma once

#include "lobby_login.h"
#include "ac_lobby_link.h"

namespace native_launcher_login {

struct Request {
	lobby_login::Login Credentials;
	std::wstring Character;
	Request() = default;
	Request(const Request&) = delete;
	Request& operator=(const Request&) = delete;
	~Request() {
		SecureZeroMemory(Credentials.Password.data(), Credentials.Password.size() * sizeof(wchar_t));
	}
};

// The launcher's original command line is never used to construct the UE command line.
inline std::wstring UeArguments(const std::wstring& PipeName) {
	return L" -MattekarBackend=native -MattekarNativeLogin=" + PipeName;
}

inline std::wstring Parse(const std::vector<std::wstring>& Arguments, Request& Out) {
	lobby_login::Request Login;
	struct PasswordGuard {
		std::wstring& Value;
		~PasswordGuard() { SecureZeroMemory(Value.data(), Value.size() * sizeof(wchar_t)); }
	} Guard{Login.Password};
	std::wstring Endpoint;
	std::wstring Account;
	PasswordGuard AccountGuard{Account}; // GDLE carries the password in -a.
	bool bSeparatePassword = false;
	bool bSeparatePort = false;
	for (size_t Index = 0; Index < Arguments.size(); ++Index) {
		const wchar_t* Option = Arguments[Index].c_str();
		if (!rodat_detail::IsValueOption(Option) && _wcsicmp(Option, L"-rodat") != 0) {
			continue;
		}
		if (Index + 1 == Arguments.size()) {
			return L"A launcher login option is missing its value.";
		}
		const std::wstring& Value = Arguments[++Index];
		if (_wcsicmp(Option, L"-a") == 0) {
			Account = Value;
		} else if (_wcsicmp(Option, L"-v") == 0) {
			Login.Password = Value;
			bSeparatePassword = true;
		} else if (_wcsicmp(Option, L"-h") == 0) {
			Endpoint = Value;
		} else if (_wcsicmp(Option, L"-p") == 0) {
			Login.Port = Value;
			bSeparatePort = true;
		} else if (_wcsicmp(Option, L"-user") == 0) {
			Out.Character = Value;
		}
	}
	Login.Emulator = bSeparatePort && !bSeparatePassword ? L"GDLE" : L"ACE";
	if (Login.Emulator == L"GDLE") {
		const size_t Split = Account.find(L':');
		if (Split == std::wstring::npos) {
			return L"The launcher did not supply an account and password.";
		}
		Login.Account = Account.substr(0, Split);
		Login.Password = Account.substr(Split + 1);
	} else {
		Login.Account = Account;
	}
	Login.Host = Endpoint;
	const size_t Colon = Endpoint.find(L':');
	if (Colon != std::wstring::npos) {
		Login.Host = Endpoint.substr(0, Colon);
		Login.Port = Endpoint.substr(Colon + 1);
	} else if (!bSeparatePort) {
		Login.Port = L"9000";
	}
	return lobby_login::Validate(Login, Out.Credentials);
}

// Encoding fails rather than truncating any credential. Every converted field is scrubbed.
inline bool AddField(AcLobbyWriter& Writer, uint8_t Key, const std::wstring& Value) {
	const int Length = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, Value.data(),
		static_cast<int>(Value.size()), nullptr, 0, nullptr, nullptr);
	if ((Length == 0 && !Value.empty()) || Length > static_cast<int>(AC_LOBBY_MAX_FIELD)) {
		return false;
	}
	std::string Text(static_cast<size_t>(Length), '\0');
	if (Length > 0) {
		WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, Value.data(), static_cast<int>(Value.size()),
			Text.data(), Length, nullptr, nullptr);
	}
	AcLobby_AddField(&Writer, Key, Text.data(), static_cast<uint32_t>(Text.size()));
	SecureZeroMemory(Text.data(), Text.size());
	return !Writer.failed;
}

inline uint32_t Encode(const Request& Login, uint8_t* Frame, uint32_t Capacity) {
	AcLobbyWriter Writer{};
	AcLobby_Begin(&Writer, Frame, Capacity, AC_LOBBY_LAUNCHER_LOGIN);
	const lobby_login::Login& Credentials = Login.Credentials;
	if (!AddField(Writer, AC_LOBBY_FIELD_VERSION, L"1") ||
		!AddField(Writer, AC_LOBBY_FIELD_HOST, Credentials.Host) ||
		!AddField(Writer, AC_LOBBY_FIELD_PORT, std::to_wstring(Credentials.Port)) ||
		!AddField(Writer, AC_LOBBY_FIELD_EMULATOR, Credentials.Kind == lobby_login::Emulator::Ace ? L"ACE" : L"GDLE") ||
		!AddField(Writer, AC_LOBBY_FIELD_ACCOUNT, Credentials.Account) ||
		!AddField(Writer, AC_LOBBY_FIELD_PASSWORD, Credentials.Password) ||
		!AddField(Writer, AC_LOBBY_FIELD_CHARACTER, Login.Character)) {
		SecureZeroMemory(Frame, Capacity);
		return 0;
	}
	return AcLobby_Finish(&Writer);
}

} // namespace native_launcher_login
