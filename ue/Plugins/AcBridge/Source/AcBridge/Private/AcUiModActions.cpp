#include "AcUiModActions.h"

#include "AcBridgeLog.h"
#include "AcInputActionCatalog.h"
#include "AcUiModDeclarations.h"
#include "AcUiModel.h"

static constexpr int32 MaxHotkeyIdLength = 32;
static constexpr int32 MaxHotkeyNameLength = 48;

static bool IsPlainName(const FString& Name, bool bAllowDash)
{
	for (const TCHAR Character : Name)
	{
		if (Character >= 0x80 || !(FChar::IsAlnum(Character) || Character == TEXT('_') || (bAllowDash && Character == TEXT('-'))))
		{
			return false;
		}
	}
	return !Name.IsEmpty();
}

/** One line of words for a Settings row. */
static FString MakeRowLabel(const FString& Raw)
{
	FString Label;
	for (const TCHAR Character : Raw)
	{
		Label.AppendChar(FChar::IsControl(Character) ? TEXT(' ') : Character);
	}
	Label.TrimStartAndEndInline();
	return Label.Left(MaxHotkeyNameLength).TrimEnd();
}

FName AcUiModActions::MakeActionId(const FString& ModName, const FString& HotkeyId)
{
	if (!IsPlainName(ModName, true) || !IsPlainName(HotkeyId, false) || HotkeyId.Len() > MaxHotkeyIdLength)
	{
		return NAME_None;
	}
	return FName(*FString::Printf(TEXT("%s%s.%s"), AcInputActionCatalog::ModActionPrefix, *ModName, *HotkeyId));
}

bool AcUiModActions::ParseChord(const FString& Text, FAcInputChord& OutChord)
{
	OutChord = {};
	TArray<FString> Parts;
	Text.ParseIntoArray(Parts, TEXT("+"));
	for (int32 Index = 0; Index < Parts.Num(); ++Index)
	{
		const FString Part = Parts[Index].TrimStartAndEnd();
		if (Index == Parts.Num() - 1)
		{
			OutChord.Key = FKey(FName(*Part));
		}
		else if (Part.Equals(TEXT("Ctrl"), ESearchCase::IgnoreCase))
		{
			OutChord.bControl = true;
		}
		else if (Part.Equals(TEXT("Shift"), ESearchCase::IgnoreCase))
		{
			OutChord.bShift = true;
		}
		else if (Part.Equals(TEXT("Alt"), ESearchCase::IgnoreCase))
		{
			OutChord.bAlt = true;
		}
		else
		{
			return false;
		}
	}
	return OutChord.IsValid() && OutChord.Key.IsDigital() && !OutChord.Key.IsGamepadKey() && !OutChord.Key.IsTouch() &&
		!AcInputActionCatalog::IsModifierKey(OutChord.Key);
}

TArray<FAcInputActionDefinition> AcUiModActions::Build(const TArray<AcUiModDeclarations::FDeclaration>& Declarations,
	int32 UiModelVersion)
{
	TArray<FAcInputActionDefinition> Actions;
	for (const AcUiModDeclarations::FDeclaration& Declaration : Declarations)
	{
		if (Declaration.Hotkeys.Num() > 0 && Declaration.MinUiModelVersion > UiModelVersion)
		{
			UE_LOG(LogAcUi, Warning, TEXT("UI mod %s needs UI model v%d (this build has v%d); its hotkeys are left out"),
				*Declaration.ModName, Declaration.MinUiModelVersion, UiModelVersion);
			continue;
		}
		for (const AcUiModDeclarations::FHotkey& Hotkey : Declaration.Hotkeys)
		{
			FAcInputActionDefinition Action;
			Action.Id = MakeActionId(Declaration.ModName, Hotkey.Id);
			const bool bRepeated = Actions.ContainsByPredicate(
				[&Action](const FAcInputActionDefinition& Existing) { return Existing.Id == Action.Id; });
			if (Action.Id.IsNone() || bRepeated)
			{
				UE_LOG(LogAcUi, Warning, TEXT("UI mod %s: hotkey Id \"%s\" is %s; the hotkey is left out"),
					*Declaration.ModName, *Hotkey.Id, bRepeated ? TEXT("used twice") : TEXT("not a plain name of up to 32 characters"));
				continue;
			}
			const FString Name = MakeRowLabel(Hotkey.Name);
			Action.DisplayName = FText::FromString(FString::Printf(TEXT("%s: %s"),
				*MakeRowLabel(Declaration.DisplayName), Name.IsEmpty() ? *Hotkey.Id : *Name));
			Action.Category = EAcInputCategory::Mods;
			Action.bModAction = true;
			FAcInputDefaultBinding Suggested;
			if (ParseChord(Hotkey.Key, Suggested.Chord))
			{
				Action.Defaults.Add(Suggested);
			}
			else if (!Hotkey.Key.IsEmpty())
			{
				UE_LOG(LogAcUi, Warning, TEXT("UI mod %s: hotkey %s suggests \"%s\", which is not a key; it starts with none"),
					*Declaration.ModName, *Hotkey.Id, *Hotkey.Key);
			}
			Actions.Add(MoveTemp(Action));
		}
	}
	return Actions;
}

void AcUiModActions::RegisterInstalled()
{
	AcInputActionCatalog::SetModActions(Build(AcUiModDeclarations::FindInstalled(), UAcUiModel::UiModelVersion));
}
