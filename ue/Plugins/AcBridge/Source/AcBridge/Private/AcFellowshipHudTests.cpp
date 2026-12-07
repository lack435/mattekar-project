#include "AcFellowshipHudWidget.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcLayoutProfileStore.h"
#include "AcLocalSettingsScope.h"
#include "AcSocialDomain.h"
#include "AcSocialModel.h"
#include "AcSocialWidget.h"
#include "AcUiHudZones.h"
#include "AcUiModel.h"
#include "AcUiPanelRegistry.h"
#include "AcUiWindowManager.h"
#include "Kit/AcUiListRow.h"
#include "Kit/AcUiVitalMeter.h"

#include "Blueprint/WidgetTree.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

#include "AcHudLayoutTestViewport.h"
#include "AcUiModelTestAccess.h"

// #2401: the HUD's fellowship element. Its rows from a snapshot (the leader marked, the selection marked, a fellow off
// the radar dimmed), shown only in a fellowship, the Stamina and Mana options (hidden by default, kept in the layout
// profile's `options`, dropped by Reset element), and its clicks (left selects, right opens Social's member actions).
// The Social domain runs without a bridge: its snapshot and selection go through the test access.

namespace AcFellowshipHudTests
{
	constexpr uint32 PlayerIid = 0x50000016u;
	constexpr uint32 LeaderIid = 0x50000013u;
	constexpr uint32 ThirdIid = 0x50000020u;

	FAcFellowshipMemberValue Member(uint32 Iid, const TCHAR* Name, int32 Health, bool bLeader = false)
	{
		FAcFellowshipMemberValue Value;
		Value.ObjectId = Iid;
		Value.Name = Name;
		Value.bLeader = bLeader;
		Value.CurrentHealth = Health;
		Value.MaxHealth = 300;
		Value.CurrentStamina = 200;
		Value.MaxStamina = 400;
		Value.CurrentMana = 100;
		Value.MaxMana = 400;
		return Value;
	}

	TArray<FAcFellowshipMemberValue> ThreeMembers()
	{
		return {Member(LeaderIid, TEXT("+Retwo"), 150, true), Member(PlayerIid, TEXT("+Rethree"), 300),
			Member(ThirdIid, TEXT("Far Fellow"), 75)};
	}

	/** A valid radar showing these contacts. */
	FAcUiRadarState Radar(const TArray<uint32>& Iids)
	{
		FAcUiRadarState State;
		State.bValid = true;
		for (const uint32 Iid : Iids)
		{
			FAcUiRadarContact& Contact = State.Contacts.AddDefaulted_GetRef();
			Contact.ObjectIid = Iid;
		}
		return State;
	}

	/** The element presented with a Social domain and a UI model of its own. */
	struct FFixture
	{
		FHudLayoutTestViewport Viewport;
		UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
		UAcSocialDomain* Domain = FAcUiModelTestAccess::MakeSocialDomain();
		UAcUiModel* UiModel = NewObject<UAcUiModel>();
		UAcFellowshipHudWidget* Hud = nullptr;
		UAcSocialWidget* Social = nullptr;
		TArray<uint32> Selected;

		FFixture()
		{
			Hud = CreateWidget<UAcFellowshipHudWidget>(Viewport.World, UAcFellowshipHudWidget::StaticClass());
			WindowManager->Present(Hud);
			Social = CreateWidget<UAcSocialWidget>(Viewport.World, UAcSocialWidget::StaticClass());
			WindowManager->Present(Social);
			Social->SetSocialDomain(Domain);
			Social->SetSocialOpen(false);
			FAcUiModelTestAccess::SetSocialSurfaces(*Domain, Social, nullptr, nullptr,
				[](const FAcSocialOperationRequest&) { return true; });
			FAcUiModelTestAccess::SetSocialSelect(*Domain, [this](uint32 Iid) { Selected.Add(Iid); });
			Hud->SetModels(Domain, UiModel);
		}

		~FFixture()
		{
			Social->RemoveFromParent();
			Hud->RemoveFromParent();
		}

		void Fellowship(TArray<FAcFellowshipMemberValue> Members) const
		{
			// Read before the move: argument evaluation order is unspecified.
			const bool bNone = Members.IsEmpty();
			FAcUiModelTestAccess::SetSocialFellowship(*Domain->GetModel(), PlayerIid, bNone ? 0u : LeaderIid,
				bNone ? FString() : FString(TEXT("Test")), MoveTemp(Members));
		}

		bool SlotShown(int32 Index) const
		{
			const UWidget* Entry = Hud->WidgetTree->FindWidget(FName(*FString::Printf(TEXT("FellowshipSlot%d"), Index)));
			return Entry && Entry->IsVisible();
		}

		bool MeterShown(int32 Index, EAcUiVital Vital) const
		{
			const UAcUiVitalMeter* Meter = Hud->GetMeter(Index, Vital);
			return Meter && Meter->IsVisible();
		}
	};

	FAcLocalAccountScope Writable(const TCHAR* Token)
	{
		FAcLocalAccountScope Scope;
		Scope.Token = Token;
		Scope.bWritable = true;
		return Scope;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFellowshipHudRowsTest,
	"Mattekar.UI.Social.FellowshipHud.RowsFromSnapshot",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFellowshipHudRowsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcFellowshipHudTests;
	const TArray<FAcFellowshipMemberValue> Members = ThreeMembers();
	TArray<FAcFellowshipHudRow> Rows = AcFellowshipHud::BuildRows(Members, PlayerIid, Radar({LeaderIid}), LeaderIid);
	if (!TestEqual(TEXT("a row per member"), Rows.Num(), 3))
	{
		return false;
	}
	TestTrue(TEXT("in the snapshot's order, with names and vitals"), Rows[0].Name == TEXT("+Retwo") &&
		Rows[1].Name == TEXT("+Rethree") && Rows[2].Name == TEXT("Far Fellow") && Rows[0].CurrentHealth == 150 &&
		Rows[0].MaxHealth == 300 && Rows[2].CurrentMana == 100 && Rows[2].MaxStamina == 400);
	TestTrue(TEXT("the leader marked, and only the leader"), Rows[0].bLeader && !Rows[1].bLeader && !Rows[2].bLeader);
	TestTrue(TEXT("the player's own row known"), Rows[1].bSelf && !Rows[0].bSelf);
	TestTrue(TEXT("the world selection marked"), Rows[0].bSelected && !Rows[1].bSelected && !Rows[2].bSelected);
	TestTrue(TEXT("a fellow the radar shows is in range; the player always is"), !Rows[0].bOutOfRange && !Rows[1].bOutOfRange);
	TestTrue(TEXT("a fellow the radar does not show is out of range"), Rows[2].bOutOfRange);
	Rows = AcFellowshipHud::BuildRows(Members, PlayerIid, FAcUiRadarState(), 0);
	TestTrue(TEXT("no valid radar: no one is dimmed, nothing selected"), !Rows[2].bOutOfRange && !Rows[0].bSelected);

	TArray<FAcFellowshipMemberValue> Ten;
	for (uint32 Index = 0; Index < 10u; ++Index)
	{
		Ten.Add(Member(0x50001000u + Index, TEXT("Fellow"), 10));
	}
	TestEqual(TEXT("never more than nine rows"), AcFellowshipHud::BuildRows(Ten, PlayerIid, FAcUiRadarState(), 0).Num(), 9);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFellowshipHudShownTest,
	"Mattekar.UI.Social.FellowshipHud.ShownOnlyInFellowship",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFellowshipHudShownTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcFellowshipHudTests;
	FFixture Fixture;
	UAcFellowshipHudWidget& Hud = *Fixture.Hud;
	const FAcUiPanelDescriptor* Descriptor = AcUiPanels::FindDescriptor(Hud.GetHudPanelId());
	TestTrue(TEXT("a registered HUD element in the player column"), Descriptor && Descriptor->Tier == EAcUiTier::Hud &&
		Descriptor->DefaultZone == EAcUiZone::PlayerColumn && Hud.TakesElementAppearance() && Hud.CanHideElement() &&
		Hud.CanScaleElement());
	TestEqual(TEXT("named in the player's words"), AcUiPanels::GetDisplayName(Hud.GetHudPanelId()).ToString(),
		FString(TEXT("Fellowship")));
	FAcUiHudZoneSlot Zone;
	TestTrue(TEXT("it has a zone"), AcUiHudZones::FindSlot(Hud.GetHudPanelId(), AcUiHudZones::GReferenceViewport, Zone));

	Fixture.Fellowship({});
	TestFalse(TEXT("no fellowship: hidden"), Hud.IsVisible());
	TestEqual(TEXT("and no rows"), Hud.GetRows().Num(), 0);

	Fixture.Fellowship(ThreeMembers());
	TestTrue(TEXT("in a fellowship: shown"), Hud.IsVisible());
	TestTrue(TEXT("one slot per member, the rest collapsed"), Fixture.SlotShown(0) && Fixture.SlotShown(1) &&
		Fixture.SlotShown(2) && !Fixture.SlotShown(3));
	UAcUiListRow* Leader = Hud.GetRowWidget(0);
	TestTrue(TEXT("the leader's row says so"), Leader && Leader->GetCellText(0).ToString() == TEXT("+Retwo") &&
		Leader->GetCellText(1).ToString() == TEXT("Leader"));
	TestTrue(TEXT("another member's does not"), Hud.GetRowWidget(1)->GetCellText(1).IsEmpty());
	TestEqual(TEXT("the health meter follows the snapshot"), Hud.GetMeter(0, EAcUiVital::Health)->GetCurrent(), 150);

	// A live vital change (the bridge's next snapshot) moves the bar.
	TArray<FAcFellowshipMemberValue> Hurt = ThreeMembers();
	Hurt[0].CurrentHealth = 30;
	Fixture.Fellowship(Hurt);
	TestEqual(TEXT("a new snapshot moves the bar"), Hud.GetMeter(0, EAcUiVital::Health)->GetCurrent(), 30);

	// Dimmed while off the radar, the selection marked.
	FAcUiModelTestAccess::SetRadar(*Fixture.UiModel, Radar({LeaderIid}));
	FAcUiSelection Selection;
	Selection.bValid = true;
	Selection.bHasTarget = true;
	Selection.SelectedIid = LeaderIid;
	FAcUiModelTestAccess::SetSelection(*Fixture.UiModel, Selection);
	Fixture.Fellowship(ThreeMembers());
	TestTrue(TEXT("the fellow off the radar is muted"), Hud.GetRowWidget(2)->IsUnavailable() &&
		!Hud.GetRowWidget(0)->IsUnavailable() && !Hud.GetRowWidget(1)->IsUnavailable());
	TestTrue(TEXT("and its meters faded"), Hud.GetMeter(2, EAcUiVital::Health)->GetRenderOpacity() < 1.0f &&
		FMath::IsNearlyEqual(Hud.GetMeter(0, EAcUiVital::Health)->GetRenderOpacity(), 1.0f));
	TestTrue(TEXT("the selected member shows the selected plate"), Hud.GetRowWidget(0)->IsSelected() &&
		!Hud.GetRowWidget(1)->IsSelected());

	Fixture.Fellowship({});
	TestFalse(TEXT("leaving the fellowship hides it"), Hud.IsVisible());
	FAcUiModelTestAccess::SetSocialUnavailable(*Fixture.Domain->GetModel(), true, false, false, false);
	TestFalse(TEXT("an unavailable fellowship too"), Hud.IsVisible());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFellowshipHudOptionsTest,
	"Mattekar.UI.Social.FellowshipHud.StaminaManaOptions",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFellowshipHudOptionsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcFellowshipHudTests;
	FFixture Fixture;
	UAcFellowshipHudWidget& Hud = *Fixture.Hud;
	TArray<FAcHudElementOption> Options;
	Hud.GetElementOptions(Options);
	TestTrue(TEXT("two options, Stamina then Mana, each Hidden (the default) then Shown"), Options.Num() == 2 &&
		Options[0].Key == TEXT("stamina") && Options[1].Key == TEXT("mana") &&
		Options[0].Caption.ToString() == TEXT("Stamina") && Options[1].Caption.ToString() == TEXT("Mana") &&
		Options[0].Choices.Num() == 2 && Options[0].Choices[0].Value == TEXT("hidden") &&
		Options[0].Choices[1].Value == TEXT("shown") && Options[1].Choices[0].Value == TEXT("hidden"));
	Fixture.Fellowship(ThreeMembers());
	TestTrue(TEXT("by default only health shows"), !Hud.ShowsStamina() && !Hud.ShowsMana() &&
		Fixture.MeterShown(0, EAcUiVital::Health) && !Fixture.MeterShown(0, EAcUiVital::Stamina) &&
		!Fixture.MeterShown(0, EAcUiVital::Mana));

	// Kept in the layout profile: the store writes the option on the element's entry, and Reset element drops it.
	const TCHAR* const Token = TEXT("v1-00000000000000f3");
	constexpr uint32 Gid = 0x50000025u;
	const FString Root = FPaths::Combine(FPaths::AutomationTransientDir(), TEXT("FellowshipHud"),
		FGuid::NewGuid().ToString(EGuidFormats::Digits));
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Root, false, true); };
	FAcLayoutProfileStore Store;
	Store.SetRoot(Root);
	Store.Activate(Writable(Token), Gid);
	TestTrue(TEXT("Stamina shown"), Store.SetPanelOption(Hud.GetHudPanelId(), TEXT("stamina"), TEXT("shown"), 1.0));
	Hud.ApplyLayoutEntry(Store.Find(Hud.GetHudPanelId()));
	TestTrue(TEXT("each member's stamina meter shows, mana still hidden"), Hud.ShowsStamina() && !Hud.ShowsMana() &&
		Fixture.MeterShown(0, EAcUiVital::Stamina) && Fixture.MeterShown(2, EAcUiVital::Stamina) &&
		!Fixture.MeterShown(0, EAcUiVital::Mana));
	TestEqual(TEXT("its value read back"), Hud.GetMeter(0, EAcUiVital::Stamina)->GetCurrent(), 200);
	Store.SetPanelOption(Hud.GetHudPanelId(), TEXT("mana"), TEXT("shown"), 1.0);
	Hud.ApplyLayoutEntry(Store.Find(Hud.GetHudPanelId()));
	TestTrue(TEXT("Mana shown too"), Hud.ShowsMana() && Fixture.MeterShown(1, EAcUiVital::Mana));
	TestTrue(TEXT("written"), Store.Flush());
	{
		// Read back from the file by a fresh store.
		FAcLayoutProfileStore Reader;
		Reader.SetRoot(Root);
		Reader.Activate(Writable(Token), Gid);
		const FAcLayoutEntry* Read = Reader.Find(Hud.GetHudPanelId());
		TestTrue(TEXT("on the element's entry, in its options"), Read && Read->FindOption(TEXT("stamina")) == TEXT("shown") &&
			Read->FindOption(TEXT("mana")) == TEXT("shown"));
		Reader.Deactivate();
	}
	Store.SetPanelOption(Hud.GetHudPanelId(), TEXT("mana"), FString(), 2.0);
	const FAcLayoutEntry* Entry = Store.Find(Hud.GetHudPanelId());
	TestTrue(TEXT("choosing the default drops its member"), Entry && Entry->FindOption(TEXT("mana")).IsEmpty() &&
		Entry->FindOption(TEXT("stamina")) == TEXT("shown"));
	TestTrue(TEXT("Reset element"), Store.ResetPanelElement(Hud.GetHudPanelId(), 3.0));
	Hud.ApplyLayoutEntry(Store.Find(Hud.GetHudPanelId()));
	TestTrue(TEXT("puts both back to hidden"), !Hud.ShowsStamina() && !Hud.ShowsMana() &&
		!Fixture.MeterShown(0, EAcUiVital::Stamina));
	Store.Deactivate();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFellowshipHudClicksTest,
	"Mattekar.UI.Social.FellowshipHud.ClickSelectsRightClickActs",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFellowshipHudClicksTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcFellowshipHudTests;
	FFixture Fixture;
	UAcFellowshipHudWidget& Hud = *Fixture.Hud;
	Fixture.Fellowship(ThreeMembers());
	UAcUiListRow* Row = Hud.GetRowWidget(2);
	if (!TestNotNull(TEXT("the third row is built"), Row))
	{
		return false;
	}
	Row->OnPayloadClicked().Broadcast(*Row, Row->GetPayload());
	TestTrue(TEXT("a left click selects that member in the world"), Fixture.Selected.Num() == 1 &&
		Fixture.Selected[0] == ThirdIid);
	TestFalse(TEXT("and opens nothing"), Fixture.Social->IsSocialOpen());

	Hud.OpenMemberActions(0);
	TestTrue(TEXT("a right click opens Social on its Fellowship tab"), Fixture.Social->IsSocialOpen() &&
		Fixture.Social->GetActiveTab() == 1);
	TestTrue(TEXT("with that member chosen (and selected)"), Fixture.Selected.Num() == 2 &&
		Fixture.Selected[1] == LeaderIid);
	return true;
}

#endif
