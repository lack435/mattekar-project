#pragma once

#include "HAL/Platform.h"

class UAcLobbyDomain;
struct FAcNativeServerDialogSnapshot;

/**
 * The native session's server dialogs (confirmation prompts the server raises), read and answered through the lobby
 * while a native character is in world. Outside that gate each call is false; AnswerServerDialog also needs the
 * session still in the world entry that Epoch named.
 */
namespace AcLobbyNativeServerDialog
{
	bool CopyServerDialogs(const UAcLobbyDomain& Lobby, uint32& InOutRevision, FAcNativeServerDialogSnapshot& Out);
	bool AnswerServerDialog(UAcLobbyDomain& Lobby, uint32 Epoch, uint32 Serial, bool bAccepted);
}
