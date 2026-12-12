#pragma once

#include "AcCore/AcConfirmationMessages.h"
#include "AcCore/AcInventoryEvents.h"

#include <map>

namespace AcCore
{
	enum class ECraftTargetRefusal : uint8_t
	{
		None,
		MissingObject,
		MustOwnSource,
		MustWieldSource,
		TargetInTrade,
		MustOwnTarget,
		MustWieldTarget,
		CannotTargetSelf,
		IncompatibleType,
		CannotDrainRetained
	};

	struct FCraftTargetObject
	{
		uint32_t Id = 0;
		const FPublicWeenieDesc* Description = nullptr;
		bool bOwned = false;
		bool bInTrade = false;
	};

	struct FLocalCraftConfirmation
	{
		FUseWithTarget Use;
		std::string Prompt;
	};

	using FCraftTargetDecision = std::variant<ECraftTargetRefusal, FUseWithTarget, FLocalCraftConfirmation>;

	// Ownership includes the player object itself. Use this after the source enters targeted use.
	AC_CORE_API ECraftTargetRefusal CheckTargetedItemUse(uint32_t PlayerId, const FCraftTargetObject& Source,
		const FCraftTargetObject& Target);
	AC_CORE_API FCraftTargetDecision PlanCraftTarget(uint32_t PlayerId, const FCraftTargetObject& Source,
		const FCraftTargetObject& Target, bool bUseCraftSuccessDialog);
	AC_CORE_API std::optional<FUseWithTarget> ConfirmLocalCraftUse(
		const FLocalCraftConfirmation& Pending, bool bAccepted);
	AC_CORE_API std::optional<std::string> BuildCraftSuccessPrompt(const FConfirmationEvent& Event);

	inline constexpr uint32_t SalvageToolItemType = 0x20000000u;

	enum class ESalvageRefusal : uint8_t
	{
		None,
		PanelClosed,
		MissingObject,
		NotOwned,
		AlreadyStaged,
		InvalidMaterial,
		StructureLimit,
		DifferentMaterial,
		Retained
	};

	struct FSalvageItemView
	{
		uint32_t Material = 0;
		uint32_t Structure = 0;
		bool bOwned = false;
		bool bRetained = false;
		// Resolved or unresolved IDs in the current contained-item list's order.
		std::vector<uint32_t> Contents;
	};

	class FSalvagePanel final
	{
	public:
		AC_CORE_API void Open(uint32_t Tool);
		AC_CORE_API void Close();
		AC_CORE_API ESalvageRefusal Stage(uint32_t Id, const std::map<uint32_t, FSalvageItemView>& Items,
			bool bSalvageMultiple);
		AC_CORE_API bool Remove(uint32_t Id);
		AC_CORE_API bool IsStaged(uint32_t Id) const;
		const std::vector<uint32_t>& GetStagedItems() const { return Slots; }
		// Taking a request also clears the local staging state, regardless of send success.
		AC_CORE_API std::optional<FCreateTinkeringTool> TakeRequest();

	private:
		ESalvageRefusal StageLeaf(uint32_t Id, const FSalvageItemView& Item, bool bSalvageMultiple);
		void Clear();

		uint32_t ToolId = 0;
		uint32_t Material = 0;
		std::vector<uint32_t> Slots;
	};
}
