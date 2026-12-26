#include "AcLobbyNativeStatus.h"

#include "AcNativeSessionTypes.h"

FText AcLobbyNativeStatus::DescribeError(EAcNativeSessionError Error, bool bNeedsGdleSetting)
{
	switch (Error)
	{
	case EAcNativeSessionError::Socket:
		return NSLOCTEXT("MattekarLobby", "NativeSocket", "Mattekar couldn't open a connection to that server. Check its address.");
	case EAcNativeSessionError::Authentication:
		return NSLOCTEXT("MattekarLobby", "NativeAuth", "The server didn't accept the login. Check your account name and password.");
	case EAcNativeSessionError::NoServerResponse:
		if (bNeedsGdleSetting)
		{
			return NSLOCTEXT("MattekarLobby", "NativeNeedsGdle",
				"The server did not respond. Set its Server Software to GDLE and try again.");
		}
		return NSLOCTEXT("MattekarLobby", "NativeNoServerResponse", "The server did not respond. Try again.");
	case EAcNativeSessionError::ServerFull:
		return NSLOCTEXT("MattekarLobby", "NativeServerFull", "The server is full. Try again later.");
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

FText AcLobbyNativeStatus::DescribeServerEnd(const FString& ServerText, const FString& CustomDatFolderName)
{
	// The server's own boot reason when the character's location is missing from the client's DATs.
	if (!ServerText.Contains(TEXT("not present in your data files"), ESearchCase::IgnoreCase))
	{
		return FText::FromString(ServerText);
	}
	if (CustomDatFolderName.IsEmpty())
	{
		return FText::Format(NSLOCTEXT("MattekarLobby", "NativeRetailDatMismatch",
			"This server's game data doesn't match your Asheron's Call data files. If it runs its own data files, "
			"download them and choose their folder in this server's settings. The server said: {0}"),
			FText::FromString(ServerText));
	}
	return FText::Format(NSLOCTEXT("MattekarLobby", "NativeCustomDatMismatch",
		"This server's game data doesn't match the data files in \"{0}\"; the server has probably updated them. "
		"Download the server's current data files, then choose their folder in this server's settings. "
		"The server said: {1}"), FText::FromString(CustomDatFolderName), FText::FromString(ServerText));
}
