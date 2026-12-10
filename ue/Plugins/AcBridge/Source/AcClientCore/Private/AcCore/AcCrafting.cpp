#include "AcCore/AcCrafting.h"

#include <algorithm>
#include <set>

namespace AcCore
{
	static constexpr uint32_t SelfUse = 0x02;
	static constexpr uint32_t WieldedUse = 0x04;
	static constexpr uint32_t ContainedUse = 0x08;
	static constexpr uint32_t ViewedOrRemoteUse = 0x30;
	static constexpr uint32_t CreatureItemType = 0x10;
	static constexpr uint32_t ManaStone = 0x00080000;
	static constexpr uint32_t SalvageBag = 0x40000000;
	static constexpr uint32_t RetainedFlag = 0x01000000;
	static constexpr uint32_t CraftInteraction = 5;

	static uint32_t OwnershipRestriction(uint32_t Use)
	{
		if (Use & ViewedOrRemoteUse)
		{
			return 0;
		}
		return (Use & ContainedUse) ? ContainedUse : Use & WieldedUse;
	}

	ECraftTargetRefusal CheckTargetedItemUse(uint32_t PlayerId, const FCraftTargetObject& Source,
		const FCraftTargetObject& Target)
	{
		const bool bSelf = Target.Id == PlayerId;
		if (!Source.Id || !Source.Description || !Target.Id || (!Target.Description && !bSelf))
		{
			return ECraftTargetRefusal::MissingObject;
		}
		const uint32_t Useability = Source.Description->Useability;
		const uint32_t TargetUse = Useability >> 16;
		const bool bCanTargetSelf = (TargetUse & SelfUse) != 0;
		if (!Source.bOwned)
		{
			switch (OwnershipRestriction(Useability))
			{
			case ContainedUse: return ECraftTargetRefusal::MustOwnSource;
			case WieldedUse: return ECraftTargetRefusal::MustWieldSource;
			default: break;
			}
		}
		if (Target.bInTrade)
		{
			return ECraftTargetRefusal::TargetInTrade;
		}
		if (!Target.bOwned)
		{
			const uint32_t Restriction = OwnershipRestriction(TargetUse);
			if (Restriction == ContainedUse && !(bSelf && bCanTargetSelf))
			{
				return ECraftTargetRefusal::MustOwnTarget;
			}
			if (Restriction == WieldedUse)
			{
				return ECraftTargetRefusal::MustWieldTarget;
			}
		}
		if (bSelf && !bCanTargetSelf)
		{
			return ECraftTargetRefusal::CannotTargetSelf;
		}
		// The login identifies the local player even before its public object description is available.
		uint32_t TargetType = Target.Description ? Target.Description->ItemType : 0;
		if (bSelf && !TargetType)
		{
			TargetType = CreatureItemType;
		}
		return (Source.Description->TargetType & TargetType) ?
			ECraftTargetRefusal::None : ECraftTargetRefusal::IncompatibleType;
	}

	FCraftTargetDecision PlanCraftTarget(uint32_t PlayerId, const FCraftTargetObject& Source,
		const FCraftTargetObject& Target, bool bUseCraftSuccessDialog)
	{
		const ECraftTargetRefusal Refusal = CheckTargetedItemUse(PlayerId, Source, Target);
		if (Refusal != ECraftTargetRefusal::None)
		{
			return Refusal;
		}

		const FUseWithTarget Use{Source.Id, Target.Id};
		const FPublicWeenieDesc& Tool = *Source.Description;
		const bool bDrainMana = (Tool.ItemType & ManaStone) && !(Tool.Effects & 1);
		const bool bConfirmSalvage = (Tool.ItemType & SalvageBag) && !bUseCraftSuccessDialog;
		if (!Target.Description && (bDrainMana || bConfirmSalvage))
		{
			return ECraftTargetRefusal::MissingObject;
		}
		if (bDrainMana)
		{
			const FPublicWeenieDesc& Item = *Target.Description;
			if (Item.DescriptionFlags & RetainedFlag)
			{
				return ECraftTargetRefusal::CannotDrainRetained;
			}
			return FLocalCraftConfirmation{Use, "\nAre you sure you want to attempt to destroy your " +
				Item.Name.Text + " and drain its mana into this stone?"};
		}
		if (bConfirmSalvage)
		{
			const FPublicWeenieDesc& Item = *Target.Description;
			std::string SourceName = Tool.Name.Text;
			constexpr char FullBagMarker[] = " (100)";
			for (size_t Position = SourceName.find(FullBagMarker); Position != std::string::npos;
				Position = SourceName.find(FullBagMarker, Position))
			{
				SourceName.erase(Position, sizeof(FullBagMarker) - 1);
			}
			return FLocalCraftConfirmation{Use, "\nAre you sure you want to apply the " +
				SourceName + " to the " + Item.Name.Text + "? The " + Item.Name.Text + " may be destroyed."};
		}
		return Use;
	}

	std::optional<FUseWithTarget> ConfirmLocalCraftUse(const FLocalCraftConfirmation& Pending, bool bAccepted)
	{
		if (!bAccepted || !Pending.Use.ToolId || !Pending.Use.TargetId)
		{
			return std::nullopt;
		}
		return Pending.Use;
	}

	std::optional<std::string> BuildCraftSuccessPrompt(const FConfirmationEvent& Event)
	{
		if (Event.Envelope.EventType != ConfirmationRequestEventType || Event.Type != CraftInteraction)
		{
			return std::nullopt;
		}
		return Event.Prompt + " Continue?";
	}

	static bool IsSalvageMaterial(uint32_t Material)
	{
		return Material >= 1 && Material <= 77 && Material != 3 && Material != 9 &&
			Material != 56 && Material != 65 && Material != 72;
	}

	void FSalvagePanel::Open(uint32_t Tool)
	{
		Clear();
		ToolId = Tool;
	}

	void FSalvagePanel::Close()
	{
		Open(0);
	}

	bool FSalvagePanel::IsStaged(uint32_t Id) const
	{
		return Id && std::find(Slots.begin(), Slots.end(), Id) != Slots.end();
	}

	ESalvageRefusal FSalvagePanel::StageLeaf(uint32_t Id, const FSalvageItemView& Item, bool bSalvageMultiple)
	{
		if (IsStaged(Id))
		{
			return ESalvageRefusal::AlreadyStaged;
		}
		if (!IsSalvageMaterial(Item.Material))
		{
			return ESalvageRefusal::InvalidMaterial;
		}
		if (Item.Structure >= 100)
		{
			return ESalvageRefusal::StructureLimit;
		}
		if (!bSalvageMultiple && Material && Item.Material != Material)
		{
			return ESalvageRefusal::DifferentMaterial;
		}
		if (Item.bRetained)
		{
			return ESalvageRefusal::Retained;
		}
		if (Slots.empty())
		{
			Material = Item.Material;
		}
		Slots.push_back(Id);
		return ESalvageRefusal::None;
	}

	ESalvageRefusal FSalvagePanel::Stage(uint32_t Id, const std::map<uint32_t, FSalvageItemView>& Items,
		bool bSalvageMultiple)
	{
		if (!ToolId)
		{
			return ESalvageRefusal::PanelClosed;
		}
		const auto Root = Items.find(Id);
		if (!Id || Root == Items.end())
		{
			return ESalvageRefusal::MissingObject;
		}
		if (!Root->second.bOwned)
		{
			return ESalvageRefusal::NotOwned;
		}
		if (IsStaged(Id))
		{
			return ESalvageRefusal::AlreadyStaged;
		}
		const auto& Contents = Root->second.Contents;
		if (Contents.empty())
		{
			return StageLeaf(Id, Root->second, bSalvageMultiple);
		}

		// The retail contained-item walk is depth-first. Bound the walk on an inconsistent graph.
		std::set<uint32_t> VisitedContainers{Id};
		std::vector<uint32_t> Remaining(Contents.rbegin(), Contents.rend());
		while (!Remaining.empty())
		{
			const uint32_t ChildId = Remaining.back();
			Remaining.pop_back();
			const auto Child = Items.find(ChildId);
			if (!ChildId || Child == Items.end())
			{
				continue;
			}
			const auto& ChildContents = Child->second.Contents;
			if (ChildContents.empty())
			{
				StageLeaf(ChildId, Child->second, bSalvageMultiple);
			}
			else if (VisitedContainers.insert(ChildId).second)
			{
				Remaining.insert(Remaining.end(), ChildContents.rbegin(), ChildContents.rend());
			}
		}
		return ESalvageRefusal::None;
	}

	bool FSalvagePanel::Remove(uint32_t Id)
	{
		const auto Found = std::find(Slots.begin(), Slots.end(), Id);
		if (!Id || Found == Slots.end())
		{
			return false;
		}
		Slots.erase(Found);
		if (Slots.empty())
		{
			Material = 0;
		}
		return true;
	}

	std::optional<FCreateTinkeringTool> FSalvagePanel::TakeRequest()
	{
		if (!ToolId || Slots.empty())
		{
			return std::nullopt;
		}
		FCreateTinkeringTool Request{ToolId, {Slots.rbegin(), Slots.rend()}};
		Clear();
		return Request;
	}

	void FSalvagePanel::Clear()
	{
		Slots.clear();
		Material = 0;
	}
}
