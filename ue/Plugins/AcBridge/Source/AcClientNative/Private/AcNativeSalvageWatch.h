#pragma once

#include "Containers/Map.h"
#include "Containers/Set.h"
#include "CoreTypes.h"

namespace AcCore
{
	class FShadowState;
	struct FCreateTinkeringTool;
	struct FInboundMessage;
	struct FSalvageResult;
}

inline constexpr uint32 SalvageBagItemType = 0x40000000u;

/** A combine of partial bags, which stock ACE answers with inventory changes alone. */
struct FAcNativePendingSalvageCombination
{
	TSet<uint32> RemainingInputs;
	TMap<uint32, uint32> ExpectedUnits;
	TSet<uint32> KnownBags;
	TSet<uint32> CreatedBags;
};

/**
 * One salvage on a server that never sends its result (Classic GDL, #10227), told from what the server does: it takes
 * each item or refuses it, then hands over the new bags, all at once.
 */
class FAcNativeSalvageWatch final
{
public:
	enum class EOutcome : uint8
	{
		Waiting,
		Salvaged,
		/** The server refused, and took nothing. */
		Refused,
		/** Items are gone, and no bag came for some of them. */
		Unconfirmed,
	};

	FAcNativeSalvageWatch(const AcCore::FCreateTinkeringTool& Request, const AcCore::FShadowState& World);

	void Observe(const AcCore::FInboundMessage& Message);
	/** OutResult holds the new bags and the items left over, once the outcome is Salvaged. */
	EOutcome Update(const AcCore::FShadowState& World, double Now, AcCore::FSalvageResult& OutResult);

private:
	TMap<uint32, uint32> InputMaterials;
	TSet<uint32> KnownBags;
	TSet<uint32> TakenInputs;
	TSet<uint32> NewBags;
	int32 Refusals = 0;
	bool bWholeRequestRefused = false;
	bool bInventoryChanged = false;
	int32 SeenEvidence = 0;
	double ChangedAt = 0.0;
};
