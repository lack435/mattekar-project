#if WITH_DEV_AUTOMATION_TESTS

#include "AcEnvPanelRetailLayout.h"
#include "AcHousingModel.h"
#include "AcOriginalViewUiAppearance.h"
#include "AcRetailSalvagePage.h"
#include "AcRetailSlumlordPage.h"
#include "AcRetailUiDomain.h"
#include "AcUiModelTestAccess.h"
#include "Math/IntRect.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailEnvStagingPageTest,
	"Mattekar.UI.OriginalView.RetailUiHost.EnvPanel.Staging",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailEnvStagingPageTest::RunTest(const FString&)
{
	TestTrue(TEXT("Salvage is routed to the retail host"), UAcRetailUiDomain::HostsPanel(TEXT("CraftingSalvage")));
	TestTrue(TEXT("Slumlord is routed to the retail host"), UAcRetailUiDomain::HostsPanel(TEXT("HousingContext")));
	const TSharedRef<const IAcOriginalViewUiAppearance> Appearance = IAcOriginalViewUiAppearance::GetRetail();
	if (&Appearance.Get() == &IAcOriginalViewUiAppearance::GetDefault().Get())
	{
		AddWarning(TEXT("Player DATs are needed to exercise the two installed staging layouts"));
		return true;
	}
	const TSharedPtr<IAcOriginalViewRetailWindow> Window =
		Appearance->CreateRetailWindow(AcEnvPanelRetail::LayoutId, AcEnvPanelRetail::RootKey);
	if (!TestTrue(TEXT("The installed environment layout builds"), Window.IsValid()))
	{
		return false;
	}
	Window->SetVisible(AcEnvPanelRetail::RootKey, true);
	for (const uint32 Page : AcEnvPanelRetail::Pages)
	{
		Window->SetVisible(Page, Page == AcEnvPanelRetail::SalvagePage);
	}

	UAcCraftingDomain* Crafting = FAcUiModelTestAccess::MakeCraftingDomain();
	FAcUiModelTestAccess::SetCraftingSession(*Crafting->GetModel());
	FAcRetailSalvagePage Salvage;
	Salvage.Sync(*Window, *Crafting, 0);
	FIntRect Strip{0, 0, 0, 0};
	FIntRect Control{0, 0, 0, 0};
	if (TestTrue(TEXT("The salvage strip and submit control are laid out together"),
		Window->FindElementRect(AcSalvageRetail::ItemList, Strip) &&
		Window->FindElementRect(AcSalvageRetail::SubmitButton, Control) && Strip.Max.X <= Control.Min.X))
	{
		Window->MovePointer(Control.Min + FIntPoint(1, 1));
		Window->PressPointer(0.0);
		TestEqual(TEXT("An empty salvage cannot be submitted through its ghosted control"), Window->ReleasePointer(), 0u);
	}
	Salvage.HandleButton(AcSalvageRetail::CloseButton, *Crafting);
	TestFalse(TEXT("Closing salvage closes the staging session"), Crafting->GetModel()->IsSessionOpen());

	Window->SetVisible(AcEnvPanelRetail::SalvagePage, false);
	Window->SetVisible(AcEnvPanelRetail::SlumlordPage, true);
	UAcHousingDomain* Housing = FAcUiModelTestAccess::MakeHousingDomain();
	FAcUiModelTestAccess::SetHousingProfile(*Housing->GetModel(), 1u, 1u, true, 0u, 1u,
		{{273, 300000, 0, TEXT("Pyreal"), TEXT("Pyreals")},
		 {11710, 1, 0, TEXT("Writ of Refuge"), TEXT("Writs of Refuge")},
		 {11366, 1, 0, TEXT("Littoral Siraluun Claw"), TEXT("Littoral Siraluun Claws")}},
		{{273, 30000, 0, TEXT("Pyreal"), TEXT("Pyreals")}});
	FAcRetailSlumlordPage Slumlord;
	Slumlord.Sync(*Window, *Housing, 0);
	TestTrue(TEXT("The cottage price lays out a second line inside the Buy requirements"),
		Window->MoveWrappedTextCaret(AcSlumlordRetail::Buy.RequirementsId, 0, 1).Get(0) > 0);
	if (TestTrue(TEXT("The buy strip is positioned below the two tabs"),
		Window->FindElementRect(AcSlumlordRetail::Buy.ListId, Strip) &&
		Window->FindElementRect(AcSlumlordRetail::Maintenance.TabId, Control) && Strip.Min.Y > Control.Max.Y))
	{
		const FIntPoint FirstSlot = Strip.Min + FIntPoint(1, 1);
		uint32 ListId = 0;
		int32 Index = INDEX_NONE;
		TestTrue(TEXT("The initial tab hits the Buy strip"),
			Window->FindItemSlotAt(FirstSlot, ListId, Index) && ListId == AcSlumlordRetail::Buy.ListId && Index == 0);
		Window->RegisterTabButton(AcSlumlordRetail::Maintenance.TabId);
		Window->MovePointer(Control.Min + FIntPoint(1, 1));
		TestEqual(TEXT("Press captures the Maintenance tab"), Window->PressPointer(0.0), AcSlumlordRetail::Maintenance.TabId);
		TestTrue(TEXT("The buy strip still takes input while Maintenance is held"),
			Window->FindItemSlotAt(FirstSlot, ListId, Index) && ListId == AcSlumlordRetail::Buy.ListId);
		const uint32 Clicked = Window->ReleasePointer();
		TestEqual(TEXT("Release clicks the Maintenance tab"), Clicked, AcSlumlordRetail::Maintenance.TabId);
		Slumlord.HandleButton(Clicked, *Housing);
		Slumlord.Sync(*Window, *Housing, 0);
		TestFalse(TEXT("The short rent stays on one line inside the Maintenance requirements"),
			Window->MoveWrappedTextCaret(AcSlumlordRetail::Maintenance.RequirementsId, 0, 1).IsSet());
		TestTrue(TEXT("Selecting Maintenance switches which item strip takes the hit"),
			Window->FindItemSlotAt(FirstSlot, ListId, Index) && ListId == AcSlumlordRetail::Maintenance.ListId && Index == 0);
		TestFalse(TEXT("Maintenance cannot stage a payment for an unowned house"),
			Slumlord.IsOnEligibleList(*Window, *Housing, FirstSlot));
	}
	Slumlord.HandleButton(AcSlumlordRetail::CloseButton, *Housing);
	TestFalse(TEXT("Closing the page dismisses the matching marker profile"), Housing->IsContextPresented());
	return true;
}

#endif
