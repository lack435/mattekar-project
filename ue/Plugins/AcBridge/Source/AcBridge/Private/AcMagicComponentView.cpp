#include "AcMagicComponentView.h"

namespace AcMagicComponentView
{
	static const TCHAR* const GCarriedValue = TEXT("carried");
	static const TCHAR* const GDesiredValue = TEXT("desired");

	static bool ComesFirst(const FEntry& A, const FEntry& B, ESort Sort)
	{
		if (Sort == ESort::Carried && A.Carried != B.Carried)
		{
			return A.Carried > B.Carried;
		}
		if (Sort == ESort::Desired && A.Desired != B.Desired)
		{
			return A.Desired > B.Desired;
		}
		const int32 ByName = A.Name.Compare(B.Name, ESearchCase::IgnoreCase);
		if (ByName != 0)
		{
			return ByName < 0;
		}
		return A.Id < B.Id;
	}

	void Arrange(TArray<FEntry>& InOutEntries, EFilter Filter, ESort Sort)
	{
		if (Filter == EFilter::Carried)
		{
			InOutEntries.RemoveAll([](const FEntry& Entry) { return Entry.Carried <= 0; });
		}
		else if (Filter == EFilter::Desired)
		{
			InOutEntries.RemoveAll([](const FEntry& Entry) { return Entry.Desired <= 0; });
		}
		InOutEntries.Sort([Sort](const FEntry& A, const FEntry& B) { return ComesFirst(A, B, Sort); });
	}

	FString FilterValue(EFilter Filter)
	{
		switch (Filter)
		{
		case EFilter::Carried:
			return GCarriedValue;
		case EFilter::Desired:
			return GDesiredValue;
		default:
			return FString();
		}
	}

	FString SortValue(ESort Sort)
	{
		switch (Sort)
		{
		case ESort::Carried:
			return GCarriedValue;
		case ESort::Desired:
			return GDesiredValue;
		default:
			return FString();
		}
	}

	EFilter ParseFilter(const FString& Value)
	{
		if (Value.Equals(GCarriedValue, ESearchCase::IgnoreCase))
		{
			return EFilter::Carried;
		}
		if (Value.Equals(GDesiredValue, ESearchCase::IgnoreCase))
		{
			return EFilter::Desired;
		}
		return EFilter::All;
	}

	ESort ParseSort(const FString& Value)
	{
		if (Value.Equals(GCarriedValue, ESearchCase::IgnoreCase))
		{
			return ESort::Carried;
		}
		if (Value.Equals(GDesiredValue, ESearchCase::IgnoreCase))
		{
			return ESort::Desired;
		}
		return ESort::Name;
	}
}
