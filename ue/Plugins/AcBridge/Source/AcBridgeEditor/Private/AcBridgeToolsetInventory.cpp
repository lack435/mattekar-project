#include "AcBridgeToolset.h"
#include "AcBridgeToolsetInternal.h"

#include "AcBridgeSubsystem.h"
#include "AcBridgeInputWriter.h"
#include "AcInventoryDomain.h"
#include "AcUiModel.h"
#include "AcUiInventoryModel.h"

#include "Engine/World.h"
#include "HAL/PlatformTime.h"

using AcBridgeToolsetPrivate::GetMirrorSubsystem;

bool UAcBridgeToolset::SubmitInventoryTransportProbe()
{
	UAcBridgeSubsystem* Subsystem = GetMirrorSubsystem();
	UAcUiInventoryModel* Inventory = Subsystem ? Subsystem->GetInventoryModel() : nullptr;
	FAcBridgeInputWriter* Writer = Subsystem ? Subsystem->GetInputWriter() : nullptr;
	if (Inventory == nullptr || Writer == nullptr || !Inventory->IsValid() ||
		!Inventory->IsComplete() || Inventory->GetItems().IsEmpty())
	{
		return false;
	}
	FAcInventoryOperationRequest Request;
	Request.RequestId = (static_cast<uint64>(FPlatformTime::Cycles64()) << 1u) | 1u;
	Request.PlayerEpoch = Inventory->GetPlayerEpoch();
	Request.InventoryGeneration = static_cast<uint64>(Inventory->GetGeneration());
	Request.Action = AC_INVENTORY_ACTION_INSPECT;
	Request.SourceIid = static_cast<uint32>(Inventory->GetItems()[0].Iid);
	return Writer->SubmitInventoryOperation(Request);
}

bool UAcBridgeToolset::SelectSyntheticComparisonItem()
{
	UAcBridgeSubsystem* Subsystem = GetMirrorSubsystem();
	UAcInventoryDomain* Domain = Subsystem ? Subsystem->GetInventoryDomain() : nullptr;
	// The fixture two-hander (synthetic_shmem.py, iid 0x80000007), a NOT-wielded candidate whose
	// valid wield mask spans the melee-weapon and shield slots. Selecting it drives the production
	// selection path so the mirror reads a genuine multi-slot comparison, not a hard-coded iid.
	return Domain != nullptr && Domain->SelectItemForDetails(0x80000007);
}

FString UAcBridgeToolset::SubmitInventoryOperation(int32 Action,
	const FString& SourceIid, const FString& TargetIid,
	const FString& DestinationIid, int32 OrdinalOrWieldLocation, int32 Quantity)
{
	auto ParseIid = [](const FString& Text) -> int64
	{
		return Text.StartsWith(TEXT("0x"), ESearchCase::IgnoreCase)
			? static_cast<int64>(FParse::HexNumber(*Text.Mid(2)))
			: FCString::Atoi64(*Text);
	};
	UAcBridgeSubsystem* Subsystem = GetMirrorSubsystem();
	UAcInventoryDomain* Domain = Subsystem ? Subsystem->GetInventoryDomain() : nullptr;
	if (Domain == nullptr)
	{
		return TEXT("inventory domain unavailable");
	}
	const int64 Source = ParseIid(SourceIid);
	const int64 Target = ParseIid(TargetIid);
	const int64 Destination = ParseIid(DestinationIid);
	bool bSubmitted = false;
	switch (Action)
	{
	case AC_INVENTORY_ACTION_USE:
		bSubmitted = Domain->UseItem(Source);
		break;
	case AC_INVENTORY_ACTION_EQUIP_EXACT:
		bSubmitted = Domain->EquipItemExact(Source, OrdinalOrWieldLocation);
		break;
	case AC_INVENTORY_ACTION_EQUIP_AUTOMATIC:
		bSubmitted = Domain->EquipItemAutomatic(Source);
		break;
	case AC_INVENTORY_ACTION_EQUIP_SLOT:
		bSubmitted = Domain->EquipItemToSlot(Source, OrdinalOrWieldLocation);
		break;
	case AC_INVENTORY_ACTION_STOW:
		bSubmitted = Domain->StowItem(Source);
		break;
	case AC_INVENTORY_ACTION_MOVE_EXACT:
		bSubmitted = Domain->MoveItemExact(Source, Destination, OrdinalOrWieldLocation);
		break;
	case AC_INVENTORY_ACTION_MERGE:
		bSubmitted = Domain->MergeItem(Source, Target, Quantity);
		break;
	case AC_INVENTORY_ACTION_SPLIT:
		bSubmitted = Domain->SplitItem(Source, Destination,
			OrdinalOrWieldLocation, Quantity);
		break;
	case AC_INVENTORY_ACTION_PLACE_HOOK_EXACT:
		bSubmitted = Domain->PlaceItemOnHook(Source);
		break;
	case AC_INVENTORY_ACTION_SPLIT_FROM_WORLD:
		// #2290: the bridge checks the stack's live count (on the ground, or #2300 in the open container).
		bSubmitted = Domain->TakePartOfStack(Source, Quantity, MAX_int32);
		break;
	default:
		return TEXT("unsupported inventory action");
	}
	return bSubmitted ? TEXT("submitted") : TEXT("rejected before publication");
}

FString UAcBridgeToolset::ControlInventoryCompaction(const FString& Command,
	const FString& ContainerIid, bool bExcludeFavorites)
{
	UAcBridgeSubsystem* Subsystem = GetMirrorSubsystem();
	UAcInventoryDomain* Domain = Subsystem ? Subsystem->GetInventoryDomain() : nullptr;
	if (Domain == nullptr) return TEXT("inventory domain unavailable");
	if (Command.Equals(TEXT("preview"), ESearchCase::IgnoreCase))
	{
		const int64 Container = ContainerIid.StartsWith(TEXT("0x"), ESearchCase::IgnoreCase)
			? static_cast<int64>(FParse::HexNumber(*ContainerIid.Mid(2)))
			: FCString::Atoi64(*ContainerIid);
		if (!Domain->PreviewCompaction(Container, bExcludeFavorites))
		{
			return TEXT("preview rejected");
		}
	}
	else if (Command.Equals(TEXT("start"), ESearchCase::IgnoreCase))
	{
		if (!Domain->StartCompaction()) return TEXT("start rejected");
	}
	else if (Command.Equals(TEXT("cancel"), ESearchCase::IgnoreCase))
	{
		Domain->CancelCompaction();
	}
	else
	{
		return TEXT("command must be preview, start, or cancel");
	}
	return Domain->GetCompactionStatus().Message;
}
