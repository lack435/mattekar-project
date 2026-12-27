#pragma once

#include "AcLobbyStatus.h"
#include "CoreTypes.h"
#include "Internationalization/Text.h"

enum class EAcNativeSessionError : uint8;

namespace AcLobbyNativeStatus
{
/** bNeedsGdleSetting: no answer from a server known to take a login only in GDLE's form, but not saved as GDLE. */
FAcLobbyStatusMessage DescribeError(EAcNativeSessionError Error, bool bNeedsGdleSetting = false);
/**
 * #8013, #9910: a server's boot text, explained when it says the player's DAT files lack where the server sends them
 * (the server's data files changed, say). CustomDatFolderName is non-empty when the login used a custom folder.
 * Any other boot text is shown whole under "The server ended the session".
 */
FAcLobbyStatusMessage DescribeServerEnd(const FString& ServerText, const FString& CustomDatFolderName);
/**
 * A classic GDL server's login with a later version's data files, or empty when they fit or cannot be read. The server
 * says nothing itself: it refuses most new characters, and the world, items and skills shown would be another version's.
 */
FAcLobbyStatusMessage DescribeClassicServerDats(const FString& DatDirectory, const FString& CustomDatFolderName);
/** Structured status when a server's DAT folder is unavailable or missing required files; empty when valid. */
FAcLobbyStatusMessage DescribeDatProblem(const FString& DatDirectory);
}
