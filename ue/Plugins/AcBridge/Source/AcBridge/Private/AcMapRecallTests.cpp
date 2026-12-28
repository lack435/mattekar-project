#include "AcMapRecall.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcGamepadWindow.h"
#include "AcHousingModel.h"
#include "AcSocialModel.h"

#include "AcMapWindowTestHelpers.h"

// #10120: the Map's Recall list offers only what can apply to the character, asks for the one chosen once, and closes the Map
// when it was sent.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMapRecallTest, "Mattekar.UI.Map.Recall",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMapRecallTest::RunTest(const FString&)
{
	using namespace AcMapWindowTests;
	UAcHousingModel* Housing = NewObject<UAcHousingModel>();
	UAcSocialModel* Social = NewObject<UAcSocialModel>();
	const TArray<EAcMapRecall> Always{EAcMapRecall::Lifestone, EAcMapRecall::Marketplace};
	TestTrue(TEXT("with nothing known, the two anyone has"), AcMapRecall::Find(nullptr, nullptr) == Always &&
		AcMapRecall::Find(Housing, Social) == Always);
	FAcUiModelTestAccess::SetHousing(*Housing, false, 0, 0u, 0u, {}, {});
	TestTrue(TEXT("no house, no recall to one"), AcMapRecall::Find(Housing, Social) == Always);
	FAcUiModelTestAccess::SetHousing(*Housing, true, 1, 0xA9B40001u, 0u, {}, {});
	TestTrue(TEXT("a house adds its own"), AcMapRecall::Find(Housing, Social) ==
		TArray<EAcMapRecall>({EAcMapRecall::Lifestone, EAcMapRecall::Marketplace, EAcMapRecall::Property}));
	FAcAllegianceMemberValue Monarch;
	Monarch.ObjectId = 0x50000002;
	Monarch.Name = TEXT("Monarch");
	FAcUiModelTestAccess::SetSocialAllegiance(*Social, 0x50000001u, TEXT("Allegiance"), Monarch, Monarch, {});
	const TArray<EAcMapRecall> All = AcMapRecall::Find(Housing, Social);
	TestTrue(TEXT("an allegiance its residence and hometown"), All.Num() == 5 &&
		All[3] == EAcMapRecall::AllegianceResidence && All[4] == EAcMapRecall::AllegianceHometown);
	const TPair<EAcMapRecall, const TCHAR*> Commands[] = {
		{EAcMapRecall::Lifestone, TEXT("/lifestone")},
		{EAcMapRecall::Marketplace, TEXT("/marketplace")},
		{EAcMapRecall::Property, TEXT("/house recall")},
		{EAcMapRecall::AllegianceResidence, TEXT("/house mansion_recall")},
		{EAcMapRecall::AllegianceHometown, TEXT("/allegiance hometown")},
	};
	for (const TPair<EAcMapRecall, const TCHAR*>& Each : Commands)
	{
		TestEqual(TEXT("a recall sends the command a player types for it"), AcMapRecall::MakeCommand(Each.Key), FString(Each.Value));
	}

	FOpenMap Open;
	if (!Open.Open(*this))
	{
		return false;
	}
	UAcUiContextMenu* Menu = Open.Find<UAcUiContextMenu>(TEXT("MapRecallMenu"));
	if (!TestNotNull(TEXT("the list is built"), Menu))
	{
		return false;
	}
	Open.Click(TEXT("MapRecall"));
	TestFalse(TEXT("with nothing to offer it stays shut"), Menu->IsOpen());
	Open.Map->SetRecalls(Always);
	TestFalse(TEXT("what is not offered can't be asked for"), Open.Map->RequestRecall(EAcMapRecall::Property));
	Open.Click(TEXT("MapRecall"));
	TestTrue(TEXT("the button opens it"), Menu->IsOpen() && Menu->GetItemCount() == 2);
	TestFalse(TEXT("which recalls nobody yet"), Open.Map->ConsumeRecallRequest().IsSet());
	Open.Click(TEXT("MapRecall"));
	TestFalse(TEXT("and shuts it"), Menu->IsOpen());

	FAcGamepadWindow Offer;
	Open.Window->DescribeForGamepad(Offer);
	if (TestTrue(TEXT("a gamepad has it too"), Offer.Other && Offer.OtherLabel.ToString() == TEXT("Recall")))
	{
		Offer.Other();
	}
	TestTrue(TEXT("which opens the same list"), Menu->IsOpen());
	Menu->GetItemButton(1)->OnClicked.Broadcast();
	TestFalse(TEXT("a choice shuts it"), Menu->IsOpen());
	const TOptional<EAcMapRecall> Asked = Open.Map->ConsumeRecallRequest();
	TestTrue(TEXT("and asks for that recall"), Asked && *Asked == EAcMapRecall::Marketplace);
	TestFalse(TEXT("once"), Open.Map->ConsumeRecallRequest().IsSet());

	Open.Map->RequestRecall(EAcMapRecall::Lifestone);
	Open.Map->SetRecalls({});
	TestFalse(TEXT("out of the world nothing is sent later"), Open.Map->ConsumeRecallRequest().IsSet());

	Open.Map->FinishRecall(false);
	TestTrue(TEXT("not sent, the Map stays and says so"), Open.Map->GetMapWindow() && Open.Map->IsMarkerPlayerMessageWarning());
	Open.Map->FinishRecall(true);
	TestNull(TEXT("sent, it closes"), Open.Map->GetMapWindow());
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
