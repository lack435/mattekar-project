#include "AcAudioDomain.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcHudLayoutTestViewport.h"
#include "AcMagicWidget.h"
#include "AcUiWindowManager.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiSlider.h"
#include "Kit/AcUiTabStrip.h"

#include "Blueprint/WidgetTree.h"
#include "Components/VerticalBox.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInterfaceAudioCatalogTest,
	"Mattekar.Audio.InterfaceCatalog.NativeBindings",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInterfaceAudioCatalogTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	struct FExpected
	{
		EAcInterfaceSoundCue Cue;
		uint32 Did;
	};
	const FExpected Expected[] = {
		{EAcInterfaceSoundCue::TeleportEnter, 0x0a000246u},
		{EAcInterfaceSoundCue::TeleportExit, 0x0a000245u},
		{EAcInterfaceSoundCue::DialogQuery, 0x0a00008fu},
		{EAcInterfaceSoundCue::GeneralError, 0x0a00008eu},
		{EAcInterfaceSoundCue::TransientMessage, 0x0a0003b2u},
		{EAcInterfaceSoundCue::InventoryPickup, 0x0a0003aeu},
		{EAcInterfaceSoundCue::InventoryDrop, 0x0a0003b0u},
		{EAcInterfaceSoundCue::InventoryInvalidDrop, 0x0a0003b2u},
		{EAcInterfaceSoundCue::ButtonPress, 0x0a0003b3u},
		{EAcInterfaceSoundCue::SliderRelease, 0x0a0003b3u},
	};
	TSet<uint32> UniqueDids;
	for (const FExpected& Entry : Expected)
	{
		const uint32 Actual = UAcAudioDomain::GetInterfaceSoundDid(Entry.Cue);
		TestEqual(TEXT("catalog cue resolves frozen DID"), Actual, Entry.Did);
		UniqueDids.Add(Actual);
	}
	TestEqual(TEXT("ten native bindings"), static_cast<int32>(UE_ARRAY_COUNT(Expected)), 10);
	TestEqual(TEXT("enum count matches bindings"),
		static_cast<int32>(EAcInterfaceSoundCue::Count), static_cast<int32>(UE_ARRAY_COUNT(Expected)));
	TestEqual(TEXT("eight unique retail waves"), UniqueDids.Num(), 8);
	TestEqual(TEXT("invalid enum fails closed"),
		UAcAudioDomain::GetInterfaceSoundDid(static_cast<EAcInterfaceSoundCue>(255)), 0u);
	return true;
}

// #2424: a shown panel no longer walks its tree each tick to find new controls. A kit button or
// slider the panel adds after it was constructed, and a segment its tab strip gains, carry their
// interface cue as soon as they are built, with no tick of the panel in between.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInterfaceAudioLateKitControlsTest,
	"Mattekar.UI.Kit.InterfaceAudio.LateControlsBindThemselves",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInterfaceAudioLateKitControlsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UAcAudioDomain* Audio = NewObject<UAcAudioDomain>(GetTransientPackage());
	UAcAudioDomain::SetInterfaceAudioForTesting(Audio);
	ON_SCOPE_EXIT { UAcAudioDomain::SetInterfaceAudioForTesting(nullptr); };

	FHudLayoutTestViewport Viewport;
	UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
	UAcMagicWidget* Magic = CreateWidget<UAcMagicWidget>(Viewport.World, UAcMagicWidget::StaticClass());
	if (!TestNotNull(TEXT("the magic window is created"), Magic))
	{
		return false;
	}
	ON_SCOPE_EXIT { Magic->RemoveFromParent(); };
	WindowManager->Present(Magic);
	Magic->SetMagicOpen(true);
	// A built box of the window's content: where a panel adds a row.
	UPanelWidget* Root = nullptr;
	Magic->WidgetTree->ForEachWidget([&Root](UWidget* Widget)
	{
		UVerticalBox* Box = Cast<UVerticalBox>(Widget);
		if (!Root && Box && Box->GetCachedWidget().IsValid())
		{
			Root = Box;
		}
	});
	UAcUiTabStrip* Filter = Cast<UAcUiTabStrip>(Magic->WidgetTree->FindWidget(TEXT("MagicEffectFilter")));
	if (!TestTrue(TEXT("Magic is built, with a built content box and its effect filter"),
		Magic->GetCachedWidget().IsValid() && Root && Filter))
	{
		return false;
	}

	const FName PressHandler(TEXT("HandleInterfaceButtonPressed"));
	const FName ReleaseHandler(TEXT("HandleInterfaceSliderReleased"));
	UAcUiButton* LateButton = Magic->WidgetTree->ConstructWidget<UAcUiButton>(UAcUiButton::StaticClass(),
		TEXT("LateKitButton"));
	LateButton->SetLabel(FText::FromString(TEXT("Late")));
	UAcUiSlider* LateSlider = Magic->WidgetTree->ConstructWidget<UAcUiSlider>(UAcUiSlider::StaticClass(),
		TEXT("LateKitSlider"));
	TestFalse(TEXT("a kit button not yet built has no cue"), LateButton->OnPressed.Contains(Audio, PressHandler));
	Root->AddChild(LateButton);
	Root->AddChild(LateSlider);
	TestTrue(TEXT("a kit button added to the shown panel is built"), LateButton->GetCachedWidget().IsValid());
	TestTrue(TEXT("and carries its press cue"), LateButton->OnPressed.Contains(Audio, PressHandler));
	TestTrue(TEXT("a kit slider added to the shown panel carries its release cue (mouse)"),
		LateSlider->OnMouseCaptureEnd.Contains(Audio, ReleaseHandler));
	TestTrue(TEXT("and (controller)"), LateSlider->OnControllerCaptureEnd.Contains(Audio, ReleaseHandler));

	const int32 Before = Filter->GetTabCount();
	TArray<FText> Labels;
	for (int32 Index = 0; Index <= Before; ++Index)
	{
		Labels.Add(FText::FromString(FString::Printf(TEXT("Tab %d"), Index)));
	}
	Filter->SetLabels(Labels);
	const UButton* NewSegment = Filter->GetTabButton(Before);
	TestTrue(TEXT("a segment the strip gains after construction carries its press cue"),
		NewSegment && NewSegment->OnPressed.Contains(Audio, PressHandler));

	// One binding however often a control is rebuilt (AddUnique).
	LateButton->ReleaseSlateResources(true);
	Root->RemoveChild(LateButton);
	Root->AddChild(LateButton);
	TestEqual(TEXT("a rebuilt kit button keeps one press cue"),
		LateButton->OnPressed.GetAllObjects().FilterByPredicate([Audio](const UObject* Each) { return Each == Audio; }).Num(), 1);
	return true;
}

#endif
