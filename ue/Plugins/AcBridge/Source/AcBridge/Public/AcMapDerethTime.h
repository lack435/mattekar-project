#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Internationalization/Text.h"

namespace AcCore
{
	struct FRegionCalendar;
}

/** Dereth's date and hour as retail's map names them, each part empty while unknown (#10340). */
struct FAcMapDerethTime
{
	/** "Morntide-and-Half" */
	FString Hour;
	/** "Leafdawning 13" */
	FString Day;
	/** "112 P.Y." */
	FString Year;
};

namespace AcMapDerethTime
{
	/** The date at the server's clock; empty without a calendar. */
	FAcMapDerethTime Read(const AcCore::FRegionCalendar* Calendar, double GameTime);

	/** What a line may say of it, the longest first: all of it, without the year, the day alone. */
	TArray<FText> Lines(const FAcMapDerethTime& Time);
}
