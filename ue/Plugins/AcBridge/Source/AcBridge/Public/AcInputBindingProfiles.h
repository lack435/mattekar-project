#pragma once

#include "AcInputActionCatalog.h"

/** The account's complete binding draft or committed snapshot. The first two profiles are always Modern and Classic. */
class ACBRIDGE_API FAcInputBindingProfiles
{
public:
	FAcInputBindingProfiles();
	explicit FAcInputBindingProfiles(EAcInputPreset InitialPreset);

	int32 Num() const { return Profiles.Num(); }
	int32 GetActiveIndex() const { return ActiveIndex; }
	FText GetDisplayName(int32 Index) const;
	const FAcInputBindingSet& GetActive() const { return Profiles[ActiveIndex].Bindings; }
	FAcInputBindingSet& EditActive() { return Profiles[ActiveIndex].Bindings; }

	bool Select(int32 Index);
	bool SelectPreset(EAcInputPreset Preset);
	bool SaveAs(FString Name, const FAcInputBindingProfiles& Committed, FText& OutError);
	bool Equals(const FAcInputBindingProfiles& Other) const;
	void ValidateAndRepair();

private:
	friend class FAcInputBindingStore;

	static constexpr int32 MaximumProfiles = 32;
	static constexpr int32 MaximumNameLength = 32;

	struct FProfile
	{
		FString Name;
		FAcInputBindingSet Bindings;
	};

	static bool IsUsableName(const FString& Name);
	bool HasName(const FString& Name) const;

	TArray<FProfile> Profiles;
	int32 ActiveIndex = 0;
};
