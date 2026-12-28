#include "AcMapRecall.h"

#include "AcHousingModel.h"
#include "AcSocialModel.h"

#define LOCTEXT_NAMESPACE "MattekarMap"

TArray<EAcMapRecall> AcMapRecall::Find(const UAcHousingModel* Housing, const UAcSocialModel* Social)
{
	TArray<EAcMapRecall> Recalls{EAcMapRecall::Lifestone, EAcMapRecall::Marketplace};
	if (Housing && Housing->IsValid() && Housing->HasHouse())
	{
		Recalls.Add(EAcMapRecall::Property);
	}
	if (Social && Social->IsAllegianceValid() && Social->IsInAllegiance())
	{
		// Whether the monarch has a residence, or the allegiance a hometown, only the server knows.
		Recalls.Append({EAcMapRecall::AllegianceResidence, EAcMapRecall::AllegianceHometown});
	}
	return Recalls;
}

FString AcMapRecall::MakeCommand(EAcMapRecall Recall)
{
	switch (Recall)
	{
	case EAcMapRecall::Lifestone:
		return TEXT("/lifestone");
	case EAcMapRecall::Marketplace:
		return TEXT("/marketplace");
	case EAcMapRecall::Property:
		return TEXT("/house recall");
	case EAcMapRecall::AllegianceResidence:
		return TEXT("/house mansion_recall");
	case EAcMapRecall::AllegianceHometown:
		return TEXT("/allegiance hometown");
	}
	return FString();
}

FText AcMapRecall::GetLabel(EAcMapRecall Recall)
{
	switch (Recall)
	{
	case EAcMapRecall::Lifestone:
		return LOCTEXT("RecallLifestone", "Lifestone");
	case EAcMapRecall::Marketplace:
		return LOCTEXT("RecallMarketplace", "Marketplace");
	case EAcMapRecall::Property:
		return LOCTEXT("RecallProperty", "Property");
	case EAcMapRecall::AllegianceResidence:
		return LOCTEXT("RecallResidence", "Allegiance Residence");
	case EAcMapRecall::AllegianceHometown:
		return LOCTEXT("RecallHometown", "Allegiance Hometown");
	}
	return FText::GetEmpty();
}

#undef LOCTEXT_NAMESPACE
