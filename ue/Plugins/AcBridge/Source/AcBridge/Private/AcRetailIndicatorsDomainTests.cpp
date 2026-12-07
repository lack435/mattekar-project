#include "AcRetailIndicatorsDomain.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcBridgeReaderTypes.h"
#include "AcBridgeSubsystem.h"
#include "AcCharacterDomain.h"
#include "AcCore/AcUiDialog.h"
#include "AcIndicatorsRetailLayout.h"
#include "AcLinkStatusDomain.h"
#include "AcLinkStatusTestAccess.h"
#include "AcMagicModel.h"
#include "AcOriginalViewUiAppearance.h"
#include "Kit/AcUiItemSlot.h"
#include "AcUiInventoryModel.h"
#include "AcUiModelTestAccess.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Fonts/SlateFontInfo.h"
#include "ac_bridge_protocol.h"

// #5403: retail's floating indicators on Original View's retail UI host (re/wire/ui-indicators.md): the states the
// burden, vitae, mini-game and link indicators take from the models, and the logoff button's question.

// The indicators window as the domain sets it: the last state of each element.
class FAcIndicatorsTestWindow final : public IAcOriginalViewRetailWindow
{
public:
	void SetMeterValue(uint32 ElementId, float Value) override {}
	void SetText(uint32 ElementId, const FString& Text) override {}
	void SetState(uint32 ElementId, uint32 State) override { States.Add(ElementId, State); }
	void SetGhosted(uint32 ElementId, bool bGhosted) override { Ghosted.Add(ElementId, bGhosted); }
	void SetVisible(uint32 ElementId, bool bVisible) override {}
	const FSlateBrush& GetBrush() override { return Brush; }

	TMap<uint32, uint32> States;
	TMap<uint32, bool> Ghosted;

private:
	FSlateBrush Brush;
};

class FAcIndicatorTextAppearance final : public IAcOriginalViewUiAppearance
{
public:
	FAcUiItemArt ResolveItemArt(const FAcUiInventoryItem&, EAcOriginalViewItemArtUse) const override { return {}; }
	FSlateFontInfo ResolveFont(FName, const FSlateFontInfo& Font) const override { return Font; }
	FString FormatRetailText(uint32 Table, uint32 Row, const TMap<uint32, FString>& Values) const override
	{
		Variables.Add(Row, Values);
		return FString::Printf(TEXT("[%u]"), Row);
	}
	mutable TMap<uint32, TMap<uint32, FString>> Variables;
};

static FAcLinkStatusState MakeIndicatorLinkState(bool bConnected, uint32 HeartbeatAgeMs)
{
	FAcLinkStatusState State;
	State.bValid = true;
	State.bConnected = bConnected;
	State.bHeartbeatValid = bConnected;
	State.ConnectionState = bConnected ? AC_LINK_CONNECTION_CONNECTED : AC_LINK_CONNECTION_DISCONNECTED;
	State.HeartbeatAgeMs = bConnected ? HeartbeatAgeMs : 0u;
	return State;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailIndicatorsTest,
	"Mattekar.UI.OriginalView.RetailUiHost.Indicators",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailIndicatorsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	namespace Retail = AcIndicatorsRetail;
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	UAcBridgeSubsystem* Bridge = World->GetSubsystem<UAcBridgeSubsystem>();
	UAcRetailIndicatorsDomain* Domain = Bridge ? Bridge->GetDomain<UAcRetailIndicatorsDomain>() : nullptr;
	UAcUiInventoryModel* Inventory = Bridge ? Bridge->GetInventoryModel() : nullptr;
	UAcCharacterDomain* Character = Bridge ? Bridge->GetDomain<UAcCharacterDomain>() : nullptr;
	UAcLinkStatusDomain* Link = Bridge ? Bridge->GetDomain<UAcLinkStatusDomain>() : nullptr;
	UAcMagicModel* Magic = Bridge ? Bridge->GetMagicModel() : nullptr;
	if (!TestNotNull(TEXT("a game world has the indicators"), Domain) || !TestNotNull(TEXT("the Inventory"), Inventory) ||
		!TestNotNull(TEXT("the character"), Character) || !Character->GetModel() ||
		!TestNotNull(TEXT("and the link status"), Link) || !Link->GetModel() || !TestNotNull(TEXT("the Magic model"), Magic))
	{
		return false;
	}
	const TSharedRef<FAcIndicatorsTestWindow> Window = MakeShared<FAcIndicatorsTestWindow>();
	Domain->Window = Window;
	ON_SCOPE_EXIT { Domain->Release(); };
	const auto StateOf = [&Window](uint32 ElementId) { return Window->States.FindRef(ElementId); };

	// Nothing known yet: the lightest burden, no vitae, no game, and the link good (PostInit's state).
	Domain->SyncIndicators(0.0);
	TestEqual(TEXT("No inventory: the lightest burden"), StateOf(Retail::Burden), Retail::UnencumberedState);
	TestEqual(TEXT("No character: no vitae"), StateOf(Retail::Vitae), Retail::DarkState);
	TestEqual(TEXT("No game: the mini-game indicator is dark"), StateOf(Retail::MiniGame), Retail::DarkState);
	TestTrue(TEXT("No penalty or game: both indicators reject clicks"),
		Window->Ghosted.FindRef(Retail::Vitae) && Window->Ghosted.FindRef(Retail::MiniGame));
	TestEqual(TEXT("No link sample: the link shows good"), StateOf(Retail::LinkStatus), Retail::LinkGoodState);
	TestTrue(TEXT("No snapshot: both effects buttons are ghosted"),
		Window->Ghosted.FindRef(Retail::PositiveEffects) && Window->Ghosted.FindRef(Retail::NegativeEffects));
	FAcMagicEffectValue Effect;
	Effect.SpellId = 1;
	Effect.Classification = EAcMagicEffectClassification::Beneficial;
	FAcUiModelTestAccess::SetMagic(*Magic, {}, {Effect});
	Domain->SyncIndicators(0.05);
	TestTrue(TEXT("A buff enables only the positive button"),
		!Window->Ghosted.FindRef(Retail::PositiveEffects) && Window->Ghosted.FindRef(Retail::NegativeEffects));
	Effect.Classification = EAcMagicEffectClassification::Harmful;
	FAcUiModelTestAccess::SetMagic(*Magic, {}, {Effect});
	Domain->SyncIndicators(0.06);
	TestTrue(TEXT("A debuff enables only the negative button"),
		Window->Ghosted.FindRef(Retail::PositiveEffects) && !Window->Ghosted.FindRef(Retail::NegativeEffects));

	// The burden bands: under one capacity, under two, two or more.
	const auto Carry = [Inventory](int32 Weight, int32 Encumbrance)
	{
		Inventory->ReplaceSnapshot(true, true, 0u, 1u, 1u, 0x50000001u, 1u, Weight, 1500, Encumbrance, 0, 0, 0, 0, 0,
			0, 0, {});
	};
	Carry(1499, 0);
	Domain->SyncIndicators(0.1);
	TestEqual(TEXT("Under capacity"), StateOf(Retail::Burden), Retail::UnencumberedState);
	Carry(1500, 1);
	Domain->SyncIndicators(0.2);
	TestEqual(TEXT("At capacity"), StateOf(Retail::Burden), Retail::EncumberedState);
	Carry(3000, 2);
	Domain->SyncIndicators(0.3);
	TestEqual(TEXT("At twice capacity"), StateOf(Retail::Burden), Retail::OverloadedState);

	// Vitae lights the indicator while the character carries a penalty.
	FAcUiModelTestAccess::SetCharacter(*Character->GetModel(), 10, 0, 0, 0, {}, {}, {}, {}, {},
		FAcCharacterVitae::FromBridge(true, 0.9f, 0u, 0u));
	Domain->SyncIndicators(0.4);
	TestEqual(TEXT("A vitae penalty lights it"), StateOf(Retail::Vitae), Retail::LitState);
	TestFalse(TEXT("And enables its page button"), Window->Ghosted.FindRef(Retail::Vitae));
	FAcIndicatorTextAppearance TextAppearance;
	Domain->BuildPageText(UAcRetailIndicatorsDomain::EPage::Vitae, TextAppearance);
	TestEqual(TEXT("Vitae text uses the current penalty"),
		TextAppearance.Variables.FindRef(73234021u).FindRef(78019172u), FString(TEXT("10")));
	Domain->HandleButtonClicked(Retail::Vitae);
	TestTrue(TEXT("The lit vitae button opens its own page"), Domain->ActivePage == UAcRetailIndicatorsDomain::EPage::Vitae);
	Domain->HandleButtonClicked(Retail::Vitae);
	TestFalse(TEXT("A second click closes it"), Domain->ActivePage.IsSet());
	FAcUiModelTestAccess::SetCharacter(*Character->GetModel(), 10, 0, 0, 0, {}, {}, {}, {}, {});
	Domain->SyncIndicators(0.5);
	TestEqual(TEXT("Full vitae darkens it"), StateOf(Retail::Vitae), Retail::DarkState);
	Domain->HandleButtonClicked(Retail::Vitae);
	TestFalse(TEXT("Without a penalty it cannot open"), Domain->ActivePage.IsSet());
	Domain->HandleButtonClicked(Retail::LinkStatus);
	TestTrue(TEXT("Link opens its page"), Domain->ActivePage == UAcRetailIndicatorsDomain::EPage::Link);
	Domain->HandleButtonClicked(Retail::LinkStatus);
	TestFalse(TEXT("Link toggles closed"), Domain->ActivePage.IsSet());

	// The link, read every four seconds: late over 5 s, failing over 20 s (red, then yellow and red every 0.75 s), lost
	// over 40 s or disconnected; no reading keeps what it shows.
	const auto Hear = [Link](bool bConnected, uint32 AgeMs, double Now)
	{
		FAcLinkStatusTestAccess::Apply(*Link, MakeIndicatorLinkState(bConnected, AgeMs), Now);
	};
	Hear(true, 6000, 1.0);
	FAcLinkStatusState Telemetry = MakeIndicatorLinkState(true, 6000);
	Telemetry.bLatencyValid = true;
	Telemetry.LatencyMs = 37;
	Telemetry.bPacketLossValid = true;
	Telemetry.PacketLossPpm = 12500;
	FAcLinkStatusTestAccess::Apply(*Link, Telemetry, 1.0);
	Domain->BuildPageText(UAcRetailIndicatorsDomain::EPage::Link, TextAppearance);
	TestEqual(TEXT("Link text uses measured loss with two decimals"),
		TextAppearance.Variables.FindRef(212712083u).FindRef(181953395u), FString(TEXT("1.25")));
	TestEqual(TEXT("Link text uses measured whole milliseconds"),
		TextAppearance.Variables.FindRef(224691703u).FindRef(347687u), FString(TEXT("37")));
	Domain->SyncIndicators(3.0);
	TestEqual(TEXT("A late link waits for the next reading"), StateOf(Retail::LinkStatus), Retail::LinkGoodState);
	Domain->SyncIndicators(4.5);
	TestEqual(TEXT("Over 5 s: yellow"), StateOf(Retail::LinkStatus), Retail::LinkLateState);
	Hear(true, 21000, 5.0);
	Domain->SyncIndicators(9.0);
	TestEqual(TEXT("Over 20 s: red as it starts failing"), StateOf(Retail::LinkStatus), Retail::LinkFailingState);
	Domain->SyncIndicators(9.5);
	TestEqual(TEXT("still red within 0.75 s"), StateOf(Retail::LinkStatus), Retail::LinkFailingState);
	Domain->SyncIndicators(9.8);
	TestEqual(TEXT("then yellow"), StateOf(Retail::LinkStatus), Retail::LinkLateState);
	Domain->SyncIndicators(10.6);
	TestEqual(TEXT("then red again"), StateOf(Retail::LinkStatus), Retail::LinkFailingState);
	Hear(true, 41000, 11.0);
	Domain->SyncIndicators(13.5);
	TestEqual(TEXT("Over 40 s: steady red"), StateOf(Retail::LinkStatus), Retail::LinkLostState);
	Hear(true, 500, 14.0);
	Domain->SyncIndicators(18.0);
	TestEqual(TEXT("A fresh heartbeat: green"), StateOf(Retail::LinkStatus), Retail::LinkGoodState);
	Hear(false, 0, 19.0);
	Domain->SyncIndicators(22.5);
	TestEqual(TEXT("Disconnected: steady red"), StateOf(Retail::LinkStatus), Retail::LinkLostState);
	FAcLinkStatusTestAccess::Apply(*Link, FAcLinkStatusState(), 23.0);
	Domain->SyncIndicators(27.0);
	TestEqual(TEXT("No reading keeps what it shows"), StateOf(Retail::LinkStatus), Retail::LinkLostState);

	// The logoff button asks first; No closes the question and leaves the character in the world. An indicator's
	// press asks nothing.
	Domain->HandleButtonClicked(Retail::Burden);
	TestFalse(TEXT("An indicator does not ask to log off"), Domain->bLogoffAsked);
	Domain->HandleButtonClicked(Retail::LogoffButton);
	TestTrue(TEXT("The logoff button asks"), Domain->bLogoffAsked);
	Domain->AnswerLogoffQuestion(AcCore::UiDialogNo);
	TestFalse(TEXT("No closes the question"), Domain->bLogoffAsked);
	return true;
}

#endif
