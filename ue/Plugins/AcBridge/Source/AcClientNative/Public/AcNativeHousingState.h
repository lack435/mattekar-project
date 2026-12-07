#pragma once

#include "AcCore/AcHousingActions.h"
#include "AcCore/AcHousingEvents.h"
#include "Containers/Array.h"
#include "HAL/Platform.h"

#include <optional>

struct FAcNativeHousingProfile
{
	AcCore::FHouseProfile Profile;
	uint32 PlayerId = 0;
	uint64 Generation = 0;
	bool bActive = false;
};

struct FAcNativeHousingState
{
	std::optional<AcCore::FHouseData> House;
	uint32 PlayerId = 0;
	uint32 Generation = 0;
	uint32 HookVisibility = 0;
	uint32 HookGeneration = 0;
};

struct FAcNativeHousingAccess
{
	std::optional<AcCore::FHouseAccessRestrictions> Restrictions;
	uint32 PlayerId = 0;
	uint32 Generation = 0;
};

struct FAcNativeHousingPayment
{
	TArray<uint32> Items;
	uint64 RequestId = 0;
	uint64 ProfileGeneration = 0;
	uint32 PlayerId = 0;
	uint32 MarkerId = 0;
	uint32 Action = 0;
	bool bConfirmed = false;
};

struct FAcNativeHousingManagement
{
	uint64 RequestId = 0;
	uint64 HouseGeneration = 0;
	uint64 AccessGeneration = 0;
	uint64 HookGeneration = 0;
	uint32 PlayerId = 0;
	AcCore::EHousingActionType Action{};
	bool bValue = false;
	std::string Name;
};

struct FAcNativeHousingResult
{
	uint64 RequestId = 0;
	uint32 State = 0;
	uint32 Error = 0;
};
