#include "AcLobbyNativeStatus.h"

#include "AcNativeSessionTypes.h"

FText AcLobbyNativeStatus::DescribeError(EAcNativeSessionError Error)
{
	switch (Error)
	{
	case EAcNativeSessionError::Socket:
		return NSLOCTEXT("MattekarLobby", "NativeSocket", "Mattekar couldn't open a connection to that server. Check its address.");
	case EAcNativeSessionError::Authentication:
		return NSLOCTEXT("MattekarLobby", "NativeAuth", "The server didn't accept the login. Check your account name and password.");
	case EAcNativeSessionError::NoServerResponse:
		return NSLOCTEXT("MattekarLobby", "NativeNoServerResponse", "The server did not respond. Try again.");
	case EAcNativeSessionError::LoginTimeout:
		return NSLOCTEXT("MattekarLobby", "NativeLoginTimeout", "The server didn't finish logging in. Try again.");
	case EAcNativeSessionError::DatNegotiation:
		return NSLOCTEXT("MattekarLobby", "NativeDatNegotiation", "The server refused the installed game data.");
	case EAcNativeSessionError::Character:
		return NSLOCTEXT("MattekarLobby", "NativeCharacter", "The server refused the character login.");
	case EAcNativeSessionError::EnterTimeout:
		return NSLOCTEXT("MattekarLobby", "NativeEnterTimeout", "The server didn't finish entering the world.");
	case EAcNativeSessionError::LogoffTimeout:
		return NSLOCTEXT("MattekarLobby", "NativeLogoffTimeout", "The server didn't confirm character logoff. Wait before trying to log in again.");
	default:
		return NSLOCTEXT("MattekarLobby", "NativeConnectionLost", "The connection to the server ended.");
	}
}
