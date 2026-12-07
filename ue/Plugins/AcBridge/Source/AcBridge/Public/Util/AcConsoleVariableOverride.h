#pragma once

#include "Containers/UnrealString.h"
#include "HAL/IConsoleManager.h"

/**
 * Sets one console variable for a while and later puts it back exactly as it was: its value AND who set
 * it (the set-by priority), so a temporary override never leaves a variable looking console-set.
 * Used by the ac_object_shot A/B, the cinematic clean feed and ac.FrameRecord (the editor module).
 * Not copyable: one owner restores.
 */
class ACBRIDGE_API FAcConsoleVariableOverride final
{
public:
	FAcConsoleVariableOverride() = default;
	FAcConsoleVariableOverride(const FAcConsoleVariableOverride&) = delete;
	FAcConsoleVariableOverride& operator=(const FAcConsoleVariableOverride&) = delete;

	/**
	 * Find Name and set it to Value, at the original's priority or console when that is lower. False (and
	 * nothing changes) when there is no such variable. Applying again while active only changes the value:
	 * the first original is the one Restore puts back. Applying a different name restores the first one.
	 */
	bool Apply(const TCHAR* Name, const FString& Value);
	/** Set a new value on the overridden variable (no-op when inactive). */
	void Set(const FString& Value) const;
	/**
	 * Put the variable back as it was, value and set-by priority, dropping the override's history entry when it
	 * raised the priority (so a later Unset falls back to the original, not to the override). Idempotent.
	 */
	void Restore();
	bool IsActive() const { return Variable != nullptr; }

private:
	IConsoleVariable* Variable = nullptr;
	FString OriginalValue;
	/** Who set the variable before the override, restored with its value. */
	uint32 OriginalSetBy = 0;
	/** The priority the override sets at: the original's, or console when that is lower. */
	EConsoleVariableFlags SetBy = ECVF_SetByConsole;
};
