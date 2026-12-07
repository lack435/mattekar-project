#pragma once

#include "HAL/Platform.h"

enum class EAcNativeGameplayResult : uint8;
class FOutputDevice;
class FString;
class UAcLobbyDomain;
class UWorld;

/** The lobby domain of this world, else of the running PIE or game world (console commands run in either). */
UAcLobbyDomain* AcFindLobbyDomain(UWorld* World);

#if !UE_BUILD_SHIPPING
/** Logs a native console command's result and writes it to the caller's output device too, so a scripted caller
 *  reads it from its own console call; a result that was not accepted is an error there. */
void AcReportNativeResult(FOutputDevice& Output, bool bAccepted, const FString& Text);

/** "queued", "busy", "unsupported", ... for a native gameplay request's result. */
const TCHAR* AcDescribeNativeResult(EAcNativeGameplayResult Result);
#endif
