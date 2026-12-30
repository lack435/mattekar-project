// UAcTargetedUseDomain for a gamepad that plays the game (#9506): no pointer picks the target there, so the selection is
// it, or the player.

#include "AcTargetedUseDomain.h"

#include "AcInventoryDomain.h"
#include "AcLobbyDomain.h"

#define LOCTEXT_NAMESPACE "MattekarTargetedUseGamepad"

bool UAcTargetedUseDomain::IsGamepadTarget(uint32 Iid, bool bAllowCarried) const
{
	const bool bPlayer = Iid == static_cast<uint32>(GetPlayerIid());
	if (Iid == 0u || Mode == EAcTargetMode::Use || Mode == EAcTargetMode::Examine)
	{
		return Iid != 0u && !(bPlayer && Mode == EAcTargetMode::Use);
	}
#if WITH_DEV_AUTOMATION_TESTS
	if (AimTargetForTesting)
	{
		return AimTargetForTesting(Iid);
	}
#endif
	const UAcLobbyDomain* Lobby = GetNativeLobby();
	return Lobby && (Mode == EAcTargetMode::Give ? Lobby->IsNativeGiveTarget(Iid)
		: Lobby->IsNativeAimTarget(static_cast<uint32>(SourceIid), Iid, bAllowCarried));
}

bool UAcTargetedUseDomain::CanAimAtPlayer() const
{
	return IsArmed() && Mode == EAcTargetMode::UseTarget && IsGamepadTarget(static_cast<uint32>(GetPlayerIid()));
}

UAcTargetedUseDomain::FGamepadAim UAcTargetedUseDomain::DescribeGamepadAim(uint32 SelectedIid) const
{
	FGamepadAim Aim;
	if (!IsArmed())
	{
		return Aim;
	}
	// ITEM_USEABLE's viewed and remote bits, for the target.
	constexpr uint32 InWorld = 0x30u;
	const UAcUiInventoryModel* Model = Inventory ? Inventory->GetModel() : nullptr;
	FAcUiInventoryItem Source;
	Aim.bTakesPlayer = CanAimAtPlayer();
	const bool bHasItem = Model && Model->FindItem(SourceIid, Source);
	Aim.bTakesWorld = Mode != EAcTargetMode::UseTarget ||
		(bHasItem && ((static_cast<uint32>(Source.Useability) >> 16) & InWorld) != 0u);
	if (IsGamepadTarget(SelectedIid) && SelectedIid != static_cast<uint32>(GetPlayerIid()))
	{
		const FString Found = Inventory ? Inventory->FindObjectName(SelectedIid) : FString();
		const FText Name = Found.IsEmpty() ? LOCTEXT("Target", "Target") : FText::FromString(Found);
		// A stack is given whole or in part: its plural names it, once that is known.
		const bool bGives = Mode == EAcTargetMode::Give;
		const FString Item = bGives && Source.StackSize > 1 ? Inventory->FindStackPluralName(SourceIid) : Source.Name;
		// Together no longer than reads at a glance; the target is what the player still chooses, so it stays.
		constexpr int32 MostLetters = 40;
		if (!Item.IsEmpty() && Item.Len() + Name.ToString().Len() <= MostLetters)
		{
			Aim.Press = FText::Format(bGives ? LOCTEXT("GiveItemTo", "Give {0} to {1}") : LOCTEXT("UseItemOn", "Use {0} on {1}"),
				FText::FromString(Item), Name);
		}
		else
		{
			Aim.Press = FText::Format(Mode == EAcTargetMode::Examine ? LOCTEXT("Inspect", "Inspect {0}")
				: Mode == EAcTargetMode::Use ? LOCTEXT("Use", "Use {0}")
				: bGives ? LOCTEXT("GiveTo", "Give to {0}") : LOCTEXT("UseOn", "Use on {0}"), Name);
		}
	}
	return Aim;
}

void UAcTargetedUseDomain::AimAtSelection(uint32 SelectedIid)
{
	if (!IsArmed())
	{
		return;
	}
	if (IsGamepadTarget(SelectedIid) && SelectedIid != static_cast<uint32>(GetPlayerIid()) && Acquire(SelectedIid))
	{
		return;
	}
	Ask(Mode == EAcTargetMode::UseTarget
		? FText::Format(LOCTEXT("ChooseFirst", "Choose a target for the {0} first."), ItemName(SourceIid))
		: Mode == EAcTargetMode::Give
		? FText::Format(LOCTEXT("ChooseRecipientFirst", "Choose who to give the {0} to first."), ItemName(SourceIid))
		: LOCTEXT("ChooseAnyFirst", "Choose a target first."), true);
}

FAcGamepadWindow::FItemPress UAcTargetedUseDomain::DescribeRefusedPress()
{
	FAcGamepadWindow::FItemPress Press;
	Press.bNoClick = true;
	Press.Act = [Aim = TWeakObjectPtr<UAcTargetedUseDomain>(this)]()
	{
		if (Aim.IsValid())
		{
			Aim->AimAtSelection(0u);
		}
	};
	return Press;
}

void UAcTargetedUseDomain::AimAtPlayer()
{
	if (!IsArmed() || Mode != EAcTargetMode::UseTarget)
	{
		return;
	}
	if (!CanAimAtPlayer() || !Acquire(GetPlayerIid()))
	{
		Notify(FText::Format(LOCTEXT("NotOnPlayer", "You can't use the {0} on yourself."), ItemName(SourceIid)), true);
	}
}

#undef LOCTEXT_NAMESPACE
