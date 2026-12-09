#pragma once

#include "Containers/UnrealString.h"

/** The player's DAT directory: the checkout's dat folder in the editor, the installed one otherwise. */
FString FindOriginalViewDatDirectory(const FString& ProjectDirectory);
