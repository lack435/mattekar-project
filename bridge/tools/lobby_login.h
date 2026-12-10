#pragma once
// The host's side of a lobby login (ADR 0054): whether this launch is a lobby launch at all, the
// checks a login request from UE must pass, and the client arguments it becomes -- built the way
// ThwargLauncher builds them, so a lobby login reaches the client exactly as a launcher's would.
// Header-only and free of system calls so bridge/tests/lobby_login_test.cpp exercises it.
#include <string>
#include <vector>
#include <wchar.h>

#include "rodat.h"

namespace lobby_login {

enum class Emulator { Ace, Gdle };

// The login request's fields, decoded from UTF-8 (SERVER_NAME is UE's and only logged).
struct Request {
	std::wstring Host;
	std::wstring Port;
	std::wstring Emulator;
	std::wstring Account;
	std::wstring Password;
	std::wstring Decal;  // DECAL: "1" when the player ticked Load Decal
};

// A request that passed Validate.
struct Login {
	std::wstring Host;
	unsigned Port = 0;
	lobby_login::Emulator Kind = lobby_login::Emulator::Ace;
	std::wstring Account;
	std::wstring Password;
	bool bDecal = false;  // load Decal into the client (ADR 0054 "Decal")
	std::wstring DecalInject;  // Decal's Inject.dll, once the host's preflight found it (lobby_pipe::ReadLogin)
	std::wstring DatDirectory;
};

// True when the launch arguments carry a launcher login (-a or -h as an option, not as some
// option's value). Native delivers it over the private login pipe; explicit retail forwards it.
inline bool HasLauncherLogin(const std::vector<std::wstring>& Arguments) {
	for (size_t Index = 0; Index < Arguments.size(); ++Index) {
		const wchar_t* Argument = Arguments[Index].c_str();
		if (_wcsicmp(Argument, L"-a") == 0 || _wcsicmp(Argument, L"-h") == 0) {
			return true;
		}
		if (rodat_detail::IsValueOption(Argument)) {
			++Index;  // its value is the client's, whatever it looks like
		}
	}
	return false;
}

// Who a launcher login is for, never what its password is: the account name, the -user character,
// and the endpoint as host:port. Both launcher shapes give the same identity as a lobby login of
// the same account: ACE `-a account -v password -h host:port`, GDLE `-h host -p port
// -a account:password` (the account is what comes before -a's first ':').
struct LauncherIdentity {
	std::wstring Account;
	std::wstring Character;
	std::wstring Endpoint;
};

// A port as decimal digits (leading zeros allowed), 1-65535.
inline bool ParsePort(const std::wstring& Text, unsigned& OutPort) {
	OutPort = 0;
	if (Text.empty() || Text.size() > 5) {
		return false;
	}
	for (const wchar_t Character : Text) {
		if (Character < L'0' || Character > L'9') {
			return false;
		}
		OutPort = OutPort * 10 + static_cast<unsigned>(Character - L'0');
	}
	return OutPort >= 1 && OutPort <= 65535;
}

inline LauncherIdentity ReadLauncherIdentity(const std::vector<std::wstring>& Arguments) {
	LauncherIdentity Identity;
	std::wstring Account;
	std::wstring Host;
	std::wstring Port;
	bool bPassword = false;  // -v: the ACE shape, whose account is the whole -a value
	for (size_t Index = 0; Index + 1 < Arguments.size(); ++Index) {
		const wchar_t* Option = Arguments[Index].c_str();
		if (!rodat_detail::IsValueOption(Option)) {
			continue;
		}
		const std::wstring& Value = Arguments[++Index];
		if (_wcsicmp(Option, L"-a") == 0) {
			Account = Value;
		} else if (_wcsicmp(Option, L"-v") == 0) {
			bPassword = true;
		} else if (_wcsicmp(Option, L"-user") == 0) {
			Identity.Character = Value;
		} else if (_wcsicmp(Option, L"-h") == 0) {
			Host = Value;
		} else if (_wcsicmp(Option, L"-p") == 0) {
			Port = Value;
		}
	}
	// GDLE: -p and no -v, so -a is account:password (a GDLE account has no colon).
	const bool bGdle = !Port.empty() && !bPassword;
	Identity.Account = bGdle ? Account.substr(0, Account.find(L':')) : Account;
	Identity.Endpoint = Host;
	if (bGdle && !Host.empty() && Host.find(L':') == std::wstring::npos) {
		unsigned Number = 0;
		// The lobby's form (host:9000, never host:09000), so both paths share one identity.
		Identity.Endpoint += L":" + (ParsePort(Port, Number) ? std::to_wstring(Number) : Port);
	}
	return Identity;
}

inline bool HasControlCharacter(const std::wstring& Text) {
	for (const wchar_t Character : Text) {
		if (Character < 0x20 || Character == 0x7F) {
			return true;
		}
	}
	return false;
}

// Checks `In` and fills `Out`. Returns an empty string when the login can be attempted, else the
// player-facing sentence that says what is wrong.
inline std::wstring Validate(const Request& In, Login& Out) {
	if (In.Host.empty()) {
		return L"The server has no address.";
	}
	// A host name or IPv4 address and nothing else: the client reads -h <host>:<port> (ACE), so a
	// colon, a space or a quote would change what it connects to.
	for (const wchar_t Character : In.Host) {
		if (Character <= 0x20 || Character == 0x7F || Character == L'"' || Character == L'\'' ||
			Character == L':') {
			return L"The server address is not a valid host name.";
		}
	}
	unsigned Port = 0;
	if (!ParsePort(In.Port, Port)) {
		return L"The server port must be a number from 1 to 65535.";
	}
	Emulator Kind = Emulator::Ace;
	if (_wcsicmp(In.Emulator.c_str(), L"ACE") == 0) {
		Kind = Emulator::Ace;
	} else if (_wcsicmp(In.Emulator.c_str(), L"GDLE") == 0) {
		Kind = Emulator::Gdle;
	} else {
		return L"The server type must be ACE or GDLE.";
	}
	if (In.Account.empty()) {
		return L"Enter an account name.";
	}
	if (HasControlCharacter(In.Account)) {
		return L"The account name has a character the client cannot use.";
	}
	// GDLE takes -a <account>:<password>; a colon in the name would move the split.
	if (Kind == Emulator::Gdle && In.Account.find(L':') != std::wstring::npos) {
		return L"A GDLE account name cannot contain a colon.";
	}
	if (In.Password.empty()) {
		return L"Enter the account's password.";
	}
	// Anything else in a password survives the quoting; a NUL would end the command line.
	if (In.Password.find(L'\0') != std::wstring::npos) {
		return L"The password has a character the client cannot use.";
	}
	Out.Host = In.Host;
	Out.Port = Port;
	Out.Kind = Kind;
	Out.Account = In.Account;
	Out.Password = In.Password;
	Out.bDecal = In.Decal == L"1";
	return std::wstring();
}

// <host>:<port>, the endpoint an ACE launcher passes as -h and the presentation scope is keyed on.
inline std::wstring Endpoint(const Login& Accepted) {
	return Accepted.Host + L":" + std::to_wstring(Accepted.Port);
}

// The client's login arguments (ADR 0054), each quoted so CommandLineToArgvW returns it byte for
// byte: ACE `-a <account> -v <password> -h <host>:<port>`, GDLE
// `-h <host> -p <port> -a <account>:<password>`. The caller adds `-rodat on` (ForceRodatOn).
// Carries the password: never log it.
inline std::wstring ClientArguments(const Login& Accepted) {
	std::wstring Out;
	const auto Add = [&Out](const std::wstring& Argument) {
		if (!Out.empty()) {
			Out += L' ';
		}
		rodat_detail::AppendQuotedArg(Out, Argument);
	};
	if (Accepted.Kind == Emulator::Ace) {
		Add(L"-a");
		Add(Accepted.Account);
		Add(L"-v");
		Add(Accepted.Password);
		Add(L"-h");
		Add(Endpoint(Accepted));
	} else {
		Add(L"-h");
		Add(Accepted.Host);
		Add(L"-p");
		Add(std::to_wstring(Accepted.Port));
		Add(L"-a");
		Add(Accepted.Account + L":" + Accepted.Password);
	}
	return Out;
}

}  // namespace lobby_login
