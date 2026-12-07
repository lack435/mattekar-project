#pragma once

// The player-facing words of a character advancement's result (ADR 0046 section 9), shared by the
// operation controller and the character sheet's text-check test.

#include "Containers/UnrealString.h"

/**
 * What the footer says when the game refused or could not finish a raise or a training
 * (ErrorCode an AC_CHARACTER_ERROR_*, Operation the AC_CHARACTER_OPERATION_* it answered).
 */
FString AcCharacterOperationErrorText(uint32 ErrorCode, uint32 Operation);
