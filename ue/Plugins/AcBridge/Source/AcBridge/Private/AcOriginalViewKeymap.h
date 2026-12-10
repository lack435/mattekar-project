#pragma once

#include "AcInputActionCatalog.h"
#include "Containers/StaticArray.h"
#include "Templates/Function.h"

/** The user's Original View keys. Remastered owns its own two-slot binding set. */
class FAcOriginalViewKeymap
{
public:
	static constexpr int32 SlotCount = 3;

	enum class EAssignment : uint8
	{
		Invalid,
		Conflict,
		Applied,
	};

	FAcOriginalViewKeymap();

	static bool IsEditable(FName Action, int32 Slot);
	const FAcInputChord* Find(FName Action, int32 Slot) const;
	EAssignment TryAssign(FName Action, int32 Slot, const FAcInputChord& Chord,
		bool bReplaceConflicts, FName& OutConflictAction);
	void ApplyMouseTurningPreset();
	bool HasWheelZoomBinding(bool bZoomIn) const;
	bool Equals(const FAcOriginalViewKeymap& Other) const;

	void ApplyKeyboard(FAcInputBindingSet& OutProjection) const;
	void ForEachThirdChord(TFunctionRef<void(FName, const FAcInputChord&)> Visit) const;
	void Load();
	bool Save(FString& OutError) const;

private:
	friend struct FAcOriginalViewKeymapTestAccess;

	void ApplySavedOverrides(const FString& Serialized);
	FString SerializeOverrides() const;

	using FSlots = TStaticArray<FAcInputChord, SlotCount>;
	TMap<FName, FSlots> Keys;
};
