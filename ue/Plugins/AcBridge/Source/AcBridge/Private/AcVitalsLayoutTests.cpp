#include "AcVitalsHud.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcEditHudDomain.h"
#include "AcCore/AcUiLayoutDat.h"
#include "AcEditHudWidget.h"
#include "AcOriginalViewUiAppearance.h"
#include "AcEffectsIndicatorWidget.h"
#include "AcLayoutProfileStore.h"
#include "AcLocalSettingsScope.h"
#include "AcMagicDomain.h"
#include "AcPresentationFrame.h"
#include "AcUiHudZones.h"
#include "AcUiPanelRegistry.h"
#include "AcUiPresentation.h"
#include "AcUiWindowManager.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiConfirmation.h"
#include "Kit/AcUiContextMenu.h"
#include "Kit/AcUiStepper.h"

#include "Blueprint/WidgetTree.h"
#include "Components/GridSlot.h"
#include "Components/ProgressBar.h"
#include "Components/TextBlock.h"
#include "HAL/FileManager.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

#include "AcHudLayoutTestViewport.h"
#include "AcUiModelTestAccess.h"
#include "AcUiPointerTestWindow.h"

// #2402: the vitals' Layout option in Edit HUD (Stacked or Horizontal), the first element option. The layout profile's
// `options` member (round trip, lenient reading, copy-on-write, the default dropping the member, Reset element and the
// toolbar's Reset clearing it, a session's Cancel and Done), the vitals' row and the column under it, and the element
// menu's option stepper. Profiles live under the automation transient folder.

namespace AcVitalsLayoutTests
{
	constexpr uint32 Gid = 0x50000024u;
	const TCHAR* const Token = TEXT("v1-00000000000000f2");

	FAcLocalAccountScope Writable()
	{
		FAcLocalAccountScope Scope;
		Scope.Token = Token;
		Scope.bWritable = true;
		return Scope;
	}

	struct FRoot
	{
		FString Path = FPaths::Combine(FPaths::AutomationTransientDir(), TEXT("VitalsLayout"),
			FGuid::NewGuid().ToString(EGuidFormats::Digits));
		~FRoot() { IFileManager::Get().DeleteDirectory(*Path, false, true); }

		FString LayoutFile(const TCHAR* Name) const
		{
			return FPaths::Combine(Path, TEXT("Accounts"), Token, TEXT("Layout"), Name);
		}
		FString CharacterFile() const { return LayoutFile(*FString::Printf(TEXT("%08X.json"), Gid)); }
		FString DefaultFile() const { return LayoutFile(TEXT("default.json")); }
	};

	FString Doc(const FString& Panels)
	{
		return FString::Printf(TEXT("{\"schema\":\"mattekar.ui.layout\",\"version\":1,\"inherits\":true,\"panels\":{%s}}"),
			*Panels);
	}

	void WriteText(const FString& Path, const FString& Text)
	{
		FFileHelper::SaveStringToFile(Text, *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
	}

	FString ReadText(const FString& Path)
	{
		FString Text;
		FFileHelper::LoadFileToString(Text, *Path);
		return Text;
	}

	bool ParseText(const FString& Text, FAcLayoutDocument& OutDocument, FString& OutError)
	{
		const FTCHARToUTF8 Utf8(*Text);
		return AcLayoutProfileFormat::Parse(TArrayView<const uint8>(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length()),
			OutDocument, OutError);
	}

	/** An entry whose `options` says Layout is Value. */
	FAcLayoutEntry LayoutEntry(const TCHAR* Value)
	{
		FAcLayoutEntry Entry;
		Entry.Options->SetStringField(TEXT("layout"), Value);
		return Entry;
	}

	FString Describe(const FBox2D& Rect)
	{
		return FString::Printf(TEXT("(%.1f, %.1f)-(%.1f, %.1f)"), Rect.Min.X, Rect.Min.Y, Rect.Max.X, Rect.Max.Y);
	}

	bool Inside(const FBox2D& Rect, const FBox2D& Zone)
	{
		return Rect.Min.X >= Zone.Min.X - 0.5 && Rect.Min.Y >= Zone.Min.Y - 0.5 && Rect.Max.X <= Zone.Max.X + 0.5 &&
			Rect.Max.Y <= Zone.Max.Y + 0.5;
	}

	/** The widest numbers a vital shows, in the layout's own words, so the row is measured at its worst. */
	void ShowWidestVitals(UAcVitalsWidget& Vitals)
	{
		const bool bRow = Vitals.IsHorizontalLayout();
		for (const TCHAR* Name : {TEXT("Health"), TEXT("Stamina"), TEXT("Mana")})
		{
			if (UTextBlock* Text = Cast<UTextBlock>(Vitals.WidgetTree->FindWidget(FName(FString(Name) + TEXT("Text")))))
			{
				Text->SetText(FText::FromString(FString(Name) + (bRow ? TEXT("\n") : TEXT("  ")) + TEXT("1234 / 1234")));
			}
		}
	}

	/** A window manager with Gid's profile active under its own root, and an Edit HUD domain on it. */
	struct FMode
	{
		FHudLayoutTestViewport Viewport;
		FRoot Root;
		UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
		UAcEditHudDomain* Domain = NewObject<UAcEditHudDomain>();

		FMode()
		{
			WindowManager->GetLayoutProfiles().SetRoot(Root.Path);
			WindowManager->ActivateLayoutProfile(Writable(), Gid);
			Domain->ConnectForTesting(*WindowManager, Viewport.World, nullptr, Gid, []() { return false; });
		}

		~FMode()
		{
			Domain->Deinitialize();
			WindowManager->GetLayoutProfiles().Deactivate();
		}

		FAcLayoutProfileStore& Store() { return WindowManager->GetLayoutProfiles(); }
	};
}

// `options` is kept as read: a member this build does not know, a value it can't read, and an `options` that is not
// an object all survive a rewrite (a later build's option never costs an older one the file); the setter copies the
// entry the element followed, writes only what differs from the default and refuses an invalid key or value.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLayoutProfileElementOptionsTest,
	"Mattekar.UI.LayoutProfile.ElementOptions.RoundTripAndCopyOnWrite",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLayoutProfileElementOptionsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcVitalsLayoutTests;
	FAcLayoutDocument First;
	FString Error;
	const FString Source = Doc(TEXT(R"("Vitals":{"anchor":[0.1,0.1],"options":{"layout":"horizontal","later":true,"tone":"amber"}},"Radar":{"options":"compact"})"));
	if (!TestTrue(TEXT("a document with options parses"), ParseText(Source, First, Error)))
	{
		AddError(Error);
		return false;
	}
	TArray<uint8> Bytes;
	TestTrue(TEXT("it serializes"), AcLayoutProfileFormat::Serialize(First, TSet<FString>(), Bytes, Error));
	FAcLayoutDocument Second;
	TestTrue(TEXT("and parses again"), AcLayoutProfileFormat::Parse(Bytes, Second, Error));
	const FAcLayoutEntry* Vitals = Second.Panels.Find(TEXT("Vitals"));
	const FAcLayoutEntry* Radar = Second.Panels.Find(TEXT("Radar"));
	if (!TestTrue(TEXT("both entries survive"), Vitals && Radar))
	{
		return false;
	}
	TestEqual(TEXT("the layout reads back"), Vitals->FindOption(TEXT("layout")), FString(TEXT("horizontal")));
	TestTrue(TEXT("a member this build can't read is kept"), Vitals->Options->HasTypedField<EJson::Boolean>(TEXT("later")));
	TestEqual(TEXT("and reads as the default"), Vitals->FindOption(TEXT("later")), FString());
	TestEqual(TEXT("an unknown member is kept"), Vitals->FindOption(TEXT("tone")), FString(TEXT("amber")));
	TestTrue(TEXT("an `options` that is not an object is kept as it was"), Radar->Options->Values.Num() == 0 &&
		Radar->Extra->HasTypedField<EJson::String>(TEXT("options")));

	// Copy-on-write from the account default, writing only what differs.
	FRoot Root;
	WriteText(Root.DefaultFile(), Doc(TEXT(R"("Vitals":{"anchor":[0.2,0.1],"glow":"amber"})")));
	FAcLayoutProfileStore Store;
	Store.SetRoot(Root.Path);
	Store.Activate(Writable(), Gid);
	TestTrue(TEXT("the default layout is already so: nothing to copy"), Store.SetPanelOption(TEXT("Vitals"), TEXT("layout"), FString(), 1.0));
	TestEqual(TEXT("so the vitals still follow the account default"), Store.FindSource(TEXT("Vitals")), EAcLayoutSource::Account);
	TestTrue(TEXT("Horizontal is set"), Store.SetPanelOption(TEXT("Vitals"), TEXT("layout"), TEXT("horizontal"), 1.0));
	const FAcLayoutEntry* Own = Store.Find(TEXT("Vitals"));
	TestEqual(TEXT("the character has its own entry"), Store.FindSource(TEXT("Vitals")), EAcLayoutSource::Character);
	TestTrue(TEXT("with the place and unknown field it followed"), Own && Own->Anchor.Equals(FVector2D(0.2, 0.1)) &&
		Own->Extra->HasField(TEXT("glow")) && Own->FindOption(TEXT("layout")) == TEXT("horizontal"));
	Store.Flush();
	FAcLayoutDocument Written;
	TestTrue(TEXT("the file parses"), ParseText(ReadText(Root.CharacterFile()), Written, Error));
	TestEqual(TEXT("and says Horizontal in options"),
		Written.Panels.Contains(TEXT("Vitals")) ? Written.Panels.FindChecked(TEXT("Vitals")).FindOption(TEXT("layout")) : FString(),
		FString(TEXT("horizontal")));
	TestTrue(TEXT("as `\"options\": {\"layout\": \"horizontal\"}`"), ReadText(Root.CharacterFile()).Contains(TEXT("\"layout\": \"horizontal\"")));
	TestFalse(TEXT("a key that is not one is refused"), Store.SetPanelOption(TEXT("Vitals"), TEXT("1layout"), TEXT("stacked"), 2.0));
	TestFalse(TEXT("so is a value with a space"), Store.SetPanelOption(TEXT("Vitals"), TEXT("layout"), TEXT("side by side"), 2.0));
	TestTrue(TEXT("back to the default"), Store.SetPanelOption(TEXT("Vitals"), TEXT("layout"), FString(), 2.0));
	Own = Store.Find(TEXT("Vitals"));
	TestTrue(TEXT("drops the member, keeping the place"), Own && !Own->Options->HasField(TEXT("layout")) && Own->bHasAnchor);
	Store.Flush();
	TestFalse(TEXT("and the file has no options left"), ReadText(Root.CharacterFile()).Contains(TEXT("\"options\"")));
	FAcLayoutDocument Default;
	ParseText(ReadText(Root.DefaultFile()), Default, Error);
	TestTrue(TEXT("the account default is untouched"), Default.Panels.Contains(TEXT("Vitals")) &&
		Default.Panels.FindChecked(TEXT("Vitals")).Options->Values.Num() == 0);
	Store.Deactivate();
	return true;
}

// Reset element and the toolbar's Reset drop the options with the rest of the look, keeping Chat's tabs and a field
// this build does not know; an entry holding only an option has something to reset.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLayoutProfileElementOptionsResetTest,
	"Mattekar.UI.LayoutProfile.ElementOptions.ResetClearsThem",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLayoutProfileElementOptionsResetTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcVitalsLayoutTests;
	FRoot Root;
	FAcLayoutProfileStore Store;
	Store.SetRoot(Root.Path);
	Store.Activate(Writable(), Gid);
	TestFalse(TEXT("nothing to reset at first"), Store.CanResetPanelElement(TEXT("Vitals")));
	Store.SetPanelOption(TEXT("Vitals"), TEXT("layout"), TEXT("horizontal"), 1.0);
	TestTrue(TEXT("an option alone is something to reset"), Store.CanResetPanelElement(TEXT("Vitals")));
	TestTrue(TEXT("Reset element"), Store.ResetPanelElement(TEXT("Vitals"), 2.0));
	TestNull(TEXT("drops the entry, option and all"), Store.Find(TEXT("Vitals")));
	// An entry kept for Chat's tabs keeps them and loses its options.
	FAcLayoutChatTab Main;
	Main.Id = TEXT("Main");
	Main.Name = TEXT("Chat");
	Main.Filters = {TEXT("chat")};
	Store.SetChatTabs({Main}, 3.0);
	Store.SetPanelOption(TEXT("Chat"), TEXT("density"), TEXT("compact"), 3.0);
	TestTrue(TEXT("Chat resets"), Store.ResetPanelElement(TEXT("Chat"), 3.0));
	const FAcLayoutEntry* Chat = Store.Find(TEXT("Chat"));
	TestTrue(TEXT("keeping its tabs, losing its option"), Chat && Chat->bHasChatTabs && Chat->Options->Values.Num() == 0);
	// The toolbar's Reset.
	Store.SetPanelOption(TEXT("Vitals"), TEXT("layout"), TEXT("horizontal"), 4.0);
	TestTrue(TEXT("Reset changes the horizontal vitals"), Store.ResetPlacements({TEXT("Vitals")}, 4.0));
	const FAcLayoutEntry* Vitals = Store.Find(TEXT("Vitals"));
	TestTrue(TEXT("back to the default layout"), !Vitals || Vitals->FindOption(TEXT("layout")).IsEmpty());
	Store.Deactivate();

	// A field a later build wrote beside the option is not the element's place or look: Reset element keeps it.
	FRoot Later;
	WriteText(Later.CharacterFile(), Doc(TEXT(R"("Vitals":{"anchor":[0.3,0.2],"options":{"layout":"horizontal"},"glow":"amber"})")));
	FAcLayoutProfileStore LaterStore;
	LaterStore.SetRoot(Later.Path);
	LaterStore.Activate(Writable(), Gid);
	TestTrue(TEXT("Reset element"), LaterStore.ResetPanelElement(TEXT("Vitals"), 5.0));
	const FAcLayoutEntry* Kept = LaterStore.Find(TEXT("Vitals"));
	TestTrue(TEXT("keeps the unknown field, losing the place and the option"), Kept && Kept->Extra->HasField(TEXT("glow")) &&
		!Kept->bHasAnchor && Kept->Options->Values.Num() == 0);
	TestFalse(TEXT("then nothing is left to reset"), LaterStore.CanResetPanelElement(TEXT("Vitals")));
	LaterStore.Flush();
	TestTrue(TEXT("and the file still has it"), ReadText(Later.CharacterFile()).Contains(TEXT("\"glow\"")) &&
		!ReadText(Later.CharacterFile()).Contains(TEXT("\"options\"")));
	LaterStore.Deactivate();

	// Kept, it follows the account default by a copy of its place and look: an account default with the row keeps the
	// row through the reset.
	FRoot Inherit;
	WriteText(Inherit.DefaultFile(), Doc(TEXT(R"("Vitals":{"anchor":[0.6,0.5],"options":{"layout":"horizontal"}})")));
	WriteText(Inherit.CharacterFile(), Doc(TEXT(R"("Vitals":{"anchor":[0.3,0.2],"glow":"amber"})")));
	FAcLayoutProfileStore InheritStore;
	InheritStore.SetRoot(Inherit.Path);
	InheritStore.Activate(Writable(), Gid);
	TestEqual(TEXT("the vitals would reset to the account default"), InheritStore.FindResetSource(TEXT("Vitals")),
		EAcLayoutSource::Account);
	TestTrue(TEXT("Reset element"), InheritStore.ResetPanelElement(TEXT("Vitals"), 6.0));
	const FAcLayoutEntry* Followed = InheritStore.Find(TEXT("Vitals"));
	TestTrue(TEXT("keeps the unknown field and takes the account default's place and row"), Followed &&
		Followed->Extra->HasField(TEXT("glow")) && Followed->Anchor.Equals(FVector2D(0.6, 0.5)) &&
		Followed->FindOption(TEXT("layout")) == TEXT("horizontal"));
	TestFalse(TEXT("then nothing is left to reset"), InheritStore.CanResetPanelElement(TEXT("Vitals")));
	InheritStore.Deactivate();
	return true;
}

// The vitals read their Layout from the entry: Horizontal ignoring case, anything else (absent, unknown, not a string)
// Stacked; the zones follow the native row.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcVitalsLayoutChoiceTest,
	"Mattekar.UI.Vitals.Layout.UnknownValueIsStacked",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewVitalsLayoutTest,
	"Mattekar.UI.Vitals.OriginalView.DescriptorOrderKeepsModelAndInput",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewVitalsLayoutTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FHudLayoutTestViewport Viewport;
	UAcUiWindowManager* Manager = NewObject<UAcUiWindowManager>();
	UAcVitalsWidget* Vitals = CreateWidget<UAcVitalsWidget>(Viewport.World, UAcVitalsWidget::StaticClass());
	if (!TestNotNull(TEXT("Vitals was created"), Vitals))
	{
		return false;
	}
	ON_SCOPE_EXIT { Vitals->RemoveFromParent(); };
	Manager->Present(Vitals);
	UProgressBar* Health = Vitals->HealthBar.Get();
	UWidget* HealthCell = Vitals->WidgetTree->FindWidget(TEXT("HealthCell"));
	const UGridSlot* HealthSlot = HealthCell ? Cast<UGridSlot>(HealthCell->Slot) : nullptr;
	if (!TestTrue(TEXT("The native health controls exist"), Health && HealthSlot))
	{
		return false;
	}
	FAcUiVitals Snapshot;
	Snapshot.bValid = true;
	Snapshot.HealthCurrent = 2;
	Snapshot.HealthMax = 5;
	Vitals->ApplyVitals(Snapshot);

	AcCore::FUiLayoutDat Layout;
	AcCore::FUiLayoutElement& Root = Layout.Elements.emplace_back();
	Root.Key = 0x100005F9u;
	const uint32 MeterKeys[] = {0x100000E6u, 0x100000ECu, 0x100000EEu};
	const int32 MeterPositions[] = {100, 0, 50};
	for (int32 Index = 0; Index < 3; ++Index)
	{
		AcCore::FUiLayoutElement& Meter = Root.Children.emplace_back();
		Meter.Key = MeterKeys[Index];
		Meter.Type = 7;
		Meter.Y = MeterPositions[Index];
	}
	FAcLayoutEntry Appearance;
	Appearance.bHasVisible = true;
	Appearance.bVisible = false;
	Appearance.bHasScale = true;
	Appearance.Scale = 1.25;
	Appearance.bHasOpacity = true;
	Appearance.Opacity = 0.5;
	Vitals->ApplyElementLook(&Appearance);
	Vitals->UpdateOriginalViewLayout(&Layout, IAcOriginalViewUiAppearance::GetDefault());
	TestEqual(TEXT("Health follows the descriptor's relative position"), HealthSlot->GetColumn(), 2);
	TestTrue(TEXT("The preview uses vertical fill"), Health->GetBarFillType() == EProgressBarFillType::BottomToTop);
	TestEqual(TEXT("Health still uses the authoritative snapshot"), Health->GetPercent(), 0.4f);
	TestTrue(TEXT("Health control passes the pointer through"), Health->GetVisibility() == ESlateVisibility::HitTestInvisible);
	TestFalse(TEXT("The preview follows the HUD lock"), Vitals->IsLayoutInteractionAlwaysEnabled());
	TestTrue(TEXT("The preview keeps the profile's hidden state"), Vitals->IsElementHidden());
	TestEqual(TEXT("The preview keeps the profile's scale"), Vitals->GetElementScale(), 1.25);
	TestEqual(TEXT("The preview keeps the profile's opacity"), Vitals->GetElementOpacity(), 0.5);

	Vitals->UpdateOriginalViewLayout(nullptr, nullptr);
	TestEqual(TEXT("Native layout resumes"), HealthSlot->GetColumn(), 0);
	TestTrue(TEXT("Native fill resumes"), Health->GetBarFillType() == EProgressBarFillType::LeftToRight);
	TestEqual(TEXT("The snapshot survives returning"), Health->GetPercent(), 0.4f);
	return true;
}

bool FAcVitalsLayoutChoiceTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcVitalsLayoutTests;
	FHudLayoutTestViewport Viewport;
	UAcUiWindowManager* Manager = NewObject<UAcUiWindowManager>();
	UAcVitalsWidget* Vitals = CreateWidget<UAcVitalsWidget>(Viewport.World, UAcVitalsWidget::StaticClass());
	if (!TestNotNull(TEXT("the vitals are created"), Vitals))
	{
		return false;
	}
	ON_SCOPE_EXIT { Vitals->RemoveFromParent(); };
	Manager->Present(Vitals);
	TArray<FAcHudElementOption> Options;
	Vitals->GetElementOptions(Options);
	TestTrue(TEXT("the vitals offer Layout first: Stacked first (the default), then Horizontal"), Options.Num() == 2 &&
		Options[0].Key == TEXT("layout") && Options[0].Choices.Num() == 2 && Options[0].Choices[0].Value == TEXT("stacked") &&
		Options[0].Choices[1].Value == TEXT("horizontal") && Options[0].Caption.ToString() == TEXT("Layout"));
	TestFalse(TEXT("no entry: Stacked"), Vitals->IsHorizontalLayout());
	const FAcLayoutEntry Horizontal = LayoutEntry(TEXT("Horizontal"));
	Vitals->ApplyLayoutEntry(&Horizontal);
	TestTrue(TEXT("Horizontal, whatever its case"), Vitals->IsHorizontalLayout());
	TestTrue(TEXT("and the column follows the row"), Manager->GetHudZoneOptions().bVitalsHorizontal);
	for (const TCHAR* Unknown : {TEXT("diagonal"), TEXT(""), TEXT("stacked")})
	{
		const FAcLayoutEntry Entry = LayoutEntry(Unknown);
		Vitals->ApplyLayoutEntry(&Entry);
		TestFalse(FString::Printf(TEXT("\"%s\" is Stacked"), Unknown), Vitals->IsHorizontalLayout());
		TestFalse(TEXT("and so is the column"), Manager->GetHudZoneOptions().bVitalsHorizontal);
	}
	FAcLayoutEntry NotAString;
	NotAString.Options->SetBoolField(TEXT("layout"), true);
	Vitals->ApplyLayoutEntry(&Horizontal);
	Vitals->ApplyLayoutEntry(&NotAString);
	TestFalse(TEXT("a value that is not a string is Stacked"), Vitals->IsHorizontalLayout());
	Vitals->ApplyLayoutEntry(&Horizontal);
	Vitals->ApplyLayoutEntry(nullptr);
	TestFalse(TEXT("no entry again: Stacked"), Vitals->IsHorizontalLayout());
	Vitals->ApplyLayoutEntry(&Horizontal);
	Vitals->RemoveFromParent();
	TestFalse(TEXT("gone, the column follows the stacked vitals"), Manager->GetHudZoneOptions().bVitalsHorizontal);
	return true;
}

// Painted at the four P4-1 viewports and both Text Scales: the row fills its zone (as wide as fits beside the
// notifications, 96 tall at most), each vital's text fits its bar, and the effects indicator sits in its own zone under
// the row; back to Stacked it is the 260-wide frame again with the indicator under it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcVitalsLayoutRowTest,
	"Mattekar.UI.Vitals.Layout.HorizontalRowAndColumn",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcVitalsLayoutRowTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcVitalsLayoutTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted row is not measured"));
		return true;
	}
	const TOptional<float> PriorScale = AcUiPresentation::GetTextScaleOverride();
	ON_SCOPE_EXIT { AcUiPresentation::SetTextScaleOverride(PriorScale); };
	FHudLayoutTestViewport Viewport;
	UAcUiWindowManager* Manager = NewObject<UAcUiWindowManager>();
	UAcMagicDomain* Domain = FAcUiModelTestAccess::MakeMagicDomain();
	FAcUiModelTestAccess::SetMagic(*Domain->GetModel(), {}, {});
	UAcVitalsWidget* Vitals = CreateWidget<UAcVitalsWidget>(Viewport.World, UAcVitalsWidget::StaticClass());
	UAcEffectsIndicatorWidget* Effects = CreateWidget<UAcEffectsIndicatorWidget>(Viewport.World,
		UAcEffectsIndicatorWidget::StaticClass());
	if (!TestTrue(TEXT("the vitals and the indicator are created"), Vitals && Effects))
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		Effects->RemoveFromParent();
		Vitals->RemoveFromParent();
	};
	Manager->Present(Vitals);
	Vitals->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	Manager->Present(Effects);
	Effects->SetMagicDomain(Domain);
	FAcUiHudZoneOptions Row;
	Row.bVitalsHorizontal = true;
	for (const bool bHorizontal : {true, false})
	{
		const FAcLayoutEntry Entry = LayoutEntry(bHorizontal ? TEXT("horizontal") : TEXT("stacked"));
		Vitals->ApplyLayoutEntry(&Entry);
		ShowWidestVitals(*Vitals);
		const FAcUiHudZoneOptions Options = bHorizontal ? Row : FAcUiHudZoneOptions();
		for (const float Scale : {1.0f, 1.5f})
		{
			AcUiPresentation::SetTextScaleOverride(Scale);
			for (const FIntPoint Size : {FIntPoint(1920, 1080), FIntPoint(1536, 864), FIntPoint(2580, 1080), FIntPoint(1280, 720)})
			{
				const FString Case = FString::Printf(TEXT("%s %dx%d at Text Scale %.1f"), bHorizontal ? TEXT("Horizontal") : TEXT("Stacked"),
					Size.X, Size.Y, Scale);
				for (int32 Frame = 0; Frame < 3; ++Frame)
				{
					PaintHudLayoutTestViewport(Viewport, Size);
				}
				const FAcHudPanelLayoutFacts VitalsFacts = Vitals->MeasureLayoutFacts();
				const FAcHudPanelLayoutFacts EffectsFacts = Effects->MeasureLayoutFacts();
				if (!TestTrue(Case + TEXT(": both are laid out"), VitalsFacts.bHasLiveRect && EffectsFacts.bHasLiveRect &&
					VitalsFacts.LiveParentSize.Equals(FVector2D(Size), 0.5)))
				{
					return false;
				}
				FBox2D VitalsZone(ForceInit);
				FBox2D EffectsZone(ForceInit);
				AcUiHudZones::FindReservedRect(TEXT("Vitals"), FVector2D(Size), VitalsZone, Options);
				AcUiHudZones::FindReservedRect(TEXT("Effects"), FVector2D(Size), EffectsZone, Options);
				const FBox2D VitalsRect = VitalsFacts.LiveRectLocal;
				const FBox2D EffectsRect = EffectsFacts.LiveRectLocal;
				// The row fits its zone; the stacked frame's zone (160 tall) is older than this test's widest numbers,
				// which make it 162 at Text Scale 1.5, still clear of the indicator under it (checked below).
				TestTrue(FString::Printf(TEXT("%s: the vitals sit in their zone, %s in %s"), *Case, *Describe(VitalsRect),
					*Describe(VitalsZone)), bHorizontal ? Inside(VitalsRect, VitalsZone) : VitalsRect.Min.Equals(VitalsZone.Min, 0.5));
				TestEqual(Case + TEXT(": as wide as it"), VitalsRect.GetSize().X, VitalsZone.GetSize().X, 0.5);
				TestTrue(FString::Printf(TEXT("%s: the indicator sits in its zone under them, %s in %s"), *Case,
					*Describe(EffectsRect), *Describe(EffectsZone)), Inside(EffectsRect, EffectsZone) &&
					VitalsRect.Max.Y <= EffectsRect.Min.Y + 0.01);
				TestEqual(Case + TEXT(": the column follows the layout"), Vitals->MeasureLayoutFacts().ZoneOptions.bVitalsHorizontal,
					bHorizontal);
				if (bHorizontal)
				{
					// One row: the three bars side by side, as wide, the same height.
					const UWidget* Health = Vitals->WidgetTree->FindWidget(TEXT("HealthBar"));
					const UWidget* Mana = Vitals->WidgetTree->FindWidget(TEXT("ManaBar"));
					const FGeometry HealthGeometry = Health->GetCachedGeometry();
					const FGeometry ManaGeometry = Mana->GetCachedGeometry();
					TestTrue(Case + TEXT(": the bars are in one row"), FMath::IsNearlyEqual(HealthGeometry.GetAbsolutePosition().Y,
						ManaGeometry.GetAbsolutePosition().Y, 0.5) && ManaGeometry.GetAbsolutePosition().X >
						HealthGeometry.GetAbsolutePosition().X + HealthGeometry.GetAbsoluteSize().X);
					TestEqual(Case + TEXT(": as wide"), ManaGeometry.GetLocalSize().X, HealthGeometry.GetLocalSize().X, 0.5f);
				}
			}
		}
	}
	return true;
}

// The element menu shows the vitals' Layout under Opacity (Stacked, its Previous arrow off); a step makes them a row
// for the session (the profile holds `options.layout`), Reset element asks and puts Stacked back, Cancel restores what
// the session started with, a tooling op records nothing, and Done writes it so a new activation (a PIE restart) reads it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcEditHudVitalsLayoutOptionTest,
	"Mattekar.UI.EditHud.Elements.VitalsLayoutOption",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcEditHudVitalsLayoutOptionTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcVitalsLayoutTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted element is skipped"));
		return true;
	}
	FMode Mode;
	UAcVitalsWidget* Vitals = CreateWidget<UAcVitalsWidget>(Mode.Viewport.World, UAcVitalsWidget::StaticClass());
	if (!TestNotNull(TEXT("the vitals are created"), Vitals))
	{
		return false;
	}
	ON_SCOPE_EXIT { Vitals->RemoveFromParent(); };
	ON_SCOPE_EXIT { UAcUiContextMenu::CloseOpenMenu(); };
	Mode.WindowManager->Present(Vitals);
	Vitals->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	const AcUiPointerTests::FUiPointerTestWindow Window(Mode.Viewport.Layer, FIntPoint(1920, 1080));
	Window.Paint();
	if (!TestTrue(TEXT("Edit HUD opens"), Mode.Domain->Begin()))
	{
		return false;
	}
	Window.Paint();
	Window.Paint();
	UAcUiButton* Settings = Vitals->GetElementSettingsButton();
	if (!TestNotNull(TEXT("the vitals have a settings button"), Settings))
	{
		return false;
	}
	Settings->OnClicked.Broadcast();
	UAcEditHudWidget* Toolbar = Mode.Domain->GetWidget();
	if (!TestTrue(TEXT("it opens the element menu"), Toolbar && Toolbar->IsElementMenuOpen()))
	{
		return false;
	}
	UAcUiStepper* Layout = Toolbar->GetElementOptionStepper(0);
	UTextBlock* Caption = Toolbar->GetElementOptionCaption(0);
	if (!TestTrue(TEXT("the menu has an option row"), Layout && Caption))
	{
		return false;
	}
	TestTrue(TEXT("it shows"), Layout->IsVisible() && Caption->IsVisible());
	TestEqual(TEXT("captioned Layout"), Caption->GetText().ToString(), FString(TEXT("Layout")));
	TestEqual(TEXT("showing Stacked"), Layout->GetChoiceText().ToString(), FString(TEXT("Stacked")));
	TestEqual(TEXT("its arrows say what they move"), Layout->GetValueName().ToString(), FString(TEXT("layout")));
	TestTrue(TEXT("the vitals' second option row, Style, shows (#2454)"), Toolbar->GetElementOptionStepper(1)->IsVisible());
	TestFalse(TEXT("the vitals have two options: the third row is collapsed"), Toolbar->GetElementOptionStepper(2)->IsVisible());
	Layout->Step(-1);
	TestFalse(TEXT("Previous goes nowhere from Stacked"), Vitals->IsHorizontalLayout());
	Layout->Step(1);
	TestEqual(TEXT("Next: Horizontal"), Layout->GetChoiceText().ToString(), FString(TEXT("Horizontal")));
	TestTrue(TEXT("the vitals are a row"), Vitals->IsHorizontalLayout());
	const FAcLayoutEntry* Entry = Mode.Store().Find(TEXT("Vitals"));
	TestTrue(TEXT("the session holds it in options"), Entry && Entry->FindOption(TEXT("layout")) == TEXT("horizontal"));
	TestTrue(TEXT("the column moves up"), Mode.WindowManager->GetHudZoneOptions().bVitalsHorizontal);
	Window.Paint();
	FBox2D Frame(ForceInit);
	Vitals->GetFrameCanvasRect(Frame);
	TestTrue(FString::Printf(TEXT("the painted row is the zone's width, %s"), *Describe(Frame)),
		FMath::IsNearlyEqual(Frame.GetSize().X, 426.0, 0.5) && Frame.GetSize().Y < 96.0);

	// Reset element asks, then puts Stacked back.
	UAcUiConfirmation* ResetPrompt = Toolbar->GetElementResetPrompt();
	TestTrue(TEXT("Reset element is on"), Toolbar->GetElementResetButton()->GetIsEnabled());
	Toolbar->GetElementResetButton()->OnClicked.Broadcast();
	TestTrue(TEXT("it asks"), ResetPrompt && ResetPrompt->IsPending());
	TestTrue(TEXT("a yes"), ResetPrompt && ResetPrompt->Confirm());
	TestFalse(TEXT("Stacked again"), Vitals->IsHorizontalLayout());
	TestNull(TEXT("with no entry"), Mode.Store().Find(TEXT("Vitals")));
	TestEqual(TEXT("and the menu says so"), Layout->GetChoiceText().ToString(), FString(TEXT("Stacked")));

	// A tooling op changes it for the session only.
	{
		const FAcUiToolingLayoutScope Tooling;
		TestTrue(TEXT("a tooling op makes a row"), Mode.Domain->SetElementOption(TEXT("Vitals"), TEXT("layout"), 1));
		TestTrue(TEXT("the vitals show it"), Vitals->IsHorizontalLayout());
		TestNull(TEXT("but nothing is recorded"), Mode.Store().Find(TEXT("Vitals")));
	}
	TestFalse(TEXT("a choice the option doesn't have is refused"), Mode.Domain->SetElementOption(TEXT("Vitals"), TEXT("layout"), 2));
	TestFalse(TEXT("and an option the element doesn't offer"), Mode.Domain->SetElementOption(TEXT("Vitals"), TEXT("density"), 1));

	// Cancel restores what the session started with.
	TestTrue(TEXT("Horizontal for the session"), Mode.Domain->SetElementOption(TEXT("Vitals"), TEXT("layout"), 1));
	TestTrue(TEXT("Cancel"), Mode.Domain->Cancel());
	TestFalse(TEXT("puts Stacked back"), Vitals->IsHorizontalLayout());
	TestNull(TEXT("and leaves no entry"), Mode.Store().Find(TEXT("Vitals")));
	TestFalse(TEXT("the column with it"), Mode.WindowManager->GetHudZoneOptions().bVitalsHorizontal);

	// Done writes it; a new activation reads it.
	TestTrue(TEXT("Edit HUD again"), Mode.Domain->Begin());
	TestTrue(TEXT("Horizontal"), Mode.Domain->SetElementOption(TEXT("Vitals"), TEXT("layout"), 1));
	TestTrue(TEXT("Done"), Mode.Domain->Done());
	FAcLayoutDocument Saved;
	FString Error;
	TestTrue(TEXT("the character file parses"), ParseText(ReadText(Mode.Root.CharacterFile()), Saved, Error));
	TestEqual(TEXT("and holds Horizontal"), Saved.Panels.Contains(TEXT("Vitals"))
		? Saved.Panels.FindChecked(TEXT("Vitals")).FindOption(TEXT("layout")) : FString(), FString(TEXT("horizontal")));
	Mode.Store().Deactivate();
	Mode.WindowManager->ActivateLayoutProfile(Writable(), Gid);
	Vitals->ApplyLayoutEntry(nullptr);
	Mode.WindowManager->PushLayoutProfile();
	TestTrue(TEXT("a new activation shows the row"), Vitals->IsHorizontalLayout());
	return true;
}

// #2454: the vitals' Style option (Standard or Compact). The profile keeps `options.style` (round trip, the default
// dropping the member, Reset element clearing it); the vitals read it leniently, and the zones follow Compact.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcVitalsStyleChoiceTest,
	"Mattekar.UI.Vitals.Style.PersistsAndUnknownIsStandard",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcVitalsStyleChoiceTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcVitalsLayoutTests;
	// The profile: written as `"style": "compact"`, read back, the default dropping it, Reset element clearing it.
	FRoot Root;
	FAcLayoutProfileStore Store;
	Store.SetRoot(Root.Path);
	Store.Activate(Writable(), Gid);
	TestTrue(TEXT("Compact is set"), Store.SetPanelOption(TEXT("Vitals"), TEXT("style"), TEXT("compact"), 1.0));
	TestTrue(TEXT("beside Horizontal"), Store.SetPanelOption(TEXT("Vitals"), TEXT("layout"), TEXT("horizontal"), 1.0));
	Store.Flush();
	FAcLayoutDocument Written;
	FString Error;
	TestTrue(TEXT("the file parses"), ParseText(ReadText(Root.CharacterFile()), Written, Error));
	const FAcLayoutEntry* Saved = Written.Panels.Find(TEXT("Vitals"));
	TestTrue(TEXT("and holds both options"), Saved && Saved->FindOption(TEXT("style")) == TEXT("compact") &&
		Saved->FindOption(TEXT("layout")) == TEXT("horizontal"));
	TestTrue(TEXT("as `\"style\": \"compact\"`"), ReadText(Root.CharacterFile()).Contains(TEXT("\"style\": \"compact\"")));
	Store.Deactivate();
	FAcLayoutProfileStore Again;
	Again.SetRoot(Root.Path);
	Again.Activate(Writable(), Gid);
	const FAcLayoutEntry* Read = Again.Find(TEXT("Vitals"));
	TestTrue(TEXT("a new activation reads Compact"), Read && Read->FindOption(TEXT("style")) == TEXT("compact"));
	TestTrue(TEXT("Standard again"), Again.SetPanelOption(TEXT("Vitals"), TEXT("style"), FString(), 2.0));
	Read = Again.Find(TEXT("Vitals"));
	TestTrue(TEXT("drops the member, keeping the layout"), Read && !Read->Options->HasField(TEXT("style")) &&
		Read->FindOption(TEXT("layout")) == TEXT("horizontal"));
	Again.SetPanelOption(TEXT("Vitals"), TEXT("style"), TEXT("compact"), 3.0);
	TestTrue(TEXT("Reset element"), Again.ResetPanelElement(TEXT("Vitals"), 3.0));
	TestNull(TEXT("drops the entry, both options and all"), Again.Find(TEXT("Vitals")));
	Again.Deactivate();

	// The vitals: Compact ignoring case; anything else Standard; the zones follow.
	FHudLayoutTestViewport Viewport;
	UAcUiWindowManager* Manager = NewObject<UAcUiWindowManager>();
	UAcVitalsWidget* Vitals = CreateWidget<UAcVitalsWidget>(Viewport.World, UAcVitalsWidget::StaticClass());
	if (!TestNotNull(TEXT("the vitals are created"), Vitals))
	{
		return false;
	}
	ON_SCOPE_EXIT { Vitals->RemoveFromParent(); };
	Manager->Present(Vitals);
	TArray<FAcHudElementOption> Options;
	Vitals->GetElementOptions(Options);
	TestTrue(TEXT("the second option is Style: Standard first (the default), then Compact"), Options.Num() == 2 &&
		Options[1].Key == TEXT("style") && Options[1].Caption.ToString() == TEXT("Style") && Options[1].Choices.Num() == 2 &&
		Options[1].Choices[0].Value == TEXT("standard") && Options[1].Choices[0].Label.ToString() == TEXT("Standard") &&
		Options[1].Choices[1].Value == TEXT("compact") && Options[1].Choices[1].Label.ToString() == TEXT("Compact"));
	TestFalse(TEXT("no entry: Standard"), Vitals->IsCompactStyle());
	TestFalse(TEXT("and the zones are the Standard ones"), Manager->GetHudZoneOptions().bVitalsCompact);
	FAcLayoutEntry Compact;
	Compact.Options->SetStringField(TEXT("style"), TEXT("COMPACT"));
	Vitals->ApplyLayoutEntry(&Compact);
	TestTrue(TEXT("Compact, whatever its case"), Vitals->IsCompactStyle());
	TestFalse(TEXT("and still Stacked"), Vitals->IsHorizontalLayout());
	TestTrue(TEXT("the zones follow"), Manager->GetHudZoneOptions().bVitalsCompact &&
		!Manager->GetHudZoneOptions().bVitalsHorizontal);
	for (const TCHAR* Unknown : {TEXT("tiny"), TEXT(""), TEXT("standard")})
	{
		FAcLayoutEntry Entry;
		Entry.Options->SetStringField(TEXT("style"), Unknown);
		Vitals->ApplyLayoutEntry(&Compact);
		Vitals->ApplyLayoutEntry(&Entry);
		TestFalse(FString::Printf(TEXT("\"%s\" is Standard"), Unknown), Vitals->IsCompactStyle());
		TestFalse(TEXT("and so are the zones"), Manager->GetHudZoneOptions().bVitalsCompact);
	}
	FAcLayoutEntry NotAString;
	NotAString.Options->SetNumberField(TEXT("style"), 1.0);
	Vitals->ApplyLayoutEntry(&Compact);
	Vitals->ApplyLayoutEntry(&NotAString);
	TestFalse(TEXT("a value that is not a string is Standard"), Vitals->IsCompactStyle());
	Vitals->ApplyLayoutEntry(&Compact);
	// Vitals that go invalid after being shown collapse the panel, and the column under it follows the Standard vitals
	// until valid ones come back (the model's delegate, as the live HUD gets them).
	UFunction* Changed = Vitals->FindFunction(TEXT("HandleVitalsChanged"));
	if (TestNotNull(TEXT("the vitals take the model's change"), Changed))
	{
		FAcUiVitals Valid;
		Valid.bValid = true;
		Valid.HealthCurrent = 50;
		Valid.HealthMax = 100;
		Vitals->ProcessEvent(Changed, &Valid);
		TestTrue(TEXT("valid vitals: Compact zones"), Manager->GetHudZoneOptions().bVitalsCompact);
		FAcUiVitals Invalid;
		Vitals->ProcessEvent(Changed, &Invalid);
		TestEqual(TEXT("invalid vitals collapse the panel"), Vitals->GetVisibility(), ESlateVisibility::Collapsed);
		TestFalse(TEXT("and the zones follow the Standard vitals"), Manager->GetHudZoneOptions().bVitalsCompact);
		Vitals->ApplyLayoutEntry(&Compact);
		TestFalse(TEXT("an option applied meanwhile keeps them so"), Manager->GetHudZoneOptions().bVitalsCompact);
		Vitals->ProcessEvent(Changed, &Valid);
		TestTrue(TEXT("valid again: Compact zones again"), Manager->GetHudZoneOptions().bVitalsCompact);
	}
	Vitals->RemoveFromParent();
	TestFalse(TEXT("gone, the column follows the Standard vitals"), Manager->GetHudZoneOptions().bVitalsCompact);
	return true;
}

// Painted at the four P4-1 viewports and both Text Scales, Compact stacked and in the row: no name row, "9999/9999"
// inside each bar and not clipped, each bar no taller than its numbers need, the frame inside its (shorter) zone and the
// effects indicator in its own zone under it. The measured heights are logged (the zone sizes come from them).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcVitalsStyleCompactFrameTest,
	"Mattekar.UI.Vitals.Style.CompactFramesFitTheirZones",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcVitalsStyleCompactFrameTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcVitalsLayoutTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted frames are not measured"));
		return true;
	}
	const TOptional<float> PriorScale = AcUiPresentation::GetTextScaleOverride();
	ON_SCOPE_EXIT { AcUiPresentation::SetTextScaleOverride(PriorScale); };
	FHudLayoutTestViewport Viewport;
	UAcUiWindowManager* Manager = NewObject<UAcUiWindowManager>();
	UAcMagicDomain* Domain = FAcUiModelTestAccess::MakeMagicDomain();
	FAcUiModelTestAccess::SetMagic(*Domain->GetModel(), {}, {});
	UAcVitalsWidget* Vitals = CreateWidget<UAcVitalsWidget>(Viewport.World, UAcVitalsWidget::StaticClass());
	UAcEffectsIndicatorWidget* Effects = CreateWidget<UAcEffectsIndicatorWidget>(Viewport.World,
		UAcEffectsIndicatorWidget::StaticClass());
	if (!TestTrue(TEXT("the vitals and the indicator are created"), Vitals && Effects))
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		Effects->RemoveFromParent();
		Vitals->RemoveFromParent();
	};
	Manager->Present(Vitals);
	Vitals->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	Manager->Present(Effects);
	Effects->SetMagicDomain(Domain);
	for (const bool bHorizontal : {false, true})
	{
		FAcLayoutEntry Entry;
		Entry.Options->SetStringField(TEXT("style"), TEXT("compact"));
		Entry.Options->SetStringField(TEXT("layout"), bHorizontal ? TEXT("horizontal") : TEXT("stacked"));
		Vitals->ApplyLayoutEntry(&Entry);
		FAcUiHudZoneOptions Options;
		Options.bVitalsHorizontal = bHorizontal;
		Options.bVitalsCompact = true;
		TestTrue(TEXT("the zones follow Compact"), Manager->GetHudZoneOptions() == Options);
		for (const TCHAR* Name : {TEXT("Health"), TEXT("Stamina"), TEXT("Mana")})
		{
			if (UTextBlock* Value = Cast<UTextBlock>(Vitals->WidgetTree->FindWidget(FName(FString(Name) + TEXT("Value")))))
			{
				Value->SetText(FText::FromString(TEXT("9999/9999")));
			}
		}
		for (const float Scale : {1.0f, 1.5f})
		{
			AcUiPresentation::SetTextScaleOverride(Scale);
			for (const FIntPoint Size : {FIntPoint(1920, 1080), FIntPoint(1536, 864), FIntPoint(2580, 1080), FIntPoint(1280, 720)})
			{
				const FString Case = FString::Printf(TEXT("Compact %s %dx%d at Text Scale %.1f"),
					bHorizontal ? TEXT("Horizontal") : TEXT("Stacked"), Size.X, Size.Y, Scale);
				for (int32 Frame = 0; Frame < 3; ++Frame)
				{
					PaintHudLayoutTestViewport(Viewport, Size);
				}
				const FAcHudPanelLayoutFacts VitalsFacts = Vitals->MeasureLayoutFacts();
				const FAcHudPanelLayoutFacts EffectsFacts = Effects->MeasureLayoutFacts();
				if (!TestTrue(Case + TEXT(": both are laid out"), VitalsFacts.bHasLiveRect && EffectsFacts.bHasLiveRect &&
					VitalsFacts.LiveParentSize.Equals(FVector2D(Size), 0.5)))
				{
					return false;
				}
				FBox2D VitalsZone(ForceInit);
				FBox2D EffectsZone(ForceInit);
				AcUiHudZones::FindReservedRect(TEXT("Vitals"), FVector2D(Size), VitalsZone, Options);
				AcUiHudZones::FindReservedRect(TEXT("Effects"), FVector2D(Size), EffectsZone, Options);
				const FBox2D VitalsRect = VitalsFacts.LiveRectLocal;
				AddInfo(FString::Printf(TEXT("%s: the frame is %.1f x %.1f in a %.1f x %.1f zone"), *Case,
					VitalsRect.GetSize().X, VitalsRect.GetSize().Y, VitalsZone.GetSize().X, VitalsZone.GetSize().Y));
				TestTrue(FString::Printf(TEXT("%s: the vitals sit in their zone, %s in %s"), *Case, *Describe(VitalsRect),
					*Describe(VitalsZone)), Inside(VitalsRect, VitalsZone));
				TestEqual(Case + TEXT(": as wide as it"), VitalsRect.GetSize().X, VitalsZone.GetSize().X, 0.5);
				TestTrue(FString::Printf(TEXT("%s: the indicator sits in its zone under them, %s in %s"), *Case,
					*Describe(EffectsFacts.LiveRectLocal), *Describe(EffectsZone)),
					Inside(EffectsFacts.LiveRectLocal, EffectsZone) && VitalsRect.Max.Y <= EffectsFacts.LiveRectLocal.Min.Y + 0.01);
				TestTrue(Case + TEXT(": the facts carry the zone options"), VitalsFacts.ZoneOptions == Options);
				for (const TCHAR* Name : {TEXT("Health"), TEXT("Stamina"), TEXT("Mana")})
				{
					const UWidget* Label = Vitals->WidgetTree->FindWidget(FName(FString(Name) + TEXT("TextFit")));
					const UWidget* Bar = Vitals->WidgetTree->FindWidget(FName(FString(Name) + TEXT("Bar")));
					const UWidget* Value = Vitals->WidgetTree->FindWidget(FName(FString(Name) + TEXT("Value")));
					if (!TestTrue(Case + TEXT(": the parts exist"), Label && Bar && Value))
					{
						return false;
					}
					TestFalse(FString::Printf(TEXT("%s: no %s name row"), *Case, Name), Label->IsVisible());
					const FGeometry BarGeometry = Bar->GetCachedGeometry();
					const FGeometry ValueGeometry = Value->GetCachedGeometry();
					const FVector2D BarMin = FVector2D(BarGeometry.GetAbsolutePosition());
					const FVector2D BarMax = BarMin + FVector2D(BarGeometry.GetAbsoluteSize());
					const FVector2D ValueMin = FVector2D(ValueGeometry.GetAbsolutePosition());
					const FVector2D ValueMax = ValueMin + FVector2D(ValueGeometry.GetAbsoluteSize());
					const double Shrink = ValueGeometry.GetLocalSize().X > 0.0f
						? ValueGeometry.GetAbsoluteSize().X / ValueGeometry.GetLocalSize().X : 0.0;
					TestTrue(FString::Printf(TEXT("%s: %s's \"9999/9999\" is inside its bar, not clipped (%.1f..%.1f x %.1f..%.1f ")
						TEXT("in %.1f..%.1f x %.1f..%.1f, drawn at %.2f)"), *Case, Name, ValueMin.X, ValueMax.X, ValueMin.Y, ValueMax.Y,
						BarMin.X, BarMax.X, BarMin.Y, BarMax.Y, Shrink), ValueMin.X >= BarMin.X - 0.5 &&
						ValueMax.X <= BarMax.X + 0.5 && ValueMin.Y >= BarMin.Y - 0.5 && ValueMax.Y <= BarMax.Y + 0.5 &&
						ValueGeometry.GetLocalSize().X > 0.0f);
					// As thin as the numbers allow at the Text Scale: their height (before a narrow bar shrinks them to fit
					// across) and the bar's 1-unit room above and below. The test viewport's units are its pixels.
					// (Their fit box asks for their unshrunk height; a narrow bar draws them smaller inside it.)
					const UWidget* ValueFit = Vitals->WidgetTree->FindWidget(FName(FString(Name) + TEXT("ValueFit")));
					const float NumbersHeight = ValueFit ? ValueFit->GetDesiredSize().Y : 0.0f;
					TestTrue(FString::Printf(TEXT("%s: %s's bar is %.1f tall for its %.1f-tall numbers"), *Case, Name,
						BarGeometry.GetLocalSize().Y, NumbersHeight), NumbersHeight > 0.0f &&
						BarGeometry.GetLocalSize().Y <= NumbersHeight + 2.5f);
					if (bHorizontal)
					{
						continue;
					}
					// Stacked, a bar is wide enough for the numbers at their own size.
					TestEqual(FString::Printf(TEXT("%s: %s's numbers are not shrunk"), *Case, Name), Shrink, 1.0, 0.01);
				}
				// #2465: tight. The bars 2 units apart, the plate a 2-unit rim round them, and at Text Scale 1.5 the zone
				// no taller than the frame (so the column under it sits right under the bars).
				const UWidget* Plate = Vitals->WidgetTree->FindWidget(TEXT("Panel"));
				TArray<FBox2D> Bars;
				for (const TCHAR* Name : {TEXT("Health"), TEXT("Stamina"), TEXT("Mana")})
				{
					if (const UWidget* Bar = Vitals->WidgetTree->FindWidget(FName(FString(Name) + TEXT("Bar"))))
					{
						const FGeometry Geometry = Bar->GetCachedGeometry();
						const FVector2D Min(Geometry.GetAbsolutePosition());
						Bars.Add(FBox2D(Min, Min + FVector2D(Geometry.GetAbsoluteSize())));
					}
				}
				if (!TestTrue(Case + TEXT(": the plate and the bars exist"), Plate != nullptr && Bars.Num() == 3))
				{
					return false;
				}
				const FGeometry PlateGeometry = Plate->GetCachedGeometry();
				const double UnitsPerPixel = PlateGeometry.GetAbsoluteSize().X > 0.0f
					? PlateGeometry.GetLocalSize().X / PlateGeometry.GetAbsoluteSize().X : 1.0;
				const FVector2D PlateMin(PlateGeometry.GetAbsolutePosition());
				const FBox2D PlateRect(PlateMin, PlateMin + FVector2D(PlateGeometry.GetAbsoluteSize()));
				for (int32 Index = 1; Index < Bars.Num(); ++Index)
				{
					const double Gap = (bHorizontal ? Bars[Index].Min.X - Bars[Index - 1].Max.X
						: Bars[Index].Min.Y - Bars[Index - 1].Max.Y) * UnitsPerPixel;
					TestEqual(FString::Printf(TEXT("%s: bars %d and %d are 2 units apart"), *Case, Index - 1, Index), Gap, 2.0, 0.6);
				}
				const FBox2D& First = Bars[0];
				const FBox2D& Last = Bars.Last();
				TestEqual(Case + TEXT(": a 2-unit rim on the left"), (First.Min.X - PlateRect.Min.X) * UnitsPerPixel, 2.0, 0.6);
				TestEqual(Case + TEXT(": on the top"), (First.Min.Y - PlateRect.Min.Y) * UnitsPerPixel, 2.0, 0.6);
				TestEqual(Case + TEXT(": on the right"), (PlateRect.Max.X - Last.Max.X) * UnitsPerPixel, 2.0, 0.6);
				TestEqual(Case + TEXT(": and on the bottom"), (PlateRect.Max.Y - Last.Max.Y) * UnitsPerPixel, 2.0, 0.6);
				if (Scale > 1.25f)
				{
					TestTrue(FString::Printf(TEXT("%s: the zone (%.1f tall) is no taller than the frame (%.1f)"), *Case,
						VitalsZone.GetSize().Y, VitalsRect.GetSize().Y), VitalsZone.GetSize().Y <= VitalsRect.GetSize().Y + 1.0);
				}
			}
		}
	}
	// Standard again: the name rows come back and the numbers leave the bars.
	const FAcLayoutEntry Standard = LayoutEntry(TEXT("stacked"));
	Vitals->ApplyLayoutEntry(&Standard);
	PaintHudLayoutTestViewport(Viewport, FIntPoint(1920, 1080));
	TestTrue(TEXT("Standard shows the name rows"), Vitals->WidgetTree->FindWidget(TEXT("HealthTextFit"))->IsVisible() &&
		!Vitals->WidgetTree->FindWidget(TEXT("HealthValueFit"))->IsVisible());
	TestFalse(TEXT("and the zones are Standard"), Manager->GetHudZoneOptions().bVitalsCompact);
	return true;
}

// The element menu's second row is the vitals' Style (Standard, its Previous arrow off); a step makes them Compact for
// the session, Reset element asks and puts Standard back, Cancel restores what the session started with, and Done writes
// it so a new activation (a PIE restart) reads it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcEditHudVitalsStyleOptionTest,
	"Mattekar.UI.EditHud.Elements.VitalsStyleOption",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcEditHudVitalsStyleOptionTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcVitalsLayoutTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted element is skipped"));
		return true;
	}
	FMode Mode;
	UAcVitalsWidget* Vitals = CreateWidget<UAcVitalsWidget>(Mode.Viewport.World, UAcVitalsWidget::StaticClass());
	if (!TestNotNull(TEXT("the vitals are created"), Vitals))
	{
		return false;
	}
	ON_SCOPE_EXIT { Vitals->RemoveFromParent(); };
	ON_SCOPE_EXIT { UAcUiContextMenu::CloseOpenMenu(); };
	Mode.WindowManager->Present(Vitals);
	Vitals->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	const AcUiPointerTests::FUiPointerTestWindow Window(Mode.Viewport.Layer, FIntPoint(1920, 1080));
	Window.Paint();
	if (!TestTrue(TEXT("Edit HUD opens"), Mode.Domain->Begin()))
	{
		return false;
	}
	Window.Paint();
	Window.Paint();
	FBox2D StandardFrame(ForceInit);
	Vitals->GetFrameCanvasRect(StandardFrame);
	UAcUiButton* Settings = Vitals->GetElementSettingsButton();
	if (!TestNotNull(TEXT("the vitals have a settings button"), Settings))
	{
		return false;
	}
	Settings->OnClicked.Broadcast();
	UAcEditHudWidget* Toolbar = Mode.Domain->GetWidget();
	if (!TestTrue(TEXT("it opens the element menu"), Toolbar && Toolbar->IsElementMenuOpen()))
	{
		return false;
	}
	UAcUiStepper* Style = Toolbar->GetElementOptionStepper(1);
	UTextBlock* Caption = Toolbar->GetElementOptionCaption(1);
	if (!TestTrue(TEXT("the menu has a second option row"), Style && Caption))
	{
		return false;
	}
	TestTrue(TEXT("it shows"), Style->IsVisible() && Caption->IsVisible());
	TestEqual(TEXT("captioned Style"), Caption->GetText().ToString(), FString(TEXT("Style")));
	TestEqual(TEXT("showing Standard"), Style->GetChoiceText().ToString(), FString(TEXT("Standard")));
	Style->Step(-1);
	TestFalse(TEXT("Previous goes nowhere from Standard"), Vitals->IsCompactStyle());
	Style->Step(1);
	TestEqual(TEXT("Next: Compact"), Style->GetChoiceText().ToString(), FString(TEXT("Compact")));
	TestTrue(TEXT("the vitals are Compact"), Vitals->IsCompactStyle());
	TestFalse(TEXT("and still Stacked"), Vitals->IsHorizontalLayout());
	const FAcLayoutEntry* Entry = Mode.Store().Find(TEXT("Vitals"));
	TestTrue(TEXT("the session holds it in options"), Entry && Entry->FindOption(TEXT("style")) == TEXT("compact"));
	TestTrue(TEXT("the column moves up"), Mode.WindowManager->GetHudZoneOptions().bVitalsCompact);
	Window.Paint();
	Window.Paint();
	FBox2D CompactFrame(ForceInit);
	Vitals->GetFrameCanvasRect(CompactFrame);
	TestTrue(FString::Printf(TEXT("the painted Compact column is as wide and shorter, %s from %s"), *Describe(CompactFrame),
		*Describe(StandardFrame)), FMath::IsNearlyEqual(CompactFrame.GetSize().X, StandardFrame.GetSize().X, 0.5) &&
		CompactFrame.GetSize().Y < StandardFrame.GetSize().Y - 20.0);

	// Reset element asks, then puts Standard back.
	UAcUiConfirmation* ResetPrompt = Toolbar->GetElementResetPrompt();
	Toolbar->GetElementResetButton()->OnClicked.Broadcast();
	TestTrue(TEXT("it asks"), ResetPrompt && ResetPrompt->IsPending());
	TestTrue(TEXT("a yes"), ResetPrompt && ResetPrompt->Confirm());
	TestFalse(TEXT("Standard again"), Vitals->IsCompactStyle());
	TestNull(TEXT("with no entry"), Mode.Store().Find(TEXT("Vitals")));
	TestEqual(TEXT("and the menu says so"), Style->GetChoiceText().ToString(), FString(TEXT("Standard")));
	TestFalse(TEXT("an unknown choice is refused"), Mode.Domain->SetElementOption(TEXT("Vitals"), TEXT("style"), 2));

	// Cancel restores what the session started with.
	TestTrue(TEXT("Compact for the session"), Mode.Domain->SetElementOption(TEXT("Vitals"), TEXT("style"), 1));
	TestTrue(TEXT("Cancel"), Mode.Domain->Cancel());
	TestFalse(TEXT("puts Standard back"), Vitals->IsCompactStyle());
	TestNull(TEXT("and leaves no entry"), Mode.Store().Find(TEXT("Vitals")));
	TestFalse(TEXT("the column with it"), Mode.WindowManager->GetHudZoneOptions().bVitalsCompact);

	// Done writes it, with Horizontal; a new activation reads both.
	TestTrue(TEXT("Edit HUD again"), Mode.Domain->Begin());
	TestTrue(TEXT("Compact"), Mode.Domain->SetElementOption(TEXT("Vitals"), TEXT("style"), 1));
	TestTrue(TEXT("Horizontal"), Mode.Domain->SetElementOption(TEXT("Vitals"), TEXT("layout"), 1));
	TestTrue(TEXT("Done"), Mode.Domain->Done());
	FAcLayoutDocument Saved;
	FString Error;
	TestTrue(TEXT("the character file parses"), ParseText(ReadText(Mode.Root.CharacterFile()), Saved, Error));
	const FAcLayoutEntry* SavedVitals = Saved.Panels.Find(TEXT("Vitals"));
	TestTrue(TEXT("and holds Compact and Horizontal"), SavedVitals && SavedVitals->FindOption(TEXT("style")) == TEXT("compact") &&
		SavedVitals->FindOption(TEXT("layout")) == TEXT("horizontal"));
	Mode.Store().Deactivate();
	Mode.WindowManager->ActivateLayoutProfile(Writable(), Gid);
	Vitals->ApplyLayoutEntry(nullptr);
	Mode.WindowManager->PushLayoutProfile();
	TestTrue(TEXT("a new activation shows the Compact row"), Vitals->IsCompactStyle() && Vitals->IsHorizontalLayout());
	TestTrue(TEXT("and the zones follow it"), Mode.WindowManager->GetHudZoneOptions().bVitalsCompact &&
		Mode.WindowManager->GetHudZoneOptions().bVitalsHorizontal);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
