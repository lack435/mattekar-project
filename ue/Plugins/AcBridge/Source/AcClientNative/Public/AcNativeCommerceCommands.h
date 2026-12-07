#pragma once

#include "AcCore/AcVendorTradeGameplay.h"
#include "Containers/Array.h"
#include "HAL/Platform.h"

struct FAcNativeVendorStageLine
{
	uint32 ItemId = 0;
	uint32 Quantity = 0;
	uint64 Revision = 0;
	bool bTemporaryBuy = false;
};

// In-process view. Vendor and Decal shared-memory layouts do not carry staging.
struct FAcNativeVendorStageView
{
	uint32 VendorId = 0;
	uint32 Generation = 0;
	uint64 Revision = 0;
	TArray<FAcNativeVendorStageLine> SellItems;
	TArray<FAcNativeVendorStageLine> BuyItems;
	uint32 SplitSourceId = 0;
};

enum class EAcNativeVendorStageEdit : uint8
{
	Set,
	Remove,
	ClearBuy,
	ClearSell,
	ClearBoth,
	ReplaceBuy,
	AddBuy,
	RemoveBuyIfUnchanged
};

struct FAcNativeVendorStageEdit
{
	uint32 VendorId = 0;
	uint32 Generation = 0;
	// The stage revision, or the exact buy row revision for RemoveBuyIfUnchanged.
	uint64 Revision = 0;
	EAcNativeVendorStageEdit Kind = EAcNativeVendorStageEdit::Set;
	uint32 ItemId = 0;
	uint32 Quantity = 0;
	bool bSell = false;
	bool bReplaceSplitSource = false;
	uint32 SplitSlot = 0;
	TArray<FAcNativeVendorStageLine> BuyLines;
};

struct FAcNativeVendorCommand
{
	AcCore::FVendorOrder Order;
	uint64 RequestId = 0;
	uint32 SessionGeneration = 0;
	uint32 Quote = 0;
	bool bSell = false;
	bool bClose = false;
	bool bAllowEmptyOrder = false;
	uint64 StageRevision = 0;
	bool bWholeStageSide = false;
};

struct FAcNativeTradeCommand
{
	uint32 Operation = 0;
	uint32 TargetId = 0;
	uint32 SessionGeneration = 0;
	uint32 RequestSequence = 0;
};
