#pragma once

#include "CoreMinimal.h"

/** Shared dense-number presentation for Mattekar UI surfaces. */
namespace AcUiNumberFormat
{
	ACBRIDGE_API FString Dense(int64 Value);
	ACBRIDGE_API FString Exact(int64 Value);
}
