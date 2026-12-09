#pragma once

#include "AcNativeCommerceCommands.h"
#include "ac_bridge_protocol.h"

#include <optional>

namespace AcCore { struct FInboundMessage; }

struct FAcNativeVendorStatus
{
	uint32 Id = 0;
	uint32 Revision = 1;
	uint32 Generation = 0;
	uint32 Response = 0;
	uint32 CloseReason = AC_VENDOR_CLOSE_NONE;
};

struct FAcNativeTradeStatus
{
	std::optional<FAcNativeTradeCommand> Pending;
	double Deadline = 0.0;
	uint32 Revision = 1;
	uint32 Request = 0;
	uint32 Result = AC_TRADE_RESULT_NONE;
	uint32 Refusal = AC_TRADE_REFUSAL_NONE;
	uint32 CompletionCount = 0;
	bool bQueued = false;
	bool bRequiresClose = false;
};

const TCHAR* AcNativeVendorRefusalText(AcCore::EVendorRefusal Refusal);
void AcCloseNativeVendor(AcCore::FShadowState& World, FAcNativeVendorStatus& Vendor, uint32 Reason);
void AcResolveNativeTrade(FAcNativeTradeStatus& Trade, const FAcNativeTradeCommand& Command,
	AcCore::ETradeRefusal Refusal);
void AcRecordNativeTradeSend(AcCore::FShadowState& World, FAcNativeTradeStatus& Trade,
	const FAcNativeTradeCommand& Command, double Now, double ResponseSeconds);
void AcExpireNativeTrade(const AcCore::FShadowState& World, FAcNativeTradeStatus& Trade, double Now);
void AcObserveNativeCommerce(AcCore::FShadowState& World, FAcNativeVendorStatus& Vendor,
	FAcNativeTradeStatus& Trade, const AcCore::FInboundMessage& Message);
void AcProjectNativeVendor(const AcCore::FShadowState& World, const FAcNativeVendorStatus& Status,
	AcVendorSnapshot& Out);
void AcProjectNativeTrade(const AcCore::FShadowState& World, const FAcNativeTradeStatus& Status,
	AcTradeSession& Out);
