#include "AcProjectLinks.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcPreWorldScreenTestFixture.h"
#include "AcTooltipWidget.h"
#include "Kit/AcUiButton.h"
#include "Util/AcConsoleVariableOverride.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Overlay.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

// #9991: Mattekar's own website and Discord on the server list and character select.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcProjectLinksTest, "Mattekar.UI.PreWorld.ProjectLinks",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcProjectLinksTest::RunTest(const FString&)
{
	using namespace AcPreWorldScreenTests;
	TArray<FString> Opened;
	AcWebLink::SetOpenerForTests([&Opened](const FString& Url) { Opened.Add(Url); });
	ON_SCOPE_EXIT { AcWebLink::SetOpenerForTests(nullptr); };

	UWidgetTree* Tree = NewObject<UWidgetTree>();
	UOverlay* Layer = Tree->ConstructWidget<UOverlay>();
	UAcProjectLinks* Links = NewObject<UAcProjectLinks>();
	Links->Build(*Tree, *Layer, TEXT("Test"));
	Links->GetWebsite().OnPayloadClicked().Broadcast(Links->GetWebsite(), FAcUiPayload());
	Links->GetDiscord().OnPayloadClicked().Broadcast(Links->GetDiscord(), FAcUiPayload());
	TestEqual(TEXT("each opens its own address"), FString::Join(Opened, TEXT(" ")),
		FString(TEXT("https://mattekar.ac https://discord.gg/SmaZvU62Pd")));
	AcWebLink::Open(TEXT("file:///C:/Windows/notepad.exe"));
	TestEqual(TEXT("nothing but a web address is opened"), Opened.Num(), 2);
	for (const UAcUiButton* Link : {&Links->GetWebsite(), &Links->GetDiscord()})
	{
		TestTrue(TEXT("it takes the keyboard and the pad"), Link->IsShellFocusable());
		TestTrue(TEXT("its tooltip says whose it is"), UAcTooltipWidget::GetText(Link).ToString().Contains(TEXT("Mattekar")));
	}

	ExpectNoPlayerFocus(*this);
	FAcConsoleVariableOverride Switch;
	Switch.Apply(TEXT("ac.CharacterScreens"), TEXT("0"));
	ON_SCOPE_EXIT { Switch.Restore(); };
	FHudLayoutTestViewport Viewport;
	UAcPreWorldScreen* Old = MakeScreen(*this, Viewport);
	TestNull(TEXT("the old screen has none"), Find<UWidget>(*Old, TEXT("PreWorldProjectLinks")));
	Old->RemoveFromParent();
	Switch.Apply(TEXT("ac.CharacterScreens"), TEXT("1"));
	UAcPreWorldScreen* Screen = MakeScreen(*this, Viewport);
	ON_SCOPE_EXIT { Screen->RemoveFromParent(); };
	UAcPreWorldDomain* Domain = FAcUiModelTestAccess::MakePreWorldDomain();
	PublishRoster(*Domain->GetModel());
	Screen->SetPreWorldDomain(Domain);
	const auto AreShown = [Screen]()
	{
		for (const UWidget* At = Find<UWidget>(*Screen, TEXT("PreWorldProjectLinks")); At; At = At->GetParent())
		{
			if (At->GetVisibility() == ESlateVisibility::Collapsed || At->GetVisibility() == ESlateVisibility::Hidden)
			{
				return false;
			}
		}
		return true;
	};
	TestTrue(TEXT("character select has them"), Find<UWidget>(*Screen, TEXT("PreWorldProjectLinks")) && AreShown());
	OpenCreation(*Domain->GetModel());
	TestFalse(TEXT("the creator does not"), AreShown());
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
