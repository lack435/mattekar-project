// Thin public accessors and input forwarders of UAcBridgeSubsystem (domain/model lookups,
// connection introspection, one-shot requests routed to UAcBridgeInput). Split out of
// AcBridgeSubsystem.cpp for file-size hygiene -- verbatim code motion, no behavior change.
#include "AcBridgeSubsystem.h"

#include "AcBridgeReader.h"
#include "AcBridgeInput.h"
#include "AcCameraDomain.h"
#include "AcUiModel.h"
#include "AcInventoryDomain.h"
#include "AcUiInventoryModel.h"
#include "AcCraftingDomain.h"
#include "AcCraftingModel.h"
#include "AcCharacterDomain.h"
#include "AcCharacterModel.h"
#include "AcTitleDomain.h"
#include "AcHousingDomain.h"
#include "AcLinkStatusDomain.h"
#include "AcPreWorldDomain.h"
#include "AcPreWorldModel.h"
#include "AcSocialDomain.h"
#include "AcSocialModel.h"
#include "AcMagicDomain.h"
#include "AcMagicModel.h"
#include "AcJournalDomain.h"
#include "AcJournalModel.h"

#include "Engine/World.h" // UAcBridgeInput's inline SetWorld needs UWorld complete

AActor* UAcBridgeSubsystem::GetFollowCameraActor() const
{
	if (const UAcCameraDomain* CameraDomain = GetDomain<UAcCameraDomain>())
	{
		return CameraDomain->GetCameraActor();
	}
	return nullptr;
}

FAcBridgeInputWriter* UAcBridgeSubsystem::GetInputWriter() const
{
	return Input ? Input->GetWriter() : nullptr;
}

bool UAcBridgeSubsystem::IsBridgeConnected() const
{
	return Reader != nullptr && Reader->IsConnected();
}

FString UAcBridgeSubsystem::GetWorldBackend() const
{
	return Reader && Reader->IsNative() ? TEXT("native") : TEXT("retail");
}

bool UAcBridgeSubsystem::RequestAnimationEmote(int64 MotionId)
{
	return Input != nullptr && Input->RequestAnimationEmote(MotionId);
}

void UAcBridgeSubsystem::PublishStreamReady(uint32 Landblock)
{
	if (Input != nullptr)
	{
		Input->PublishStreamReady(Landblock);
	}
}

bool UAcBridgeSubsystem::SetFastPortal(bool bEnabled)
{
	return Input != nullptr && Input->SetFastPortal(bEnabled);
}

bool UAcBridgeSubsystem::RequestSpellCast(int64 SpellId)
{
	return Input != nullptr && Input->RequestSpellCast(SpellId);
}

bool UAcBridgeSubsystem::RequestSpellSelection(int64 SpellId)
{
	if (Reader && Reader->IsNative())
	{
		return SpellId > 0 && SpellId <= MAX_uint32 && Reader->SetNativeSelectedSpell(static_cast<uint32>(SpellId));
	}
	return Input != nullptr && Input->RequestSpellSelection(SpellId);
}

bool UAcBridgeSubsystem::RequestFavoriteSpellCast(int64 SpellId)
{
	if (Reader && Reader->IsNative() && SpellId > 0 && SpellId <= MAX_uint32)
	{
		// #7372: retail's quickslot selects the favorite on the open tab, then casts it
		// (gmSpellcastingUI::RecvNotice_CastQuickslotSpell: SetSelected, then Cast), so a slot key moves the selection
		// frame as a click does. The retail bridge's favorite cast makes both steps itself; native makes the first here.
		Reader->SetNativeSelectedSpell(static_cast<uint32>(SpellId));
	}
	return Input != nullptr && Input->RequestFavoriteSpellCast(SpellId);
}

bool UAcBridgeSubsystem::RequestAttackPower(float Power)
{
	return Input != nullptr && Input->RequestAttackPower(Power);
}

void UAcBridgeSubsystem::SetCombatAttackHeld(int32 Height, bool bHeld)
{
	if (Input != nullptr)
	{
		Input->SetCombatAttackHeld(Height, bHeld);
	}
}

bool UAcBridgeSubsystem::RequestChatCommand(const FString& Command, uint32 RecipientId)
{
	return Input != nullptr && Input->RequestChatCommand(Command, RecipientId);
}

bool UAcBridgeSubsystem::RequestChatLinkClick(uint32 Id, const FString& Text)
{
	return Input != nullptr && Input->RequestChatLinkClick(Id, Text);
}

bool UAcBridgeSubsystem::RequestChatCoordinateClick(double NorthSouth, double EastWest)
{
	return Input != nullptr && Input->RequestChatCoordinateClick(NorthSouth, EastWest);
}

void UAcBridgeSubsystem::SendObjectCommand(uint32 Verb, uint32 ObjectId)
{
	if (Input != nullptr)
	{
		Input->SendObjectCommand(Verb, ObjectId);
	}
}

UAcUiModel* UAcBridgeSubsystem::GetUiModel() const
{
	return GetDomain<UAcUiModel>();
}

UAcUiInventoryModel* UAcBridgeSubsystem::GetInventoryModel() const
{
	const UAcInventoryDomain* Domain = GetDomain<UAcInventoryDomain>();
	return Domain ? Domain->GetModel() : nullptr;
}

UAcInventoryDomain* UAcBridgeSubsystem::GetInventoryDomain() const
{
	return GetDomain<UAcInventoryDomain>();
}

UAcCraftingModel* UAcBridgeSubsystem::GetCraftingModel() const
{
	const UAcCraftingDomain* Domain = GetDomain<UAcCraftingDomain>();
	return Domain ? Domain->GetModel() : nullptr;
}

UAcCraftingDomain* UAcBridgeSubsystem::GetCraftingDomain() const
{
	return GetDomain<UAcCraftingDomain>();
}

UAcCharacterModel* UAcBridgeSubsystem::GetCharacterModel() const
{
	const UAcCharacterDomain* Domain = GetDomain<UAcCharacterDomain>();
	return Domain ? Domain->GetModel() : nullptr;
}

UAcCharacterDomain* UAcBridgeSubsystem::GetCharacterDomain() const
{
	return GetDomain<UAcCharacterDomain>();
}

UAcTitleModel* UAcBridgeSubsystem::GetTitleModel() const
{
	const UAcTitleDomain* Domain = GetDomain<UAcTitleDomain>();
	return Domain ? Domain->GetModel() : nullptr;
}

UAcTitleDomain* UAcBridgeSubsystem::GetTitleDomain() const
{
	return GetDomain<UAcTitleDomain>();
}

UAcHousingModel* UAcBridgeSubsystem::GetHousingModel() const
{
	const UAcHousingDomain* Domain = GetDomain<UAcHousingDomain>();
	return Domain ? Domain->GetModel() : nullptr;
}

UAcHousingDomain* UAcBridgeSubsystem::GetHousingDomain() const
{
	return GetDomain<UAcHousingDomain>();
}

UAcLinkStatusModel* UAcBridgeSubsystem::GetLinkStatusModel() const
{
	const UAcLinkStatusDomain* Domain = GetDomain<UAcLinkStatusDomain>();
	return Domain ? Domain->GetModel() : nullptr;
}

UAcLinkStatusDomain* UAcBridgeSubsystem::GetLinkStatusDomain() const
{
	return GetDomain<UAcLinkStatusDomain>();
}

UAcPreWorldModel* UAcBridgeSubsystem::GetPreWorldModel() const
{
	const UAcPreWorldDomain* Domain =
		GetDomain<UAcPreWorldDomain>();
	return Domain ? Domain->GetModel() : nullptr;
}

UAcPreWorldDomain* UAcBridgeSubsystem::GetPreWorldDomain() const
{
	return GetDomain<UAcPreWorldDomain>();
}

UAcSocialModel* UAcBridgeSubsystem::GetSocialModel() const
{
	const UAcSocialDomain* Domain = GetDomain<UAcSocialDomain>();
	return Domain ? Domain->GetModel() : nullptr;
}

UAcSocialDomain* UAcBridgeSubsystem::GetSocialDomain() const
{
	return GetDomain<UAcSocialDomain>();
}

UAcMagicModel* UAcBridgeSubsystem::GetMagicModel() const
{
	const UAcMagicDomain* Domain = GetDomain<UAcMagicDomain>();
	return Domain ? Domain->GetModel() : nullptr;
}

UAcMagicDomain* UAcBridgeSubsystem::GetMagicDomain() const
{
	return GetDomain<UAcMagicDomain>();
}

UAcJournalModel* UAcBridgeSubsystem::GetJournalModel() const
{
	const UAcJournalDomain* Domain = GetDomain<UAcJournalDomain>();
	return Domain ? Domain->GetModel() : nullptr;
}

UAcJournalDomain* UAcBridgeSubsystem::GetJournalDomain() const
{
	return GetDomain<UAcJournalDomain>();
}

FString UAcBridgeSubsystem::GetOpenedSectionName() const
{
	return Reader != nullptr ? Reader->OpenedName() : FString();
}

const AcBridgeFrame* UAcBridgeSubsystem::GetLastInWorldFrame() const
{
	return bLastFrameInWorld && FrameBuffer.Num() >= static_cast<int32>(sizeof(AcBridgeFrame))
		? reinterpret_cast<const AcBridgeFrame*>(FrameBuffer.GetData()) : nullptr;
}
