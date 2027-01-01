#pragma once

#include "AcDomain.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Templates/Function.h"
#include "UObject/ObjectPtr.h"
#include "UObject/WeakObjectPtr.h"
#include "AcUiModHotkeys.generated.h"

class UAcBridgeInput;
class UAcBridgeSubsystem;

/** One of a mod's hotkeys, as the player has it now. */
USTRUCT(BlueprintType)
struct FAcUiModHotkeyInfo
{
	GENERATED_BODY()

	/** The Id the mod's ini declares. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Hotkeys")
	FString Hotkey;

	/** Its row's words in Settings > Controls. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Hotkeys")
	FString DisplayName;

	/** Its key ("Ctrl+B"); empty while it has none. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Hotkeys")
	FString KeyText;
};

DECLARE_DYNAMIC_DELEGATE_TwoParams(FAcUiModHotkeyDelegate, FString, Hotkey, bool, bPressed);

/**
 * #10577, UiModelVersion 23: a mod's hotkeys (UAcUiModel::GetModHotkeys). Published like UAcUiModel: additive only.
 *
 * A mod declares its hotkeys in its ini, `[UiMod] +Hotkeys=(Id="Toggle",Name="Start or Stop",Key="Ctrl+B")`, so each is a
 * row under Mods in Settings > Controls, where the player sees and changes it. The key is only a suggestion: a key
 * something else has stays with it, and the hotkey starts with none. Hotkeys work in the world as the game's own do, not
 * while the player types, and never in Original View, which keeps retail's keys.
 */
UCLASS(BlueprintType)
class ACBRIDGE_API UAcUiModHotkeys final : public UAcDomain
{
	GENERATED_BODY()

public:
	//~ UAcDomain
	void Initialize(UAcBridgeSubsystem& Owner) override;
	void Deinitialize() override;
	void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	void OnBridgeLost() override;

	/**
	 * Call Handler for one of the hotkeys Owner's mod declares: with Pressed when its key goes down, and without once it is
	 * up, or the game takes it back (a window, the character leaving). Binding again replaces the handler. False when the
	 * mod declares no such hotkey. It ends with Owner: a panel removed, a mod's logic stopped.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|UI|Hotkeys", meta = (DefaultToSelf = "Owner"))
	bool BindHotkey(UObject* Owner, const FString& Hotkey, const FAcUiModHotkeyDelegate& Handler);

	/** Stop calling Owner for Hotkey; false when it was not bound. */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|UI|Hotkeys", meta = (DefaultToSelf = "Owner"))
	bool UnbindHotkey(UObject* Owner, const FString& Hotkey);

	/** The key a hotkey of Owner's mod has now ("Ctrl+B"); empty while it has none. */
	UFUNCTION(BlueprintPure, Category = "Mattekar|UI|Hotkeys", meta = (DefaultToSelf = "Owner"))
	FString GetHotkeyText(UObject* Owner, const FString& Hotkey) const;

	// Callable, not pure: Blueprint evaluates a pure node again for every step of a loop over its list.

	/** Every hotkey Owner's mod declares, in its ini's order. */
	UFUNCTION(BlueprintCallable, BlueprintPure = false, Category = "Mattekar|UI|Hotkeys", meta = (DefaultToSelf = "Owner"))
	TArray<FAcUiModHotkeyInfo> GetHotkeys(UObject* Owner) const;

	// --- Internal C++ seam (not part of the mod contract) ---

	/** Drop everything Owner bound, without calling it. */
	void UnbindObject(const UObject* Owner);

private:
	/** Automation tests give it an input source and a mod's name (Private/AcUiModelTestAccess.h). */
	friend struct FAcUiModelTestAccess;

	struct FBinding
	{
		TWeakObjectPtr<UObject> Owner;
		FName ActionId;
		FString Hotkey;
		FAcUiModHotkeyDelegate Handler;
		bool bHeld = false;
		/** Tells this binding from a later one of the same owner and hotkey. */
		uint32 Serial = 0;
	};

	/** Owner's hotkey as an action the catalog has, else NAME_None. */
	FName FindAction(const UObject* Owner, const FString& Hotkey) const;
	FString FindModName(const UObject* Owner) const;
	const UAcBridgeInput* GetInput() const;
	/** Call each binding whose key went down or up; with bInWorld false, let go of the held ones. */
	void Dispatch(UAcBridgeInput* Input, bool bInWorld);

	UPROPERTY(Transient) TObjectPtr<UAcBridgeSubsystem> Subsystem = nullptr;
	TArray<FBinding> Bindings;
	uint32 LastSerial = 0;

	FString ModNameForTesting;
	UPROPERTY(Transient) TObjectPtr<UAcBridgeInput> InputForTesting = nullptr;
};
