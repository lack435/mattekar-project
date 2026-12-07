#pragma once

#include "Containers/UnrealString.h"

class UWorld;

/** Shared developer review control used by the viewport panel and editor MCP. */
ACBRIDGE_API FString AcControlCreatureReview(UWorld& World, const FString& Action,
	const FString& ObjectId, const FString& Property, double Value);
