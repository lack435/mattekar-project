#include "AcInventoryHelpers.h"
#include "AcTextStyle.h"
#include "MattekarCursorSubsystem.h"
#include "MattekarSettingsSubsystem.h"

#include "AcAudioDomain.h"
#include "AcBridgeLog.h"
#include "AcBridgeReaderTypes.h"
#include "AcBridgeSubsystem.h"
#include "AcShellGamepad.h"
#include "AcCursorLeasedDragOperation.h"
#include "AcHudVisibility.h"
#include "AcInventoryDomain.h"
#include "AcInventoryRetailLayout.h"
#include "AcInventoryWidgetParts.h"
#include "AcLegacyViewDomain.h"
#include "AcOriginalViewUiAppearance.h"
#include "AcUiClassicArt.h"
#include "AcUiPresentation.h"
#include "AcUiTheme.h"
#include "Kit/AcUiKitMetrics.h"
#include "Blueprint/DragDropOperation.h"
#include "Blueprint/WidgetTree.h"
#include "Blueprint/WidgetBlueprintLibrary.h"
#include "Blueprint/WidgetLayoutLibrary.h"
#include "Components/Border.h"
#include "Components/Button.h"
#include "Components/ButtonSlot.h"
#include "Components/EditableTextBox.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/Image.h"
#include "Components/Overlay.h"
#include "Components/OverlaySlot.h"
#include "Components/ProgressBar.h"
#include "Components/ScrollBox.h"
#include "Components/ScrollBoxSlot.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Components/UniformGridPanel.h"
#include "Engine/GameInstance.h"
#include "Components/UniformGridSlot.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Components/WrapBox.h"
#include "Components/WrapBoxSlot.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Framework/Application/SlateApplication.h"
#include "InputCoreTypes.h"
#include "Styling/CoreStyle.h"
#include "Slate/SObjectWidget.h"
#include "Slate/UMGDragDropOp.h"
#include "Widgets/Input/SButton.h"
#include "ac_bridge_protocol.h"

namespace AcInventoryHelpers
{
	FAcUiInventoryItem MakeMainPackItem(const UAcUiInventoryModel& Model)
	{
		FAcUiInventoryItem MainPack;
		MainPack.Iid = static_cast<int64>(Model.GetPlayerIid());
		MainPack.Name = NSLOCTEXT("MattekarInventory", "MainPack", "Main Pack").ToString();
		MainPack.ItemType = 0x200;
		MainPack.BaseIconDid = 0x0600127E;
		MainPack.ItemCapacity = Model.GetItemCapacity();
		return MainPack;
	}

	void PlayPickupCue(UWorld* World)
	{
		UAcBridgeSubsystem* Bridge = World != nullptr ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
		if (UAcAudioDomain* Audio = Bridge != nullptr ? Bridge->GetDomain<UAcAudioDomain>() : nullptr)
		{
			Audio->PlayInterfaceSound(EAcInterfaceSoundCue::InventoryPickup);
		}
	}

	void LeaseDragCursor(UWorld* World, UAcCursorLeasedDragOperation& Operation, FName LeaseFamily)
	{
		UGameInstance* GameInstance = World != nullptr ? World->GetGameInstance() : nullptr;
		if (UMattekarCursorSubsystem* CursorSystem = GameInstance != nullptr
			? GameInstance->GetSubsystem<UMattekarCursorSubsystem>() : nullptr)
		{
			Operation.BeginCursorLease(*CursorSystem, LeaseFamily);
		}
	}

	FString InventoryOperationErrorText(int32 Error)
	{
		// Player words: what went wrong and what to do, never how the request travelled.
		switch (Error)
		{
		case AC_INVENTORY_ERROR_STALE_EPOCH:
		case AC_INVENTORY_ERROR_STALE_GENERATION:
		case AC_INVENTORY_ERROR_SNAPSHOT_INCOMPLETE:
		case AC_INVENTORY_ERROR_BRIDGE_RESET:
			return TEXT("your inventory changed first. Try again.");
		case AC_INVENTORY_ERROR_SOURCE_NOT_FOUND: return TEXT("that item isn't there any more.");
		case AC_INVENTORY_ERROR_DESTINATION_NOT_FOUND: return TEXT("that pack isn't there any more.");
		case AC_INVENTORY_ERROR_INVALID_QUANTITY: return TEXT("that's not a quantity you can move.");
		case AC_INVENTORY_ERROR_NATIVE_NOT_READY:
		case AC_INVENTORY_ERROR_RESULT_BACKPRESSURE:
			return TEXT("the game is busy. Try again.");
		case AC_INVENTORY_ERROR_NATIVE_REJECTED: return TEXT("the game wouldn't allow it.");
		case AC_INVENTORY_ERROR_NATIVE_EXCEPTION: return TEXT("the game couldn't do it. Try again.");
		case AC_INVENTORY_ERROR_HOOK_INCOMPATIBLE: return TEXT("that item can't go on this hook.");
		case AC_INVENTORY_ERROR_TIMEOUT:
		case AC_INVENTORY_ERROR_RESULT_OVERRUN:
			return TEXT("the game didn't say whether it worked.");
		case AC_INVENTORY_ERROR_CONFIRMATION_STALE: return TEXT("the question expired. Try again.");
		case AC_INVENTORY_ERROR_CONFIRMATION_CANCELLED: return TEXT("you declined.");
		case AC_INVENTORY_ERROR_CONFIRMATION_UNAVAILABLE: return TEXT("the game can't ask about that right now.");
		case AC_INVENTORY_ERROR_SERVER_REFUSED: return TEXT("the game said no.");
		// No error, a malformed request, an action the bridge lacks: Mattekar's mistake, not the player's.
		default: return TEXT("something went wrong. Try again.");
		}
	}

	bool IsInventoryWindowAction(int32 Action)
	{
		switch (Action)
		{
		case AC_INVENTORY_ACTION_EQUIP_EXACT:
		case AC_INVENTORY_ACTION_EQUIP_AUTOMATIC:
		case AC_INVENTORY_ACTION_STOW:
		case AC_INVENTORY_ACTION_MOVE_EXACT:
		case AC_INVENTORY_ACTION_MERGE:
		case AC_INVENTORY_ACTION_SPLIT:
		case AC_INVENTORY_ACTION_GIVE:
		case AC_INVENTORY_ACTION_DROP:
		case AC_INVENTORY_ACTION_EQUIP_SLOT:
			return true;
		default:
			return false;
		}
	}

	static FText FormatRefusal(int32 Action, const FString& Reason)
	{
		// What the player tried, in their words; nothing for an action that is not the window's.
		FText Tried;
		switch (Action)
		{
		case AC_INVENTORY_ACTION_USE:
		case AC_INVENTORY_ACTION_USE_SOURCE_ON_TARGET: Tried = NSLOCTEXT("MattekarInventory", "RefusedUse", "use that"); break;
		case AC_INVENTORY_ACTION_EQUIP_EXACT:
		case AC_INVENTORY_ACTION_EQUIP_AUTOMATIC:
		case AC_INVENTORY_ACTION_EQUIP_SLOT: Tried = NSLOCTEXT("MattekarInventory", "RefusedEquip", "equip that"); break;
		case AC_INVENTORY_ACTION_STOW: Tried = NSLOCTEXT("MattekarInventory", "RefusedStow", "stow that"); break;
		case AC_INVENTORY_ACTION_MOVE_EXACT: Tried = NSLOCTEXT("MattekarInventory", "RefusedMove", "move that"); break;
		case AC_INVENTORY_ACTION_MERGE: Tried = NSLOCTEXT("MattekarInventory", "RefusedMerge", "combine those stacks"); break;
		case AC_INVENTORY_ACTION_SPLIT: Tried = NSLOCTEXT("MattekarInventory", "RefusedSplit", "split that stack"); break;
		case AC_INVENTORY_ACTION_SPLIT_FROM_WORLD:
			Tried = NSLOCTEXT("MattekarInventory", "RefusedGroundSplit", "take part of that stack"); break;
		case AC_INVENTORY_ACTION_GIVE: Tried = NSLOCTEXT("MattekarInventory", "RefusedGive", "give that"); break;
		case AC_INVENTORY_ACTION_DROP: Tried = NSLOCTEXT("MattekarInventory", "RefusedDrop", "drop that"); break;
		default: return FText::GetEmpty();
		}
		return FText::Format(NSLOCTEXT("MattekarInventory", "ActionRefused", "Couldn't {0}: {1}"), Tried,
			FText::FromString(Reason));
	}

	FText InventoryRefusalText(int32 Action, int32 Error)
	{
		return FormatRefusal(Action, InventoryOperationErrorText(Error));
	}

	/** Why the server refused, where its code says so; else empty. */
	static FString ServerRefusalReason(int32 Action, int32 Code)
	{
		constexpr int32 TooBusy = 0x001D;
		constexpr int32 TooFar = 0x003D;
		constexpr int32 GiveNotAllowed = 0x03EF;
		constexpr int32 DoesNotWantIt = 0x046A;
		switch (Code)
		{
		case TooBusy: return TEXT("you're too busy. Try again.");
		// GDLE does not walk the player to whoever gets a gift, as ACE does.
		case TooFar: return TEXT("you're too far away.");
		// Someone not accepting gifts, or an NPC that has no use for this item.
		case GiveNotAllowed:
		case DoesNotWantIt: return Action == AC_INVENTORY_ACTION_GIVE ? TEXT("they won't take it.") : TEXT("");
		default: return FString();
		}
	}

	FString EquipBlockerName(const UAcUiInventoryModel& Model, int64 Iid)
	{
		// Armour, clothing and the cloak: the pieces retail's AutoWearIsLegal and the server's
		// overlap check refuse by naming what covers the same place.
		constexpr int64 ArmorAndClothing = 0x08007FFF;
		FAcUiInventoryItem Item;
		const int64 Covers = Model.FindItem(Iid, Item) ? Item.ValidWieldLocations & ArmorAndClothing : 0;
		if (Covers == 0)
		{
			return FString();
		}
		// Retail refuses a piece only when its coverage layers meet a worn piece's (CPlayerSystem::AutoWearIsLegal:
		// _priority against the worn set's clothingPriorityMask), so two pieces on one place in different layers both
		// go on (trousers over a doublet's abdomen, #2914). Where a piece's layers are not known (an older bridge),
		// any worn piece on its places is in the way.
		const bool bLayersKnown = (Item.MetadataFlags & AC_INVENTORY_META_CLOTHING_PRIORITY) != 0;
		for (const FAcUiInventoryItem& Worn : Model.GetEquippedItems())
		{
			if (Worn.Iid == Iid)
			{
				continue;
			}
			const bool bWornLayersKnown = (Worn.MetadataFlags & AC_INVENTORY_META_CLOTHING_PRIORITY) != 0;
			const bool bInTheWay = bLayersKnown && bWornLayersKnown
				? (Worn.ClothingPriority & Item.ClothingPriority) != 0
				: (Worn.CurrentWieldLocation & Covers) != 0;
			if (bInTheWay)
			{
				return Worn.Name;
			}
		}
		return FString();
	}

	bool IsGiftExamined(const FAcUiInventoryOperationResult& Result)
	{
		// ACE's TradeAiRefuseEmote. An NPC that doesn't want the item answers 0x046A instead.
		constexpr int32 ExaminedByRecipient = 0x04CD;
		return Result.Action == AC_INVENTORY_ACTION_GIVE && Result.Error == AC_INVENTORY_ERROR_SERVER_REFUSED &&
			Result.NativeError == ExaminedByRecipient;
	}

	FText InventoryResultRefusalText(const UAcUiInventoryModel& Model, const FAcUiInventoryOperationResult& Result,
		bool bTargetIsPlayer)
	{
		// #9757: ACE refuses a gift a player has no burden left for with no code and no line, and the client does not
		// know their burden. For someone not accepting gifts, or busy, the server says so, and the result has that code.
		if (Result.Action == AC_INVENTORY_ACTION_GIVE && Result.Error == AC_INVENTORY_ERROR_SERVER_REFUSED &&
			Result.NativeError == 0 && bTargetIsPlayer)
		{
			return NSLOCTEXT("MattekarInventory", "GiveRefusedUnsaid", "Couldn't give that. They may be carrying too much.");
		}
		// The server's heritage refusals (ACE CheckWieldRequirements), in retail's words (HandleFailureEvent).
		constexpr int32 HeritageRequiresSpecificArmor = 0x0585;
		constexpr int32 ArmorRequiresSpecificHeritage = 0x0586;
		const bool bEquip = Result.Action == AC_INVENTORY_ACTION_EQUIP_EXACT ||
			Result.Action == AC_INVENTORY_ACTION_EQUIP_AUTOMATIC || Result.Action == AC_INVENTORY_ACTION_EQUIP_SLOT;
		if (bEquip && Result.NativeError == HeritageRequiresSpecificArmor)
		{
			return NSLOCTEXT("MattekarInventory", "EquipHeritageRestricted",
				"You are restricted to clothes and armor created for your race.");
		}
		if (bEquip && Result.NativeError == ArmorRequiresSpecificHeritage)
		{
			return NSLOCTEXT("MattekarInventory", "EquipOtherHeritage", "That item was specifically created for another race.");
		}
		// The doll's drops: on a place (EQUIP_SLOT) or on the band's ground (EQUIP_AUTOMATIC, retail's AutoWear).
		const bool bDollEquip = Result.Action == AC_INVENTORY_ACTION_EQUIP_SLOT || Result.Action == AC_INVENTORY_ACTION_EQUIP_AUTOMATIC;
		const FString Blocker = bDollEquip && Result.Error == AC_INVENTORY_ERROR_NATIVE_REJECTED
			? EquipBlockerName(Model, Result.SourceIid) : FString();
		if (const FString Reason = Result.Error == AC_INVENTORY_ERROR_SERVER_REFUSED
			? ServerRefusalReason(Result.Action, Result.NativeError) : FString(); !Reason.IsEmpty())
		{
			return FormatRefusal(Result.Action, Reason);
		}
		return Blocker.IsEmpty() ? InventoryRefusalText(Result.Action, Result.Error)
			: FText::Format(NSLOCTEXT("MattekarInventory", "EquipBlocked", "Couldn't equip that: remove your {0} first."),
				FText::FromString(Blocker));
	}

	FText TargetedUseRefusalText(const FAcUiInventoryOperationResult& Result, const FString& SourceName,
		const FString& TargetName, bool bTargetIsPlayer, bool bIncompleteSalvageSource)
	{
		// The server's WeenieError codes a use-with-target ends in (ACE RecipeManager, Healer).
		constexpr int32 YoureTooBusy = 0x001D;
		constexpr int32 CraftingRequirements = 0x0437;
		constexpr int32 PeaceModeOnly = 0x043A;
		constexpr int32 AnswerPending = 0x048F;
		constexpr int32 NotTrainedInHealing = 0x04FC;
		constexpr int32 CantHealThat = 0x04FE;
		constexpr int32 AtFullHealth = 0x04FF;
		if (Result.Error == AC_INVENTORY_ERROR_NATIVE_REJECTED)
		{
			return bTargetIsPlayer && !SourceName.IsEmpty()
				? FText::Format(NSLOCTEXT("MattekarInventory", "UseOnSelfRefused", "You can't use the {0} on yourself."),
					FText::FromString(SourceName))
				: NSLOCTEXT("MattekarInventory", "UseOnRefused", "Those don't combine.");
		}
		if (Result.Error != AC_INVENTORY_ERROR_SERVER_REFUSED)
		{
			return InventoryRefusalText(Result.Action, Result.Error);
		}
		switch (Result.NativeError)
		{
		case AtFullHealth:
			if (bTargetIsPlayer)
			{
				return NSLOCTEXT("MattekarInventory", "SelfFullHealth", "You're already at full health.");
			}
			return TargetName.IsEmpty() ? NSLOCTEXT("MattekarInventory", "TargetFullHealthUnnamed", "They're already at full health.")
				: FText::Format(NSLOCTEXT("MattekarInventory", "TargetFullHealth", "{0} is already at full health."),
					FText::FromString(TargetName));
		case CraftingRequirements:
			return bIncompleteSalvageSource ? NSLOCTEXT("MattekarInventory", "SalvageNotFull", "That salvage isn't a full bag yet.")
				: NSLOCTEXT("MattekarInventory", "CraftRequirements", "That craft's requirements aren't met.");
		case YoureTooBusy: return NSLOCTEXT("MattekarInventory", "UseBusy", "You're busy. Try again in a moment.");
		case PeaceModeOnly: return NSLOCTEXT("MattekarInventory", "UseInCombat", "Leave combat first.");
		case NotTrainedInHealing: return NSLOCTEXT("MattekarInventory", "UseNotHealer", "You aren't trained in Healing.");
		case CantHealThat: return NSLOCTEXT("MattekarInventory", "UseCantHeal", "You can't heal that.");
		case AnswerPending: return NSLOCTEXT("MattekarInventory", "UseAnswerFirst", "Answer the open question first.");
		default: return NSLOCTEXT("MattekarInventory", "UseNoEffect", "That had no effect.");
		}
	}

	float StructureRatio(const FAcUiInventoryItem& Item)
	{
		if (Item.MaxStructure <= 0 || Item.Structure >= Item.MaxStructure)
		{
			return -1.0f;
		}
		return FMath::Clamp(static_cast<float>(FMath::Max(Item.Structure, 0)) / static_cast<float>(Item.MaxStructure),
			0.0f, 1.0f);
	}

	UTextBlock* MakeInventoryText(UWidgetTree* Tree, FName Name, const FText& Text,
		int32 Size, const FLinearColor& Color, AcTextStyle::EAcTextRole Role)
	{
		UTextBlock* Result = Tree->ConstructWidget<UTextBlock>(UTextBlock::StaticClass(), Name);
		Result->SetText(Text);
		AcTextStyle::RegisterText(Result, Role, AcTextStyle::EAcTextSurface::Hud, Size);
		Result->SetColorAndOpacity(FSlateColor(Color));
		Result->SetVisibility(ESlateVisibility::HitTestInvisible);
		return Result;
	}

	UWidget* MakeSettingsGlyph(UWidgetTree& Tree, const FString& NamePrefix)
	{
		USizeBox* IconBox = Tree.ConstructWidget<USizeBox>(USizeBox::StaticClass(), FName(NamePrefix + TEXT("SettingsGlyph")));
		IconBox->SetWidthOverride(18.0f);
		IconBox->SetHeightOverride(16.0f);
		IconBox->SetVisibility(ESlateVisibility::HitTestInvisible);
		UCanvasPanel* Marks = Tree.ConstructWidget<UCanvasPanel>(UCanvasPanel::StaticClass(), FName(NamePrefix + TEXT("SettingsMarks")));
		IconBox->AddChild(Marks);
		auto AddMark = [&](const TCHAR* Name, float X, float Y, float Width, float Height, AcTextStyle::EAcPaletteRole Role)
		{
			UBorder* Mark = Tree.ConstructWidget<UBorder>(UBorder::StaticClass(), FName(Name));
			AcTextStyle::RegisterBrushColor(Mark, Role, 1.0f);
			Mark->SetPadding(FMargin(0.0f));
			if (UCanvasPanelSlot* MarkSlot = Marks->AddChildToCanvas(Mark))
			{
				MarkSlot->SetPosition(FVector2D(X, Y));
				MarkSlot->SetSize(FVector2D(Width, Height));
			}
		};
		using AcTextStyle::EAcPaletteRole;
		AddMark(TEXT("SettingsTrack1"), 1.0f, 3.0f, 16.0f, 1.5f, EAcPaletteRole::TextMuted);
		AddMark(TEXT("SettingsTrack2"), 1.0f, 8.0f, 16.0f, 1.5f, EAcPaletteRole::TextMuted);
		AddMark(TEXT("SettingsTrack3"), 1.0f, 13.0f, 16.0f, 1.5f, EAcPaletteRole::TextMuted);
		AddMark(TEXT("SettingsKnob1"), 5.0f, 1.5f, 3.5f, 4.5f, EAcPaletteRole::Text);
		AddMark(TEXT("SettingsKnob2"), 11.0f, 6.5f, 3.5f, 4.5f, EAcPaletteRole::Text);
		AddMark(TEXT("SettingsKnob3"), 7.5f, 11.5f, 3.5f, 4.5f, EAcPaletteRole::Text);
		return IconBox;
	}

	FText LootSlotActionHint()
	{
		return AcShellGamepad::ForDevice(NSLOCTEXT("MattekarInventory", "SimpleTooltipTakeOrMenu",
			"Double-click to take it, drag it to a pack, or right-click for more."),
			NSLOCTEXT("MattekarInventory", "SimpleTooltipTakeOrMenuPad",
			"Press A to take it, hold A to move it, or press X for more."));
	}

	FString ItemTooltip(const FAcUiInventoryItem& Item, bool bReadOnly)
	{
		// Player words (ADR 0046 section 9): grouped numbers, no ids or raw values. An owned item
		// in the Inventory, and a loot slot's (#2325), has the rich tooltip instead.
		TArray<FString> Lines;
		Lines.Add(Item.Name.IsEmpty() ? TEXT("Unknown item") : Item.Name);
		if (Item.MaxStackSize > 1)
		{
			Lines.Add(FText::Format(NSLOCTEXT("MattekarInventory", "SimpleTooltipStack", "Stack of {0}"),
				FText::AsNumber(Item.StackSize)).ToString());
		}
		if ((Item.MetadataFlags & AC_INVENTORY_META_BURDEN_VALUE) != 0)
		{
			Lines.Add(FText::Format(NSLOCTEXT("MattekarInventory", "SimpleTooltipValue", "Value: {0}"),
				FText::AsNumber(Item.BaseValue)).ToString());
			Lines.Add(FText::Format(NSLOCTEXT("MattekarInventory", "SimpleTooltipBurden", "Burden: {0}"),
				FText::AsNumber(Item.BaseBurden)).ToString());
		}
		if (Item.bWielded)
		{
			Lines.Add(NSLOCTEXT("MattekarInventory", "SimpleTooltipEquipped", "Equipped").ToString());
		}
		if (!bReadOnly)
		{
			Lines.Add(AcShellGamepad::ForDevice(NSLOCTEXT("MattekarInventory", "SimpleTooltipActions", "Right-click for more."),
				NSLOCTEXT("MattekarInventory", "SimpleTooltipActionsPad", "Press X for more.")).ToString());
		}
		return FString::Join(Lines, TEXT("\n"));
	}

	const TArray<FDollSlot>& DollSlots()
	{
		// Retail's slots (gmPaperDollUI::SetUIItemIntoLocation): one weapon slot for melee, missile, held and
		// two-handed; the shirt slot shows what is worn at chest wear 0x2 and the pants slot what is worn at
		// upper-leg wear 0x40, nothing else (#2914: a doublet over the abdomen shows as the shirt alone).
		// Cells are where retail's paper doll layout (DAT 0x21000024) puts each place's 32 px art, less its
		// 8 px margin and the 36 cell's 2 px inset: the head at the top, the feet at the bottom, jewellery
		// down the sides (the character's left on the viewer's right). Ammunition and the three sigils move
		// at most 6 px onto the 36 grid so no two cells overlap. Each underlay is the place's ItemSlot_Empty
		// image in retail's item slot layout (DAT 0x21000037), read from the player's DATs.
#define AC_DOLL_SLOT(Name, Key, Text, Shows, Location, X, Y, Underlay, Sigil, Plated) \
		FDollSlot{TEXT(Name), NSLOCTEXT("MattekarInventory", Key, Text), Shows, Location, FIntPoint(X, Y), Underlay, Sigil, Plated}
		static const TArray<FDollSlot> Slots = {
			AC_DOLL_SLOT("Head", "DollHead", "Head", 0x00000001u, 0x00000001u, 76, 20, 0x06006D7Fu, 0u, true),
			AC_DOLL_SLOT("Neck", "DollNeck", "Neck", 0x00008000u, 0x00008000u, 0, 0, 0x06000F68u, 0u, false),
			AC_DOLL_SLOT("Shirt", "DollShirt", "Shirt", 0x00000002u, 0x00000002u, 184, 72, 0x060032C5u, 0u, true),
			AC_DOLL_SLOT("Chest", "DollChest", "Chest", 0x00000200u, 0x00000200u, 76, 56, 0x06006D7Bu, 0u, true),
			AC_DOLL_SLOT("Abdomen", "DollAbdomen", "Abdomen", 0x00000400u, 0x00000400u, 76, 92, 0x06006D79u, 0u, true),
			AC_DOLL_SLOT("UpperArms", "DollUpperArms", "Upper arms", 0x00000800u, 0x00000800u, 40, 56, 0x06006D87u, 0u, true),
			AC_DOLL_SLOT("LowerArms", "DollLowerArms", "Lower arms", 0x00001000u, 0x00001000u, 40, 92, 0x06006D81u, 0u, true),
			AC_DOLL_SLOT("Hands", "DollHands", "Hands", 0x00000020u, 0x00000020u, 40, 128, 0x06006D7Du, 0u, true),
			AC_DOLL_SLOT("Cloak", "DollCloak", "Cloak", 0x08000000u, 0x08000000u, 184, 36, 0x0600708Fu, 0u, false),
			AC_DOLL_SLOT("Pants", "DollPants", "Pants", 0x00000040u, 0x00000040u, 184, 108, 0x060032C4u, 0u, true),
			AC_DOLL_SLOT("UpperLegs", "DollUpperLegs", "Upper legs", 0x00002000u, 0x00002000u, 112, 92, 0x06006D89u, 0u, true),
			AC_DOLL_SLOT("LowerLegs", "DollLowerLegs", "Lower legs", 0x00004000u, 0x00004000u, 112, 128, 0x06006D83u, 0u, true),
			AC_DOLL_SLOT("Feet", "DollFeet", "Feet", 0x00000100u, 0x00000100u, 112, 164, 0x06006D85u, 0u, true),
			AC_DOLL_SLOT("Weapon", "DollWeapon", "Weapon", 0x03500000u, 0x03500000u, 148, 164, 0x06000F66u, 0u, false),
			AC_DOLL_SLOT("Shield", "DollShield", "Shield", 0x00200000u, 0x00200000u, 0, 164, 0x06000F6Cu, 0u, false),
			AC_DOLL_SLOT("Ammunition", "DollAmmunition", "Ammunition", 0x00800000u, 0x00800000u, 184, 164, 0x06000F5Eu, 0u, false),
			AC_DOLL_SLOT("LeftWrist", "DollLeftWrist", "Left wrist", 0x00010000u, 0x00010000u, 148, 72, 0x06000F5Du, 0u, false),
			AC_DOLL_SLOT("RightWrist", "DollRightWrist", "Right wrist", 0x00020000u, 0x00020000u, 0, 72, 0x06000F6Au, 0u, false),
			AC_DOLL_SLOT("LeftRing", "DollLeftRing", "Left ring", 0x00040000u, 0x00040000u, 148, 108, 0x06000F5Au, 0u, false),
			AC_DOLL_SLOT("RightRing", "DollRightRing", "Right ring", 0x00080000u, 0x00080000u, 0, 108, 0x06000F6Bu, 0u, false),
			AC_DOLL_SLOT("Trinket", "DollTrinket", "Trinket", 0x04000000u, 0x04000000u, 0, 36, 0x06006A6Cu, 0u, false),
			AC_DOLL_SLOT("BlueAetheria", "DollBlueAetheria", "Blue aetheria", 0x10000000u, 0x10000000u, 112, 0, 0x06006BEFu, 1u, false),
			AC_DOLL_SLOT("YellowAetheria", "DollYellowAetheria", "Yellow aetheria", 0x20000000u, 0x20000000u, 148, 0, 0x06006BF0u, 2u,
				false),
			AC_DOLL_SLOT("RedAetheria", "DollRedAetheria", "Red aetheria", 0x40000000u, 0x40000000u, 184, 0, 0x06006BF1u, 4u, false),
		};
#undef AC_DOLL_SLOT
		return Slots;
	}

	FIntPoint DollBandSize()
	{
		FIntPoint Size(0, 0);
		for (const FDollSlot& Place : DollSlots())
		{
			Size = Size.ComponentMax(Place.Cell + FIntPoint(AcInventoryWidgetParts::PackSlotSize, AcInventoryWidgetParts::PackSlotSize));
		}
		return Size;
	}

	int64 ParseDollTarget(const FString& Target)
	{
		if (!Target.StartsWith(TEXT("slot="), ESearchCase::IgnoreCase))
		{
			return 0;
		}
		// Decimal, or hexadecimal after an explicit 0x (never octal: slot=01000 is a thousand).
		const bool bHex = Target.Mid(5, 2).Equals(TEXT("0x"), ESearchCase::IgnoreCase);
		const FString Value = Target.Mid(bHex ? 7 : 5);
		for (const TCHAR Digit : Value)
		{
			// Digits only: no sign, space or second prefix.
			if (!(bHex ? FChar::IsHexDigit(Digit) : FChar::IsDigit(Digit)))
			{
				return 0;
			}
		}
		const TCHAR* Begin = *Value;
		TCHAR* End = nullptr;
		const uint64 Parsed = FCString::Strtoui64(Begin, &End, bHex ? 16 : 10);
		// The whole value, or nothing: "slot=0x200x" names no place.
		return End != Begin && End != nullptr && *End == TEXT('\0') && Parsed <= static_cast<uint64>(MAX_int64)
			? static_cast<int64>(Parsed) : 0;
	}

	FText EquipmentSlotLabel(int64 Locations)
	{
		for (const FDollSlot& Slot : DollSlots())
		{
			if ((static_cast<uint32>(Locations) & Slot.Shows) != 0u)
			{
				return Slot.Label;
			}
		}
		return FText::GetEmpty();
	}

	FText InspectLabel()
	{
		return NSLOCTEXT("MattekarInventory", "ItemInspect", "Inspect");
	}

	TArray<FText> DamageTypeNames(int64 DamageTypeMask)
	{
		// The appraisal's DamageType bits (retail DAMAGE_TYPE), in the order the game lists them.
		struct FDamageName { uint32 Bit; FText Name; };
		static const FDamageName Names[] = {
			{0x001u, NSLOCTEXT("MattekarInventory", "DamageSlashing", "slashing")},
			{0x002u, NSLOCTEXT("MattekarInventory", "DamagePiercing", "piercing")},
			{0x004u, NSLOCTEXT("MattekarInventory", "DamageBludgeoning", "bludgeoning")},
			{0x008u, NSLOCTEXT("MattekarInventory", "DamageCold", "cold")},
			{0x010u, NSLOCTEXT("MattekarInventory", "DamageFire", "fire")},
			{0x020u, NSLOCTEXT("MattekarInventory", "DamageAcid", "acid")},
			{0x040u, NSLOCTEXT("MattekarInventory", "DamageElectric", "electric")},
			{0x400u, NSLOCTEXT("MattekarInventory", "DamageNether", "nether")},
		};
		TArray<FText> Found;
		for (const FDamageName& Name : Names)
		{
			if ((static_cast<uint32>(DamageTypeMask) & Name.Bit) != 0u)
			{
				Found.Add(Name.Name);
			}
		}
		return Found;
	}

	FText DamageTypeLabel(int64 DamageTypeMask)
	{
		const TArray<FText> Found = DamageTypeNames(DamageTypeMask);
		if (Found.IsEmpty())
		{
			return FText::GetEmpty();
		}
		FText Joined = Found[0];
		for (int32 Index = 1; Index < Found.Num(); ++Index)
		{
			Joined = FText::Format(Index + 1 == Found.Num()
				? NSLOCTEXT("MattekarInventory", "DamageListLast", "{0} and {1}")
				: NSLOCTEXT("MattekarInventory", "DamageListNext", "{0}, {1}"), Joined, Found[Index]);
		}
		// Sentence case: the first word takes a capital.
		FString Text = Joined.ToString();
		Text[0] = FChar::ToUpper(Text[0]);
		return FText::FromString(Text);
	}

	static int32 LowestSetBitIndex(uint32 Value)
	{
		if (Value == 0u)
		{
			return 32;
		}
		int32 Index = 0;
		while ((Value & 1u) == 0u)
		{
			Value >>= 1u;
			++Index;
		}
		return Index;
	}

	uint32 DropVerdictArtDid(EAcUiItemSlotDrop Verdict, bool bShortcut)
	{
		switch (Verdict)
		{
		case EAcUiItemSlotDrop::Accept:
			return bShortcut ? 0x060011FAu : 0x060011F9u;
		case EAcUiItemSlotDrop::Into:
			return 0x060011F7u;
		case EAcUiItemSlotDrop::Reject:
			return 0x060011F8u;
		default:
			return 0u;
		}
	}

	void ApplyDropVerdictMark(UImage& Mark, EAcUiItemSlotDrop Verdict, UTexture2D* Art)
	{
		const bool bShown = Verdict == EAcUiItemSlotDrop::Accept || Verdict == EAcUiItemSlotDrop::Reject;
		if (!bShown)
		{
			Mark.SetVisibility(ESlateVisibility::Collapsed);
			return;
		}
		FSlateBrush Brush;
		if (Art)
		{
			Brush.SetResourceObject(Art);
			Brush.ImageSize = FVector2D(Art->GetSizeX(), Art->GetSizeY());
			Brush.DrawAs = ESlateBrushDrawType::Image;
		}
		else
		{
			// The kit's own verdict ring while retail's art is not there (no DATs, or still loading).
			const bool bHighContrast = AcUiPresentation::IsHighContrast();
			const FLinearColor Ring = AcUiTheme::Get().Get(Verdict == EAcUiItemSlotDrop::Reject
				? TEXT("color.negative") : TEXT("color.selectionEdge"), bHighContrast);
			Brush.DrawAs = ESlateBrushDrawType::RoundedBox;
			Brush.TintColor = FSlateColor(FLinearColor::Transparent);
			Brush.OutlineSettings = FSlateBrushOutlineSettings(FVector4(2.0f, 2.0f, 2.0f, 2.0f),
				FSlateColor(Ring), AcUiKitMetrics::SelectedEdgeWidth);
		}
		Mark.SetBrush(Brush);
		Mark.SetVisibility(ESlateVisibility::HitTestInvisible);
	}

	FDragPicture MakeDragPicture(UObject& Outer, TConstArrayView<FAcUiInventoryItem> Items, int32 Carried,
		TFunctionRef<UTexture2D*(int64 Did, bool bRequired)> Resolve, int32 IconSize)
	{
		FDragPicture Picture;
		const UWorld* World = Outer.GetWorld();
		if (AcHudVisibility::IsOriginalViewPresented(World))
		{
			const UAcBridgeSubsystem* Bridge = World->GetSubsystem<UAcBridgeSubsystem>();
			const UAcLegacyViewDomain* View = Bridge->GetDomain<UAcLegacyViewDomain>();
			const TSharedPtr<const IAcOriginalViewUiAppearance> Appearance = View->GetNativeUiPreviewAppearance();
			if (Appearance && !Items.IsEmpty())
			{
				Picture.RetailIcon = Appearance->CreateRetailDragIcon(AcInventoryRetail::MakeItemSlot(Items[0], 0));
			}
			return Picture;
		}
		// The art is drawn at the size of the tile it was picked up from (never under retail's 32 px); each
		// item behind the first sits 40% of that further up and to the left, so every one reads.
		const int32 ArtSize = FMath::Max(IconSize, 32);
		const int32 BehindStep = DragPictureStep(ArtSize);
		const int32 Shown = FMath::Clamp(Items.Num(), 1, 3);
		const float Behind = static_cast<float>(BehindStep * (Carried > 1 ? Shown - 1 : 0));
		// No padding: the front art's bottom-right is the picture's, which AttachDragPicture puts just down-right of the pointer.
		USizeBox* Root = NewObject<USizeBox>(&Outer);
		Root->SetWidthOverride(ArtSize + Behind);
		Root->SetHeightOverride(ArtSize + Behind);
		Picture.Root = Root;
		UCanvasPanel* Stack = NewObject<UCanvasPanel>(Root);
		Root->AddChild(Stack);
		// Back to front: the last item shown furthest up-left, the first in front at the stack's bottom-right.
		for (int32 Index = Shown - 1; Index >= 0; --Index)
		{
			if (!Items.IsValidIndex(Index))
			{
				continue;
			}
			UAcUiItemSlot* Art = NewObject<UAcUiItemSlot>(Stack);
			Art->SetTileSize(ArtSize);
			Art->SetArtInset(0);
			Art->SetArt(DragPictureArt(Items[Index], Resolve));
			if (Index == 0)
			{
				Picture.Front = Art;
				Art->SetCount(Items[Index].MaxStackSize > 1 ? Items[Index].StackSize : -1);
			}
			else
			{
				Picture.MultiOnly.Add(Art);
			}
			if (UCanvasPanelSlot* ArtSlot = Stack->AddChildToCanvas(Art))
			{
				const float At = Behind - static_cast<float>(BehindStep * Index);
				ArtSlot->SetPosition(FVector2D(At, At));
				ArtSlot->SetSize(FVector2D(ArtSize, ArtSize));
			}
		}
		if (Carried > 1)
		{
			UTextBlock* Badge = NewObject<UTextBlock>(Stack);
			Badge->SetText(FText::Format(NSLOCTEXT("MattekarInventory", "DragCarried", "x{0}"), FText::AsNumber(Carried)));
			AcTextStyle::RegisterText(Badge, AcTextStyle::EAcTextRole::Badge, AcTextStyle::EAcTextSurface::Hud, 11);
			Badge->SetColorAndOpacity(FSlateColor(AcTextStyle::Text()));
			Badge->SetShadowOffset(FVector2D(1.0f, 1.0f));
			Badge->SetShadowColorAndOpacity(FLinearColor::Black);
			if (UCanvasPanelSlot* BadgeSlot = Stack->AddChildToCanvas(Badge))
			{
				BadgeSlot->SetAutoSize(true);
				BadgeSlot->SetPosition(FVector2D::ZeroVector);
			}
			Picture.MultiOnly.Add(Badge);
		}
		Root->SetVisibility(ESlateVisibility::HitTestInvisible);
		// UMG draws the picture at the pointer less its whole size (BottomRight) plus its size times Offset, so
		// this fraction moves it down-right by the inset: the hotspot lands the inset into the front art.
		const float PictureSize = static_cast<float>(ArtSize) + Behind;
		const float Inset = static_cast<float>(DragPicturePointerInset(ArtSize));
		Picture.PointerOffset = FVector2D(Inset / PictureSize, Inset / PictureSize);
		return Picture;
	}

	void AttachDragPicture(UDragDropOperation& Operation, const FDragPicture& Picture)
	{
		// Retail centres its icon on the pointer; ours sits mostly up-left of it, the cursor's hotspot (the
		// arrow's tip) 75% across and down the front art (review S6), so most of the slot aimed at shows.
		Operation.DefaultDragVisual = Picture.Root;
		Operation.Pivot = EDragPivot::BottomRight;
		Operation.Offset = Picture.PointerOffset;
		if (UAcCursorLeasedDragOperation* Drag = Cast<UAcCursorLeasedDragOperation>(&Operation);
			Picture.RetailIcon && Drag)
		{
			Drag->SetRetailDragIcon(Picture.RetailIcon);
		}
	}

	uint32 ItemTypeBackdropDid(int64 ItemType)
	{
		switch (LowestSetBitIndex(static_cast<uint32>(ItemType)) + 1)
		{
		case 1: return 0x060011CBu; // melee weapon
		case 2: return 0x060011CFu; // armor
		case 3: return 0x060011F3u; // clothing
		case 4: return 0x060011D5u; // jewelry
		case 5: return 0x060011D1u; // creature
		case 6: return 0x060011CCu; // food
		case 7: return 0x060011F4u; // money
		case 9: return 0x060011D2u; // missile weapon
		case 10: return 0x060011CEu; // container
		case 11: return 0x060011D0u; // useless
		case 12: return 0x060011D3u; // gem
		case 13: return 0x060011CDu; // spell component
		case 21: return 0x06005E23u; // service
		default: return 0x060011D4u; // miscellaneous and retail fallback
		}
	}

	uint32 UiEffectDid(int64 UiEffects)
	{
		if (UiEffects == 0)
		{
			return 0u;
		}
		switch (LowestSetBitIndex(static_cast<uint32>(UiEffects)) + 1)
		{
		case 1: return 0x060011CAu; // magical
		case 2: return 0x060011C6u; // poisoned
		case 3: return 0x06001B05u; // boost health
		case 4: return 0x060011CAu; // boost mana
		case 5: return 0x06001B06u; // boost stamina
		case 6: return 0x06001B2Eu; // fire
		case 7: return 0x06001B2Du; // lightning
		case 8: return 0x06001B2Fu; // frost
		case 9: return 0x06001B2Cu; // acid
		case 10: return 0x060033C3u; // bludgeoning
		case 11: return 0x060033C2u; // slashing
		case 12: return 0x060033C4u; // piercing
		case 13: return 0u; // Nether has no retail mapper entry; its black fallback is inert
		default: return 0u;
		}
	}

	FAcUiItemArt ItemArt(const FAcUiInventoryItem& Item, TFunctionRef<UTexture2D*(int64 Did, bool bRequired)> Resolve,
		const UAcInventoryDomain* Loader)
	{
		const auto Layer = [&Resolve](int64 Did, bool bRequired) -> UTexture2D*
		{
			return Did > 0 && Did <= 0xFFFFFFFFll ? Resolve(Did, bRequired) : nullptr;
		};
		FAcUiItemArt Art;
		Art.Backdrop = Layer(ItemTypeBackdropDid(Item.ItemType), true);
		const int64 EffectDid = UiEffectDid(Item.UiEffects);
		Art.Effect = Layer(EffectDid, EffectDid != 0);
		Art.Underlay = Layer(Item.UnderlayIconDid, false);
		Art.Base = Layer(Item.BaseIconDid, true);
		// An overlay's white (a level digit's fill) is the effect art's, as retail fills it; the corpus keys it out. An
		// overlay that is the item's own icon (the Foci) is base art, whose white contour is the effect rim's. This
		// stands in for the rendition's overlay too: Restored icons are upscaled from the same keyed art (datpipe
		// RuntimeContentArchive.Restored.cs), so theirs is just as hollow, and no overlay has authored art.
		UTexture2D* FilledOverlay = Item.OverlayIconDid > 0 && Item.OverlayIconDid <= 0xFFFFFFFFll &&
			Item.OverlayIconDid != Item.BaseIconDid
			? AcUiClassicArt::FindItemOverlay(static_cast<uint32>(Item.OverlayIconDid), static_cast<uint32>(Item.UiEffects))
			: nullptr;
		Art.Overlay = FilledOverlay ? FilledOverlay : Layer(Item.OverlayIconDid, false);
		Art.bMissingBase = Art.Base == nullptr;
		Art.bLoadingBase = Art.bMissingBase && Loader && Item.BaseIconDid > 0 && Item.BaseIconDid <= 0xFFFFFFFFll &&
			Loader->IsItemIconLoading(static_cast<uint32>(Item.BaseIconDid));
		return Art;
	}

	FAcUiItemArt DragPictureArt(const FAcUiInventoryItem& Item, TFunctionRef<UTexture2D*(int64 Did, bool bRequired)> Resolve,
		const UAcInventoryDomain* Loader)
	{
		// No type backdrop, no effect.
		FAcUiItemArt Art = ItemArt(Item, Resolve, Loader);
		Art.Backdrop = nullptr;
		Art.Effect = nullptr;
		Art.EffectMaterial = nullptr;
		return Art;
	}

	FAcUiItemArt WorldObjectDragArt(const FAcUiInventoryItem& Object,
		TFunctionRef<UTexture2D*(int64 Did, bool bRequired)> Resolve, const UAcInventoryDomain* Loader)
	{
		if (Object.BaseIconDid > 0)
		{
			return DragPictureArt(Object, Resolve, Loader);
		}
		FAcUiItemArt Art;
		const uint32 TileDid = ItemTypeBackdropDid(Object.ItemType);
		Art.Backdrop = TileDid != 0u ? Resolve(TileDid, true) : nullptr;
		return Art;
	}

	void ApplyEffectRim(FAcUiItemArt& Art, UObject& Outer, TObjectPtr<UMaterialInstanceDynamic>& InOutRim)
	{
		if (Art.Effect == nullptr || Art.Base == nullptr)
		{
			return;
		}
		UMaterialInterface* Master = EffectRimMaterial();
		if (Master == nullptr)
		{
			return;
		}
		if (InOutRim == nullptr || InOutRim->Parent != Master)
		{
			InOutRim = UMaterialInstanceDynamic::Create(Master, &Outer);
		}
		InOutRim->SetTextureParameterValue(TEXT("BaseArt"), Art.Base);
		InOutRim->SetTextureParameterValue(TEXT("EffectColor"), Art.Effect);
		Art.EffectMaterial = InOutRim;
	}

	UMaterialInterface* EffectRimMaterial()
	{
		static TWeakObjectPtr<UMaterialInterface> RimMaster;
		static bool bRimMasterTried = false;
		if (!RimMaster.IsValid() && !bRimMasterTried)
		{
			bRimMasterTried = true;
			RimMaster = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Mattekar/UI/M_ItemEffectRim.M_ItemEffectRim"));
		}
		return RimMaster.Get();
	}
}

TArray<FAcUiInventoryItem> AcInventoryHelpers::CopyUiInventoryItems(
	const TArray<FAcInventoryNodeState>& Nodes)
{
	TArray<FAcUiInventoryItem> Items;
	Items.Reserve(Nodes.Num());
	for (const FAcInventoryNodeState& Node : Nodes)
	{
		FAcUiInventoryItem& Item = Items.AddDefaulted_GetRef();
		Item.Iid = static_cast<int64>(Node.Iid);
		Item.Wcid = static_cast<int64>(Node.Wcid);
		Item.ParentIid = static_cast<int64>(Node.ParentIid);
		Item.ParentKind = static_cast<int32>(Node.ParentKind);
		Item.bContainerSlot = Node.SlotKind == AC_INVENTORY_SLOT_CONTAINER;
		Item.Ordinal = static_cast<int32>(Node.Ordinal);
		Item.Depth = static_cast<int32>(Node.Depth);
		Item.ItemType = static_cast<int64>(Node.ItemType);
		Item.ClientFlags = static_cast<int64>(Node.ClientFlags);
		Item.bWielded = Node.bWielded;
		Item.ValidWieldLocations = static_cast<int64>(Node.ValidWieldLocations);
		Item.CurrentWieldLocation = static_cast<int64>(Node.CurrentWieldLocation);
		Item.StackSize = static_cast<int32>(Node.StackSize);
		Item.MaxStackSize = static_cast<int32>(Node.MaxStackSize);
		Item.ItemCapacity = static_cast<int32>(Node.ItemCapacity);
		Item.ContainerCapacity = static_cast<int32>(Node.ContainerCapacity);
		Item.BaseBurden = static_cast<int32>(Node.BaseBurden);
		Item.BaseValue = static_cast<int32>(Node.BaseValue);
		Item.Material = static_cast<int32>(Node.Material);
		Item.Workmanship = Node.Workmanship;
		Item.BaseIconDid = static_cast<int64>(Node.BaseIconDid);
		Item.UnderlayIconDid = static_cast<int64>(Node.UnderlayIconDid);
		Item.OverlayIconDid = static_cast<int64>(Node.OverlayIconDid);
		Item.Useability = static_cast<int32>(Node.Useability);
		Item.ActionEligibility = static_cast<int64>(Node.ActionEligibility);
		Item.MetadataFlags = static_cast<int64>(Node.MetadataFlags);
		Item.UiEffects = static_cast<int64>(Node.UiEffects);
		Item.RareId = static_cast<int32>(Node.RareId);
		Item.Structure = static_cast<int32>(Node.Structure);
		Item.MaxStructure = static_cast<int32>(Node.MaxStructure);
		Item.CooldownId = static_cast<int32>(Node.CooldownId);
		Item.ClothingPriority = static_cast<int64>(Node.ClothingPriority);
		Item.Name = Node.Name;
	}
	return Items;
}
