#include "AcTavernPresentation.h"

const FAcTavernPart* UAcTavernPresentation::FindPart(bool bExterior, const FVector& Center) const
{
	return Parts.FindByPredicate([bExterior, &Center](const FAcTavernPart& Part)
	{
		return Part.bExterior == bExterior && (bExterior || Part.Center.Equals(Center, 3.0));
	});
}
