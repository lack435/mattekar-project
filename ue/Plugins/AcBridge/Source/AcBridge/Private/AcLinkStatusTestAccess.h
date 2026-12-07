#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "AcBridgeReaderTypes.h"
#include "AcLinkStatusDomain.h"
#include "AcLinkStatusModel.h"

/** Reaches the domain's snapshot path without a bridge (declared a friend in AcLinkStatusDomain.h). */
struct FAcLinkStatusTestAccess
{
	static UAcLinkStatusModel* MakeModel(UAcLinkStatusDomain& Domain)
	{
		Domain.Model = NewObject<UAcLinkStatusModel>(&Domain);
		return Domain.Model;
	}

	static void Apply(UAcLinkStatusDomain& Domain, const FAcLinkStatusState& State, double Now, bool bInWorld = true)
	{
		Domain.ApplySnapshot(State, bInWorld, Now);
	}
};

#endif
