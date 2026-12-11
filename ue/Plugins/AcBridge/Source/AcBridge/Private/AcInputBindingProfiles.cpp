#include "AcInputBindingProfiles.h"

#include "Misc/Char.h"

#define LOCTEXT_NAMESPACE "MattekarBindingProfiles"

FAcInputBindingProfiles::FAcInputBindingProfiles()
{
	Profiles.AddDefaulted(2);
	Profiles[0].Name = TEXT("Modern");
	Profiles[1].Name = TEXT("Classic");
}

FAcInputBindingProfiles::FAcInputBindingProfiles(EAcInputPreset InitialPreset)
	: FAcInputBindingProfiles()
{
	Profiles[0].Bindings.ResetToPreset(EAcInputPreset::Modern);
	Profiles[1].Bindings.ResetToPreset(EAcInputPreset::Classic);
	SelectPreset(InitialPreset);
}

FText FAcInputBindingProfiles::GetDisplayName(int32 Index) const
{
	if (Index == 0)
	{
		return LOCTEXT("Modern", "Modern");
	}
	if (Index == 1)
	{
		return LOCTEXT("Classic", "Classic");
	}
	const FString& Name = Profiles[Index].Name;
	return Name.Equals(TEXT("Saved bindings"), ESearchCase::CaseSensitive)
		? LOCTEXT("SavedBindings", "Saved bindings") : FText::FromString(Name);
}

bool FAcInputBindingProfiles::Select(int32 Index)
{
	if (!Profiles.IsValidIndex(Index) || Index == ActiveIndex)
	{
		return false;
	}
	ActiveIndex = Index;
	return true;
}

bool FAcInputBindingProfiles::SelectPreset(EAcInputPreset Preset)
{
	return Select(Preset == EAcInputPreset::Classic ? 1 : 0);
}

bool FAcInputBindingProfiles::IsUsableName(const FString& Name)
{
	if (Name.IsEmpty() || Name.Len() > MaximumNameLength || Name != Name.TrimStartAndEnd())
	{
		return false;
	}
	for (const TCHAR Character : Name)
	{
		if (FChar::IsControl(Character) || FChar::IsLinebreak(Character))
		{
			return false;
		}
	}
	return true;
}

bool FAcInputBindingProfiles::HasName(const FString& Name) const
{
	return Profiles.ContainsByPredicate([&Name](const FProfile& Profile)
	{
		return Profile.Name.Equals(Name, ESearchCase::IgnoreCase);
	});
}

bool FAcInputBindingProfiles::SaveAs(FString Name, const FAcInputBindingProfiles& Committed, FText& OutError)
{
	Name.TrimStartAndEndInline();
	if (!IsUsableName(Name))
	{
		OutError = FText::Format(LOCTEXT("InvalidName", "Enter a profile name of 1 to {0} characters on one line."),
			FText::AsNumber(MaximumNameLength));
		return false;
	}
	if (HasName(Name))
	{
		OutError = LOCTEXT("DuplicateName", "That profile name is already in use.");
		return false;
	}
	if (Profiles.Num() >= MaximumProfiles)
	{
		OutError = FText::Format(LOCTEXT("ProfileLimit", "You can save up to {0} keybind profiles."),
			FText::AsNumber(MaximumProfiles));
		return false;
	}

	FProfile Copy{MoveTemp(Name), GetActive()};
	if (Committed.Profiles.IsValidIndex(ActiveIndex))
	{
		EditActive() = Committed.Profiles[ActiveIndex].Bindings;
	}
	ActiveIndex = Profiles.Add(MoveTemp(Copy));
	OutError = FText::GetEmpty();
	return true;
}

bool FAcInputBindingProfiles::Equals(const FAcInputBindingProfiles& Other) const
{
	if (ActiveIndex != Other.ActiveIndex || Profiles.Num() != Other.Profiles.Num())
	{
		return false;
	}
	for (int32 Index = 0; Index < Profiles.Num(); ++Index)
	{
		const FProfile& Profile = Profiles[Index];
		const FProfile& OtherProfile = Other.Profiles[Index];
		if (!Profile.Name.Equals(OtherProfile.Name, ESearchCase::CaseSensitive) ||
			!Profile.Bindings.Equals(OtherProfile.Bindings))
		{
			return false;
		}
	}
	return true;
}

void FAcInputBindingProfiles::ValidateAndRepair()
{
	for (FProfile& Profile : Profiles)
	{
		Profile.Bindings.ValidateAndRepair();
	}
}

#undef LOCTEXT_NAMESPACE
