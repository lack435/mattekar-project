#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "UObject/NameTypes.h"

struct FAcInputActionDefinition;
struct FAcInputChord;
namespace AcUiModDeclarations
{
	struct FDeclaration;
}

/** The hotkeys installed UI mods declare, as input actions the player sees and sets in Settings (#10577). */
namespace AcUiModActions
{
	/** `mod.<mod>.<hotkey>`; NAME_None when either is not ASCII letters, digits, '_' (or '-' in a mod's name). */
	FName MakeActionId(const FString& ModName, const FString& HotkeyId);

	/** A key as a mod writes it ("B", "Ctrl+Shift+F5"): false for one no hotkey may suggest (a pad button, an axis). */
	bool ParseChord(const FString& Text, FAcInputChord& OutChord);

	/** Declarations' hotkeys, a mod that needs a newer UI model, a malformed one and a repeated Id left out. */
	TArray<FAcInputActionDefinition> Build(const TArray<AcUiModDeclarations::FDeclaration>& Declarations, int32 UiModelVersion);

	/** Put the installed mods' hotkeys in the catalog: module startup, before any binding is read. */
	void RegisterInstalled();
}
