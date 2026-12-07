#include "AcBarberDomain.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcAppearanceEditor.h"
#include "AcBarberWidget.h"
#include "AcPreWorldCreationAppearance.h"
#include "AcPreWorldScreenTestFixture.h"
#include "AcUiEscape.h"
#include "AcUiKitConformance.h"
#include "AcUiPanelRegistry.h"
#include "AcUiTextCheck.h"
#include "AcUiWindowManager.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiCheckBox.h"
#include "Kit/AcUiKitChrome.h"
#include "Kit/AcUiStateBlock.h"
#include "Kit/AcUiStepper.h"
#include "Kit/AcUiWindowFrame.h"

#include "Blueprint/WidgetTree.h"
#include "Components/PanelWidget.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"

#include "AcHudLayoutTestViewport.h"

// #2903: the barber's window, driven through its domain with no bridge: the session, the barber's catalog and its
// look come through the test access as the bridge would publish them, and requests go to a recorder that hands
// out publish seqs (and can be "busy", as a bridge that has not taken the last request is). The window is presented
// on a game viewport overlay the test owns.

namespace AcBarberTests
{
	constexpr uint32 Epoch = 7u;
	constexpr uint32 Heritage = 11u;  // Undead: retail's first body option is the flame
	constexpr uint32 Gender = 1u;

	struct FSentRequest
	{
		uint32 BridgeEpoch = 0u;
		uint32 SessionGeneration = 0u;
		FAcBarberRequest Request;
		uint32 Seq = 0u;
	};

	/** The barber's catalog for (Heritage, Gender): 4 eyes, 3 noses, 2 mouths, 3 hair styles, 3 hair and 2 eye colours. */
	inline FAcPreWorldCreationCatalogState MakeCatalog()
	{
		using AcPreWorldScreenTests::MakeOption;
		FAcPreWorldCreationCatalogState Catalog;
		Catalog.bValid = true;
		Catalog.bComplete = true;
		Catalog.bBarber = true;
		Catalog.Generation = 3u;
		const auto Add = [&Catalog](uint32 Kind, uint32 Count)
		{
			for (uint32 Index = 0u; Index < Count; ++Index)
			{
				FAcPreWorldCreationOptionState Option = MakeOption(Kind, Index, Heritage, Gender, TEXT(""));
				Option.Flags &= ~AC_PREWORLD_CREATION_OPTION_FLAG_LABEL_VALID;
				Catalog.Options.Add(MoveTemp(Option));
			}
		};
		Catalog.Options.Add(MakeOption(AC_PREWORLD_CREATION_OPTION_HERITAGE, Heritage, Heritage, 0u, TEXT("Undead")));
		Catalog.Options.Add(MakeOption(AC_PREWORLD_CREATION_OPTION_GENDER, Gender, Heritage, Gender, TEXT("Male")));
		Add(AC_PREWORLD_CREATION_OPTION_EYES, 4u);
		Add(AC_PREWORLD_CREATION_OPTION_NOSE, 3u);
		Add(AC_PREWORLD_CREATION_OPTION_MOUTH, 2u);
		Add(AC_PREWORLD_CREATION_OPTION_HAIR_STYLE, 3u);
		Add(AC_PREWORLD_CREATION_OPTION_HAIR_COLOR, 3u);
		Add(AC_PREWORLD_CREATION_OPTION_EYE_COLOR, 2u);
		return Catalog;
	}

	/** The page's look: the third eyes, the first nose and mouth and hair style, the second hair colour. */
	inline FAcPreWorldCreationStateState MakeState()
	{
		FAcPreWorldCreationStateState State;
		State.bValid = true;
		State.bComplete = true;
		State.bBarber = true;
		State.StateGeneration = 10u;
		AcPreWorldCreationProposal& Echo = State.Echo;
		Echo.schema = AC_PREWORLD_CREATION_PROPOSAL_SCHEMA;
		Echo.heritage_key = Heritage;
		Echo.gender_key = Gender;
		Echo.eyes_index = 2;
		Echo.nose_index = 0;
		Echo.mouth_index = 0;
		Echo.hair_style_index = 0;
		Echo.hair_color_index = 1;
		Echo.eye_color_index = 0;
		Echo.skin_shade = 0.25f;
		Echo.hair_shade = 0.5f;
		return State;
	}

	struct FBarberFixture
	{
		FHudLayoutTestViewport Viewport;
		UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
		UAcBarberDomain* Domain = NewObject<UAcBarberDomain>();
		UAcBarberWidget* Window = nullptr;
		TArray<FSentRequest> Sent;
		/** False: the bridge has not taken the last request, so the writer refuses a new one. */
		bool bBridgeFree = true;
		uint32 NextSeq = 40u;
		FAcBarberSessionState Session;
		FAcPreWorldCreationCatalogState Catalog = MakeCatalog();
		FAcPreWorldCreationStateState State = MakeState();

		FBarberFixture()
		{
			Window = CreateWidget<UAcBarberWidget>(Viewport.World, UAcBarberWidget::StaticClass());
			Domain->RegisterWindowHooks(*WindowManager);
			Domain->ConnectForTesting(*Window,
				[this](uint32 BridgeEpoch, uint32 Generation, const FAcBarberRequest& Request, uint32& OutSeq)
				{
					if (!bBridgeFree)
					{
						return false;
					}
					OutSeq = ++NextSeq;
					Sent.Add({BridgeEpoch, Generation, Request, OutSeq});
					return true;
				},
				AcPreWorldScreenTests::MakeAppearance(3, static_cast<int32>(Heritage)));
			WindowManager->Present(Window);
			Session.bValid = true;
			Session.bOpen = true;
			Session.BridgeEpoch = Epoch;
			Session.SessionGeneration = 1u;
			Session.HeritageKey = Heritage;
			Session.GenderKey = Gender;
			Session.OptionMask = 1u;
		}

		~FBarberFixture()
		{
			Window->RemoveFromParent();
		}

		/** The bridge publishes the session (and, by default, the barber's catalog and look) this tick. */
		void Publish(bool bWithLook = true, bool bInWorld = true)
		{
			Domain->ApplyForTesting(&Session, bWithLook ? &Catalog : nullptr, bWithLook ? &State : nullptr, bInWorld);
		}

		/** A tick with nothing new published. */
		void Tick(float Dt = 0.0f) { Domain->ApplyForTesting(nullptr, nullptr, nullptr, true, Dt); }

		/** The bridge answers the newest request with Result (and, applied, shows its look in the echo). */
		void Answer(uint32 Result = AC_BARBER_RESULT_APPLIED)
		{
			const FSentRequest& Last = Sent.Last();
			Session.LastRequestSeq = Last.Seq;
			Session.LastResult = Result;
			if (Result == AC_BARBER_RESULT_APPLIED)
			{
				const FAcBarberRequest& Request = Last.Request;
				AcPreWorldCreationProposal& Echo = State.Echo;
				switch (Request.Operation)
				{
				case AC_BARBER_OP_CHOOSE:
					*(Request.Target == AC_PREWORLD_CREATION_OPTION_EYES ? &Echo.eyes_index
						: Request.Target == AC_PREWORLD_CREATION_OPTION_NOSE ? &Echo.nose_index
						: Request.Target == AC_PREWORLD_CREATION_OPTION_MOUTH ? &Echo.mouth_index
						: Request.Target == AC_PREWORLD_CREATION_OPTION_HAIR_STYLE ? &Echo.hair_style_index
						: Request.Target == AC_PREWORLD_CREATION_OPTION_HAIR_COLOR ? &Echo.hair_color_index
						: &Echo.eye_color_index) = Request.Value;
					break;
				case AC_BARBER_OP_SHADE:
					*(Request.Target == AC_BARBER_SHADE_SKIN ? &Echo.skin_shade : &Echo.hair_shade) = Request.Shade;
					break;
				case AC_BARBER_OP_OPTION:
					Session.OptionState = Request.Value != 0 ? (Session.OptionState | (1u << Request.Target))
						: (Session.OptionState & ~(1u << Request.Target));
					break;
				default:
					break;
				}
				++State.StateGeneration;
			}
			Publish();
		}

		template <typename WidgetType>
		WidgetType* Find(const TCHAR* Name) const
		{
			return Cast<WidgetType>(AcUiKitChrome::Resolve(*Window->WidgetTree, nullptr, Name));
		}

		bool IsShown() const { return Window->IsEffectivelyShown(); }

		/** A row's choice as shown ("3 of 4"). */
		FString Choice(const TCHAR* Stepper) const
		{
			const UAcUiStepper* Found = Find<UAcUiStepper>(Stepper);
			return Found ? Found->GetChoiceText().ToString() : TEXT("?");
		}

		void Step(const TCHAR* Stepper, int32 Direction) const
		{
			if (UAcUiStepper* Found = Find<UAcUiStepper>(Stepper))
			{
				if (UAcUiButton* Arrow = Direction < 0 ? Found->GetDecreaseButton() : Found->GetIncreaseButton())
				{
					Arrow->OnClicked.Broadcast();
				}
			}
		}

		void Click(const TCHAR* Name) const
		{
			if (UAcUiButton* Button = Find<UAcUiButton>(Name))
			{
				Button->OnClicked.Broadcast();
			}
		}

		void Toggle(const TCHAR* Name, bool bChecked) const
		{
			if (UAcUiCheckBox* Check = Find<UAcUiCheckBox>(Name))
			{
				Check->SetIsChecked(bChecked);
				Check->OnCheckStateChanged.Broadcast(bChecked);
			}
		}

		bool IsCollapsed(const TCHAR* Name) const
		{
			const UWidget* Widget = Find<UWidget>(Name);
			return !Widget || Widget->GetVisibility() == ESlateVisibility::Collapsed;
		}

		/** One Escape through the window steps, as HandleEscape walks them: the label of the step that consumed it. */
		FString PressEscape() const
		{
			FAcUiEscapeInputs Inputs;
			WindowManager->DescribeEscapeWindows(Inputs.WindowsBottomFirst);
			WindowManager->DescribeEscapeFocus(Inputs);
			TArray<FAcUiEscapeStep> Steps;
			AcUiEscape::BuildEscapePlan(Inputs, Steps);
			for (const FAcUiEscapeStep& Step : Steps)
			{
				if (Step.Kind == EAcUiEscapeStepKind::OpenSystemMenu)
				{
					return AcUiEscape::DescribeStep(Step);
				}
				UObject* Consumer = nullptr;
				bool bOpenSystemMenu = false;
				if (WindowManager->RunEscapeWindowStep(Step, Consumer, &bOpenSystemMenu))
				{
					return AcUiEscape::DescribeStep(Step);
				}
			}
			return FString();
		}

		void Paint() const
		{
			for (int32 Frame = 0; Frame < 3; ++Frame)
			{
				PaintHudLayoutTestViewport(Viewport, FIntPoint(1920, 1080));
			}
		}
	};
}

// The session opens the window, centred on screen, before the look arrives (Apply off, saying why); the barber's
// catalog and look fill it with exactly the creator's face and hair rows (no clothing) and the body options retail
// offers this heritage, labelled for it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBarberOpensTest,
	"Mattekar.UI.Barber.OpensCentredWithFaceAndHair",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBarberOpensTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcBarberTests;
	FBarberFixture Fixture;
	const FAcUiPanelDescriptor* Descriptor = AcUiPanels::FindDescriptor(TEXT("Barber"));
	TestTrue(TEXT("a registered window, centred, closed by its close alone"), Descriptor &&
		Descriptor->Tier == EAcUiTier::Window && Descriptor->DefaultZone == EAcUiZone::ViewportCentre &&
		Descriptor->Control == EAcUiPanelControl::CloseOnly && Descriptor->ToggleAction.IsNone());
	TestEqual(TEXT("named for the player"), AcUiPanels::GetDisplayName(TEXT("Barber")).ToString(), FString(TEXT("Barber")));
	TestFalse(TEXT("no session, no window"), Fixture.IsShown());

	Fixture.Publish(false);
	TestTrue(TEXT("the session opens it"), Fixture.IsShown());
	const UAcUiWindowFrame* Frame = Fixture.Window->GetWindowFrame();
	TestTrue(TEXT("on the kit's frame, titled Barber"), Frame && Frame->GetTitle().ToString() == TEXT("Barber"));
	TestTrue(TEXT("waiting for the look"), !Fixture.IsCollapsed(TEXT("BarberState")) && Fixture.IsCollapsed(TEXT("BarberBody")));
	UAcUiButton* Apply = Fixture.Find<UAcUiButton>(TEXT("BarberApply"));
	if (!TestNotNull(TEXT("Apply is built"), Apply))
	{
		return false;
	}
	TestTrue(TEXT("Apply is off until the look arrives, saying why"), !Apply->GetIsEnabled() &&
		!Apply->GetTooltipText().IsEmpty());

	Fixture.Publish();
	TestTrue(TEXT("the look fills it"), Fixture.IsCollapsed(TEXT("BarberState")) && !Fixture.IsCollapsed(TEXT("BarberBody")));
	TestTrue(TEXT("Apply is on"), Apply->GetIsEnabled() && Apply->GetTooltipText().IsEmpty());
	TArray<FString> Rows;
	TArray<FString> Children;
	if (const UPanelWidget* Panel = Fixture.Find<UPanelWidget>(TEXT("BarberRows")))
	{
		for (const UWidget* Child : Panel->GetAllChildren())
		{
			Children.Add(Child->GetName());
			if (Child->GetName().EndsWith(TEXT("Row")))
			{
				Rows.Add(Child->GetName());
			}
		}
	}
	TestEqual(TEXT("the face and hair rows, in the creator's order"), FString::Join(Rows, TEXT(",")),
		FString(TEXT("CreationEyesRow,CreationEyeColorRow,CreationNoseRow,CreationMouthRow,CreationSkinShadeRow,")
			TEXT("CreationHairStyleRow,CreationHairColorRow,CreationHairShadeRow")));
	const FString Joined = FString::Join(Children, TEXT(","));
	TestFalse(TEXT("no clothing rows"), Joined.Contains(TEXT("Headgear")) || Joined.Contains(TEXT("Shirt")) ||
		Joined.Contains(TEXT("Trousers")) || Joined.Contains(TEXT("Footwear")));
	TestTrue(TEXT("the colour swatches under their rows"), Joined.Contains(TEXT("CreationHairColorRow,CreationHairColorSwatches")));
	TestEqual(TEXT("the echo's eyes"), Fixture.Choice(TEXT("CreationEyes")), FString(TEXT("3 of 4")));
	for (const UAcUiStepper* Stepper : Fixture.Window->GetAppearanceEditor()->GetShownSteppers())
	{
		TestFalse(FString::Printf(TEXT("%s takes no keyboard in a window"), *Stepper->GetName()), Stepper->IsShellFocusable());
	}

	UAcUiCheckBox* Flame = Fixture.Find<UAcUiCheckBox>(TEXT("BarberOption0"));
	TestTrue(TEXT("the offered body option shows, labelled for the heritage"), Flame &&
		!Fixture.IsCollapsed(TEXT("BarberOption0")) && Flame->GetLabel().ToString() == TEXT("No flame") && !Flame->IsChecked());
	TestTrue(TEXT("the others are not offered"), Fixture.IsCollapsed(TEXT("BarberOption1")) &&
		Fixture.IsCollapsed(TEXT("BarberOption2")));
	Fixture.Session.OptionMask = 0u;
	Fixture.Publish();
	TestTrue(TEXT("a heritage with none shows none"), Fixture.IsCollapsed(TEXT("BarberOptions")));
	TestEqual(TEXT("Umbraen: the shadow crown"), UAcBarberWidget::GetBodyOptionLabel(5u, 0).ToString(),
		FString(TEXT("No shadow crown")));
	TestEqual(TEXT("Penumbraen: the shadow crown"), UAcBarberWidget::GetBodyOptionLabel(10u, 0).ToString(),
		FString(TEXT("No shadow crown")));
	TestEqual(TEXT("Empyrean: levitation"), UAcBarberWidget::GetBodyOptionLabel(9u, 0).ToString(), FString(TEXT("No levitation")));

	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted placement check is skipped"));
		return true;
	}
	Fixture.Paint();
	const UWidget* FrameBox = Fixture.Find<UWidget>(TEXT("BarberFrame"));
	if (TestNotNull(TEXT("the frame is built"), FrameBox))
	{
		const FGeometry& Geometry = FrameBox->GetCachedGeometry();
		const FVector2D Centre = Geometry.GetAbsolutePosition() + Geometry.GetAbsoluteSize() * 0.5;
		TestTrue(FString::Printf(TEXT("centred on screen (%s)"), *Centre.ToString()),
			Centre.Equals(FVector2D(960.0, 540.0), 2.0) && Geometry.GetAbsoluteSize().X > 100.0);
	}
	return true;
}

// Each control asks the bridge for its own edit and the row shows it at once: an arrow one CHOOSE with the row's
// kind and index, a swatch the colour's CHOOSE, a shade stop a SHADE, a body option an OPTION. One request is in
// flight at a time; edits made meanwhile coalesce per target and the newest goes once the bridge has answered.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBarberEditsTest,
	"Mattekar.UI.Barber.EditsSendAndShowAtOnce",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBarberEditsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcBarberTests;
	FBarberFixture Fixture;
	Fixture.Publish();

	Fixture.Step(TEXT("CreationEyes"), 1);
	if (!TestEqual(TEXT("an arrow sends one request"), Fixture.Sent.Num(), 1))
	{
		return false;
	}
	const FSentRequest& Eyes = Fixture.Sent[0];
	TestTrue(TEXT("CHOOSE the eyes' next index, for this session"), Eyes.Request.Operation == AC_BARBER_OP_CHOOSE &&
		Eyes.Request.Target == AC_PREWORLD_CREATION_OPTION_EYES && Eyes.Request.Value == 3 &&
		Eyes.BridgeEpoch == Epoch && Eyes.SessionGeneration == 1u);
	TestEqual(TEXT("the row shows it at once"), Fixture.Choice(TEXT("CreationEyes")), FString(TEXT("4 of 4")));

	// While it is in flight: two steps of the nose coalesce into one, the newest.
	Fixture.Step(TEXT("CreationNose"), 1);
	Fixture.Step(TEXT("CreationNose"), 1);
	TestEqual(TEXT("nothing more goes while one is in flight"), Fixture.Sent.Num(), 1);
	TestEqual(TEXT("but the row shows the newest"), Fixture.Choice(TEXT("CreationNose")), FString(TEXT("3 of 3")));
	Fixture.Answer();
	if (!TestEqual(TEXT("the answer lets the coalesced edit go"), Fixture.Sent.Num(), 2))
	{
		return false;
	}
	TestTrue(TEXT("one CHOOSE of the nose, the newest index"), Fixture.Sent[1].Request.Operation == AC_BARBER_OP_CHOOSE &&
		Fixture.Sent[1].Request.Target == AC_PREWORLD_CREATION_OPTION_NOSE && Fixture.Sent[1].Request.Value == 2);
	TestEqual(TEXT("the answered eyes stay"), Fixture.Choice(TEXT("CreationEyes")), FString(TEXT("4 of 4")));
	Fixture.Answer();

	Fixture.Click(TEXT("CreationHairColorSwatch2"));
	if (!TestEqual(TEXT("a swatch sends one request"), Fixture.Sent.Num(), 3))
	{
		return false;
	}
	TestTrue(TEXT("CHOOSE that hair colour"), Fixture.Sent[2].Request.Operation == AC_BARBER_OP_CHOOSE &&
		Fixture.Sent[2].Request.Target == AC_PREWORLD_CREATION_OPTION_HAIR_COLOR && Fixture.Sent[2].Request.Value == 2);
	TestEqual(TEXT("its row shows it"), Fixture.Choice(TEXT("CreationHairColor")), FString(TEXT("3 of 3")));
	Fixture.Answer();

	Fixture.Click(TEXT("CreationHairShadeStop12"));
	if (!TestEqual(TEXT("a shade stop sends one request"), Fixture.Sent.Num(), 4))
	{
		return false;
	}
	TestTrue(TEXT("SHADE the hair to that stop"), Fixture.Sent[3].Request.Operation == AC_BARBER_OP_SHADE &&
		Fixture.Sent[3].Request.Target == AC_BARBER_SHADE_HAIR &&
		AcPreWorldCreationAppearance::ShadeStop(Fixture.Sent[3].Request.Shade, 13) == 12);
	Fixture.Answer();

	Fixture.Toggle(TEXT("BarberOption0"), true);
	if (!TestEqual(TEXT("a body option sends one request"), Fixture.Sent.Num(), 5))
	{
		return false;
	}
	TestTrue(TEXT("OPTION 0 on"), Fixture.Sent[4].Request.Operation == AC_BARBER_OP_OPTION &&
		Fixture.Sent[4].Request.Target == 0u && Fixture.Sent[4].Request.Value == 1);
	const UAcUiCheckBox* Flame = Fixture.Find<UAcUiCheckBox>(TEXT("BarberOption0"));
	TestTrue(TEXT("checked at once"), Flame && Flame->IsChecked());
	Fixture.Answer();
	TestTrue(TEXT("and after the bridge's answer"), Flame && Flame->IsChecked());
	TestEqual(TEXT("nothing else went"), Fixture.Sent.Num(), 5);
	return true;
}

// Apply goes after the edits ahead of it; the window stays (Apply off, the footer saying so) until the session
// closes, which closes it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBarberApplyTest,
	"Mattekar.UI.Barber.ApplyWaitsForTheSessionToClose",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBarberApplyTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcBarberTests;
	FBarberFixture Fixture;
	Fixture.Publish();
	Fixture.bBridgeFree = false;
	Fixture.Step(TEXT("CreationMouth"), 1);
	Fixture.Click(TEXT("BarberApply"));
	TestEqual(TEXT("nothing goes while the bridge is busy"), Fixture.Sent.Num(), 0);
	UAcUiButton* Apply = Fixture.Find<UAcUiButton>(TEXT("BarberApply"));
	TestTrue(TEXT("Apply is off while it runs, saying why"), Apply && !Apply->GetIsEnabled() &&
		!Apply->GetTooltipText().IsEmpty());
	TestFalse(TEXT("the footer says it is under way"), Fixture.Window->GetWindowFrame()->GetStatus().IsEmpty());
	Fixture.bBridgeFree = true;
	Fixture.Tick();
	if (!TestEqual(TEXT("the edit goes first"), Fixture.Sent.Num(), 1))
	{
		return false;
	}
	TestTrue(TEXT("the mouth's CHOOSE"), Fixture.Sent[0].Request.Operation == AC_BARBER_OP_CHOOSE &&
		Fixture.Sent[0].Request.Target == AC_PREWORLD_CREATION_OPTION_MOUTH);
	Fixture.Answer();
	if (!TestEqual(TEXT("then Apply"), Fixture.Sent.Num(), 2))
	{
		return false;
	}
	TestEqual(TEXT("APPLY"), Fixture.Sent[1].Request.Operation, static_cast<uint32>(AC_BARBER_OP_APPLY));
	Fixture.Answer();
	TestTrue(TEXT("the window stays until the session closes"), Fixture.IsShown());
	Fixture.Step(TEXT("CreationEyes"), 1);
	TestEqual(TEXT("no edit is taken after Apply"), Fixture.Sent.Num(), 2);
	Fixture.Session.bOpen = false;
	Fixture.Publish(false);
	TestFalse(TEXT("the session closing closes it"), Fixture.IsShown());
	return true;
}

// Cancel, the frame's close, the window hook and Escape each send retail's Cancel and close the window at once, with
// no question; the same session stays closed, the next opening shows it again. With no window the hook declines.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBarberCancelTest,
	"Mattekar.UI.Barber.CancelClosesAtOnce",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBarberCancelTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcBarberTests;
	FBarberFixture Fixture;
	FAcUiControlOutcome Outcome;
	TestFalse(TEXT("with no window the close hook declines"), Fixture.WindowManager->RunWindowHook(
		TEXT("Barber"), EAcUiControlDecision::CallClose, INDEX_NONE, Outcome));
	const auto LastIsCancel = [&Fixture]()
	{
		return !Fixture.Sent.IsEmpty() && Fixture.Sent.Last().Request.Operation == AC_BARBER_OP_CANCEL;
	};
	const auto Reopen = [&Fixture]()
	{
		++Fixture.Session.SessionGeneration;
		Fixture.Publish();
	};

	Fixture.Publish();
	Fixture.Click(TEXT("BarberCancel"));
	TestTrue(TEXT("Cancel closes it at once"), !Fixture.IsShown());
	TestTrue(TEXT("and sends retail's Cancel"), LastIsCancel());
	Fixture.Publish();
	TestFalse(TEXT("the same session stays closed"), Fixture.IsShown());

	Reopen();
	TestTrue(TEXT("the next opening shows it"), Fixture.IsShown());
	if (const UAcUiWindowFrame* Frame = Fixture.Window->GetWindowFrame(); Frame && Frame->GetCloseButton())
	{
		Frame->GetCloseButton()->OnClicked.Broadcast();
	}
	TestTrue(TEXT("the frame's close cancels the same way"), !Fixture.IsShown() && LastIsCancel());

	Reopen();
	TestEqual(TEXT("Escape closes it"), Fixture.PressEscape(), FString(TEXT("Barber (close)")));
	TestTrue(TEXT("the same way"), !Fixture.IsShown() && LastIsCancel());

	Reopen();
	TestTrue(TEXT("the window hook (ac_ui) closes it"), Fixture.WindowManager->RunWindowHook(TEXT("Barber"),
		EAcUiControlDecision::CallClose, INDEX_NONE, Outcome));
	TestEqual(TEXT("through the domain's Cancel"), Outcome.Via, FString(TEXT("UAcBarberDomain::Cancel")));
	TestTrue(TEXT("closed, Cancel sent"), !Fixture.IsShown() && LastIsCancel());

	// A busy bridge never holds the close: Cancel goes once it is free, and the edits never do.
	Reopen();
	Fixture.bBridgeFree = false;
	Fixture.Step(TEXT("CreationEyes"), 1);
	const int32 Before = Fixture.Sent.Num();
	Fixture.Click(TEXT("BarberCancel"));
	TestFalse(TEXT("closed while the bridge is busy"), Fixture.IsShown());
	Fixture.bBridgeFree = true;
	Fixture.Tick();
	TestTrue(TEXT("Cancel alone goes once it is free"), Fixture.Sent.Num() == Before + 1 && LastIsCancel());
	return true;
}

// A new opening drops the edits not yet sent back to the bridge's look, and they never go.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBarberSessionChangeTest,
	"Mattekar.UI.Barber.SessionChangeDiscardsEdits",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBarberSessionChangeTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcBarberTests;
	FBarberFixture Fixture;
	Fixture.Publish();
	Fixture.bBridgeFree = false;
	Fixture.Step(TEXT("CreationHairStyle"), 1);
	TestEqual(TEXT("the edit shows"), Fixture.Choice(TEXT("CreationHairStyle")), FString(TEXT("2 of 3")));
	++Fixture.Session.SessionGeneration;
	Fixture.Publish();
	TestEqual(TEXT("a new session shows the bridge's look"), Fixture.Choice(TEXT("CreationHairStyle")),
		FString(TEXT("1 of 3")));
	Fixture.bBridgeFree = true;
	Fixture.Tick();
	TestEqual(TEXT("and the old edit never goes"), Fixture.Sent.Num(), 0);
	return true;
}

// A refused edit returns its row (and every edit made on top of it) to the bridge's look, and the footer says so.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBarberRefusedTest,
	"Mattekar.UI.Barber.RefusedEditReturnsToTheEcho",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBarberRefusedTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcBarberTests;
	FBarberFixture Fixture;
	Fixture.Publish();
	Fixture.Step(TEXT("CreationEyes"), 1);
	Fixture.Step(TEXT("CreationNose"), 1);
	TestTrue(TEXT("both show"), Fixture.Choice(TEXT("CreationEyes")) == TEXT("4 of 4") &&
		Fixture.Choice(TEXT("CreationNose")) == TEXT("2 of 3"));
	Fixture.Answer(AC_BARBER_RESULT_REFUSED);
	TestEqual(TEXT("the refused row is the echo again"), Fixture.Choice(TEXT("CreationEyes")), FString(TEXT("3 of 4")));
	TestEqual(TEXT("so is the edit behind it"), Fixture.Choice(TEXT("CreationNose")), FString(TEXT("1 of 3")));
	TestEqual(TEXT("which never goes"), Fixture.Sent.Num(), 1);
	TestFalse(TEXT("the footer says it was not taken"), Fixture.Window->GetWindowFrame()->GetStatus().IsEmpty());
	Fixture.Step(TEXT("CreationEyes"), 1);
	TestTrue(TEXT("the next edit clears it"), Fixture.Window->GetWindowFrame()->GetStatus().IsEmpty() &&
		Fixture.Sent.Num() == 2);
	return true;
}

// The window conforms waiting for the look and with it, its body option shown; the walk reaches its rows, the body
// option, the footer's actions and the frame's close.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitConformanceBarberTest,
	"Mattekar.UI.Kit.Conformance.Barber",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitConformanceBarberTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcBarberTests;
	FBarberFixture Fixture;
	TSet<FString> Walked;
	const auto Report = [this, &Fixture, &Walked](const FString& When)
	{
		TArray<AcUiKitConformance::FFinding> Findings;
		AcUiKitConformance::Check(*Fixture.Window, Findings);
		for (const AcUiKitConformance::FFinding& Finding : Findings)
		{
			AddError(FString::Printf(TEXT("%s: Barber %s: %s"), *When, *Finding.Widget, *Finding.Rule.ToString()));
		}
		TestEqual(FString::Printf(TEXT("%s: the Barber has no conformance finding"), *When), Findings.Num(), 0);
		AcUiKitChrome::ForEachNamedWidgetAndKitControl(*Fixture.Window->WidgetTree,
			[&Walked](UWidget&, const FString& Name) { Walked.Add(Name); });
	};
	Fixture.Publish(false);
	Report(TEXT("waiting"));
	Fixture.Publish();
	Report(TEXT("ready"));
	for (const TCHAR* Expected : {TEXT("CreationEyes"), TEXT("CreationHairColorSwatch0"), TEXT("BarberOption0"),
		TEXT("BarberApply"), TEXT("BarberCancel"), TEXT("WindowClose")})
	{
		TestTrue(FString::Printf(TEXT("the conformance walk reaches %s"), Expected), Walked.Contains(Expected));
	}
	return true;
}

// The Barber's words read clean waiting, ready and after a refusal: no developer text, ids, jargon or shouted capitals.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBarberTextCheckCleanTest,
	"Mattekar.UI.Barber.TextCheckClean",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBarberTextCheckCleanTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcBarberTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the rendered text checks are skipped"));
		return true;
	}
	FBarberFixture Fixture;
	const auto Check = [this, &Fixture](const TCHAR* When)
	{
		Fixture.Paint();
		TArray<FAcUiTextRun> Runs;
		bool bTruncated = false;
		if (const TSharedPtr<SWidget> Slate = Fixture.Window->GetCachedWidget())
		{
			AcUiTextCheck::CollectSlateRuns(*Slate, FVector2D::ZeroVector, Runs, bTruncated);
		}
		for (const FAcUiTextRun& Run : Runs)
		{
			for (const FAcUiTextFinding& Finding : Run.Findings)
			{
				AddError(FString::Printf(TEXT("%s: '%s' is flagged %s ('%s')"), When, *Run.Text,
					*Finding.Rule.ToString(), *Finding.Match));
			}
		}
		TestTrue(FString::Printf(TEXT("%s: the check read the window (%d runs)"), When, Runs.Num()), Runs.Num() >= 3);
	};
	Fixture.Publish(false);
	Check(TEXT("waiting"));
	Fixture.Publish();
	Check(TEXT("ready"));
	Fixture.Step(TEXT("CreationEyes"), 1);
	Fixture.Answer(AC_BARBER_RESULT_REFUSED);
	Check(TEXT("a refusal in the footer"));
	return true;
}

// The window opens at its registry size and its grip stops at the registry minimum.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBarberResizableAtRegistryMinimumTest,
	"Mattekar.UI.Barber.ResizableAtRegistryMinimum",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBarberResizableAtRegistryMinimumTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcBarberTests;
	const FAcUiPanelDescriptor* Descriptor = AcUiPanels::FindDescriptor(TEXT("Barber"));
	if (!TestNotNull(TEXT("the Barber has a registry row"), Descriptor))
	{
		return false;
	}
	TestTrue(TEXT("a small viewport keeps it on screen"),
		UAcBarberWidget::ComputeFirstOpenSize(FVector2D(1024.0, 576.0)).Y <= 576.0 &&
		UAcBarberWidget::ComputeFirstOpenSize(FVector2D(1920.0, 1080.0)).Equals(Descriptor->DefaultSize, 0.5));
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted resize checks are skipped"));
		return true;
	}
	FBarberFixture Fixture;
	Fixture.Publish();
	Fixture.Paint();
	FVector2D Size = FVector2D::ZeroVector;
	TestTrue(FString::Printf(TEXT("at its registry size (%s)"), *Size.ToString()),
		Fixture.Window->GetResizableSize(Size) && Size.Equals(Descriptor->DefaultSize, 0.5));
	FAcHudPanelResizeFacts Facts;
	TSharedPtr<SWidget> Target;
	if (!TestTrue(TEXT("its frame shows a grip"), Fixture.Window->FindLayoutResizePoint(Facts, Target)))
	{
		return false;
	}
	TestTrue(FString::Printf(TEXT("a resize stops at the registry minimum (%s)"), *Facts.MinimumSize.ToString()),
		Facts.MinimumSize.Equals(Descriptor->MinSize, 0.5));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
