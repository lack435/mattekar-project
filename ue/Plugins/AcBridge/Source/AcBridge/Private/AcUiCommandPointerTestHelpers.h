#pragma once

// Helpers AcUiCommandPointerTests.cpp and AcUiCommandPointerLayoutTests.cpp share.

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "HAL/IConsoleManager.h"
#include "Math/Vector2D.h"

namespace AcUiPointerTests
{
	inline TArray<FString> UiPointerConsoleTokens(const TCHAR* Line)
	{
		TArray<FString> Tokens;
		FString(Line).ParseIntoArrayWS(Tokens);
		return Tokens;
	}

	/** Force ac.HudLayoutUnlocked for one test and put the player's value back. */
	struct FUiPointerTestLayoutLock
	{
		IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.HudLayoutUnlocked"));
		int32 Prior = Variable != nullptr ? Variable->GetInt() : -1;
		EConsoleVariableFlags SetBy = Variable != nullptr
			? static_cast<EConsoleVariableFlags>(Variable->GetFlags() & ECVF_SetByMask) : ECVF_SetByCode;

		explicit FUiPointerTestLayoutLock(int32 Value) { Set(Value); }
		~FUiPointerTestLayoutLock() { Set(Prior); }

		void Set(int32 Value) const
		{
			if (Variable != nullptr)
			{
				Variable->Set(Value, SetBy);
			}
		}
	};

	inline FVector2D ReadUiPointerTestPair(const TSharedPtr<FJsonObject>& Json, const TCHAR* Field)
	{
		const TArray<TSharedPtr<FJsonValue>>* Pair = nullptr;
		if (!Json.IsValid() || !Json->TryGetArrayField(Field, Pair) || Pair->Num() != 2)
		{
			return FVector2D(-1.0, -1.0);
		}
		return FVector2D((*Pair)[0]->AsNumber(), (*Pair)[1]->AsNumber());
	}
}
