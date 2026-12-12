#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "UObject/NameTypes.h"

/**
 * #7798: what the Magic window's Components tab lists. The player filters it (All, In inventory, Desired) and
 * sorts it (by name, most carried, most desired); both choices are saved in the character's layout profile as the
 * `Magic` entry's options `component_filter` and `component_sort` (docs/ui/layout-profile-format.md), the default
 * written as no option.
 */
namespace AcMagicComponentView
{
	enum class EFilter : uint8 { All, Carried, Desired };
	enum class ESort : uint8 { Name, Carried, Desired };

	inline constexpr const TCHAR* FilterOptionKey = TEXT("component_filter");
	inline constexpr const TCHAR* SortOptionKey = TEXT("component_sort");
	/** The payload key of the empty list's "Show all components". */
	inline const FName ShowAllActionKey(TEXT("ShowAllComponents"));

	struct FEntry
	{
		uint32 Id = 0;
		FString Name;
		int64 Carried = 0;
		int32 Desired = 0;
	};

	/**
	 * Keep the entries Filter shows, in Sort's order: by name, or by the count, most first, then by name. Ties by name
	 * ignore case, then go by id, so the order never depends on the order the entries came in.
	 */
	void Arrange(TArray<FEntry>& InOutEntries, EFilter Filter, ESort Sort);

	/** The saved option value: empty for the default (All, Name), which saves as no option. */
	FString FilterValue(EFilter Filter);
	FString SortValue(ESort Sort);
	/** A saved value back; an absent or unknown one (a later build's) is the default. Case is ignored. */
	EFilter ParseFilter(const FString& Value);
	ESort ParseSort(const FString& Value);
}
