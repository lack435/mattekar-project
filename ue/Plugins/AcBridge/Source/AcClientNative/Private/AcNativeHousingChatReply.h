#pragma once

#include "AcCore/AcHousingEvents.h"
#include "HAL/Platform.h"

#include <optional>
#include <string>
#include <string_view>

/**
 * The guest list as a Classic GDL server gives it: in chat lines, never as the access record ACE and GDLE send (#10262).
 * Public and allegiance access, then the same for storage, then the guests and the guests who may use the storage.
 */
class FAcNativeHousingChatReply final
{
public:
	/** Whether a server line in the default chat color is part of such a reply. */
	bool Read(std::string_view Line, double Now);
	/** The list, once its reply is through. Nothing follows the last storage name, so a list that ends in names waits a moment. */
	std::optional<AcCore::FHouseAccessRestrictions> Take(double Now);
	void Reset() { Step = EStep::Idle; }

private:
	enum class EStep : uint8
	{
		Idle,
		PublicAccess,
		AllegianceAccess,
		Storage,
		PublicStorage,
		AllegianceStorage,
		Guests,
		GuestNames,
		StorageGuests,
		StorageNames,
		Complete,
	};
	bool ReadStep(std::string_view Line);
	bool ReadGuest(std::string_view Line, bool bStorage);

	AcCore::FHouseAccessRestrictions List;
	double LastLineTime = 0.0;
	EStep Step = EStep::Idle;
};
