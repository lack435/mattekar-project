#include "AcNativeSalvageWatch.h"

#include "AcCore/AcCommunicationEvents.h"
#include "AcCore/AcInboundMessages.h"
#include "AcCore/AcInventoryEvents.h"
#include "AcCore/AcShadowState.h"

// The server does all of a salvage in one step, so once everything is accounted for only a further bag of the same
// material can still be on its way. Anything missing gets longer, for a lost packet to be sent again.
static constexpr double CompleteQuietSeconds = 0.5;
static constexpr double IncompleteQuietSeconds = 3.0;

FAcNativeSalvageWatch::FAcNativeSalvageWatch(const AcCore::FCreateTinkeringTool& Request, const AcCore::FShadowState& World)
{
	for (const uint32 Id : Request.Items)
	{
		const auto Found = World.GetObjects().find(Id);
		if (Found != World.GetObjects().end() && World.IsItemOwned(Id))
		{
			InputMaterials.Add(Id, Found->second.Description.Weenie.MaterialType);
		}
	}
	for (const auto& [Id, Object] : World.GetObjects())
	{
		if ((Object.Description.Weenie.ItemType & SalvageBagItemType) != 0)
		{
			KnownBags.Add(Id);
		}
	}
}

void FAcNativeSalvageWatch::Observe(const AcCore::FInboundMessage& Message)
{
	if (Message.Type.Opcode == AcCore::CreateObjectMessageType || Message.Type.Opcode == AcCore::DeleteObjectMessageType ||
		std::holds_alternative<AcCore::FInventoryEvent>(Message.Payload))
	{
		bInventoryChanged = true;
		return;
	}
	const auto* Said = std::get_if<AcCore::FCommunicationEvent>(&Message.Payload);
	const auto* Error = Said && Said->Type == AcCore::ECommunicationEventType::WeenieError
		? std::get_if<AcCore::FCommunicationError>(&Said->Payload) : nullptr;
	switch (Error ? Error->ErrorCode : 0u)
	{
	case 0x04BDu: // The tool is not the player's.
	case 0x04C2u: // An item is unknown to the server.
		bWholeRequestRefused = true;
		break;
	case 0x04BEu: // An item is not the player's.
	case 0x04BFu: // An item is not suitable.
		++Refusals;
		break;
	default:
		break;
	}
}

FAcNativeSalvageWatch::EOutcome FAcNativeSalvageWatch::Update(const AcCore::FShadowState& World, double Now,
	AcCore::FSalvageResult& OutResult)
{
	if (bInventoryChanged)
	{
		bInventoryChanged = false;
		for (const TPair<uint32, uint32>& Input : InputMaterials)
		{
			if (!World.IsItemOwned(Input.Key))
			{
				TakenInputs.Add(Input.Key);
			}
		}
		for (const auto& [Id, Object] : World.GetObjects())
		{
			if ((Object.Description.Weenie.ItemType & SalvageBagItemType) != 0 && !KnownBags.Contains(Id) && World.IsItemOwned(Id))
			{
				NewBags.Add(Id);
			}
		}
	}
	// Only what belongs to the salvage counts: the world's other traffic must not keep it waiting.
	const int32 Evidence = TakenInputs.Num() + NewBags.Num() + Refusals + (bWholeRequestRefused ? 1 : 0);
	if (Evidence != SeenEvidence)
	{
		SeenEvidence = Evidence;
		ChangedAt = Now;
	}
	if (TakenInputs.IsEmpty() && !Refusals && !bWholeRequestRefused)
	{
		return EOutcome::Waiting;
	}

	TSet<uint32> MaterialsTaken;
	for (const uint32 Id : TakenInputs)
	{
		MaterialsTaken.Add(InputMaterials[Id]);
	}
	OutResult = {};
	TSet<uint32> MaterialsReceived;
	for (const uint32 Id : NewBags)
	{
		const auto Found = World.GetObjects().find(Id);
		if (Found == World.GetObjects().end())
		{
			continue;
		}
		const AcCore::FPublicWeenieDesc& Bag = Found->second.Description.Weenie;
		if (MaterialsTaken.Contains(Bag.MaterialType))
		{
			MaterialsReceived.Add(Bag.MaterialType);
			OutResult.Materials.push_back({Bag.MaterialType, Bag.Workmanship, Bag.Structure});
		}
	}
	const bool bEveryBagHere = MaterialsReceived.Num() == MaterialsTaken.Num();
	const bool bComplete = bWholeRequestRefused ||
		(bEveryBagHere && TakenInputs.Num() + Refusals >= InputMaterials.Num());
	if (Now - ChangedAt < (bComplete ? CompleteQuietSeconds : IncompleteQuietSeconds))
	{
		return EOutcome::Waiting;
	}
	if (TakenInputs.IsEmpty())
	{
		return EOutcome::Refused;
	}
	for (const TPair<uint32, uint32>& Input : InputMaterials)
	{
		if (!TakenInputs.Contains(Input.Key))
		{
			OutResult.UnsalvageableItems.push_back(Input.Key);
		}
	}
	return bEveryBagHere ? EOutcome::Salvaged : EOutcome::Unconfirmed;
}
