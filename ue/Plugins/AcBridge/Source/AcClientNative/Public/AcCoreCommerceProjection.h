#pragma once

#include "CoreTypes.h"

namespace AcCore { class FShadowState; }
struct AcTradeSession;
struct AcVendorSnapshot;

/** Project wire-owned commerce data. The caller fills its own session and mailbox metadata. */
ACCLIENTNATIVE_API void AcProjectCoreVendor(const AcCore::FShadowState& World, uint32 ActiveVendor,
	AcVendorSnapshot& Out);
ACCLIENTNATIVE_API void AcProjectCoreTrade(const AcCore::FShadowState& World, AcTradeSession& Out);
