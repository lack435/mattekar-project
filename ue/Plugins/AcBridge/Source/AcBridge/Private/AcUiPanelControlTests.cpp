#include "AcUiPanelRegistry.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcRetailUiDomain.h"
#include "Misc/AutomationTest.h"

static bool UiResolvesTo(const FAcUiControlResolution& Resolution, EAcUiControlDecision Decision,
	EAcUiControlResult Result, EAcUiControlRefusal Refusal = EAcUiControlRefusal::None)
{
	return Resolution.Decision == Decision && Resolution.Result == Result &&
		Resolution.Refusal == Refusal;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiPanelResolveOpTest,
	"Mattekar.UI.Panels.ResolveOp",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiPanelResolveOpTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using EOp = EAcUiPanelOp;
	using EControl = EAcUiPanelControl;
	using EDecision = EAcUiControlDecision;
	using EResult = EAcUiControlResult;
	using ERefusal = EAcUiControlRefusal;

	TestTrue(TEXT("open on a closed open/close window calls its open function"),
		UiResolvesTo(AcUiPanels::ResolveOp(EOp::Open, EControl::OpenClose, false, false),
			EDecision::CallOpen, EResult::Opened));
	TestTrue(TEXT("open on a closed toggle-only window calls its toggle"),
		UiResolvesTo(AcUiPanels::ResolveOp(EOp::Open, EControl::ToggleOnly, false, false),
			EDecision::CallToggle, EResult::Opened));
	TestTrue(TEXT("open on an open window calls nothing"),
		UiResolvesTo(AcUiPanels::ResolveOp(EOp::Open, EControl::ToggleOnly, true, false),
			EDecision::None, EResult::AlreadyOpen));
	TestTrue(TEXT("open with a tab on an open window still shows the tab"),
		UiResolvesTo(AcUiPanels::ResolveOp(EOp::Open, EControl::ToggleOnly, true, true),
			EDecision::CallShowTab, EResult::AlreadyOpen));
	TestTrue(TEXT("open with a tab on a closed window opens on that tab"),
		UiResolvesTo(AcUiPanels::ResolveOp(EOp::Open, EControl::OpenClose, false, true),
			EDecision::CallShowTab, EResult::Opened));
	TestTrue(TEXT("close on a closed window calls nothing"),
		UiResolvesTo(AcUiPanels::ResolveOp(EOp::Close, EControl::OpenClose, false, false),
			EDecision::None, EResult::AlreadyClosed));
	TestTrue(TEXT("close on an open toggle-only window closes it through the toggle"),
		UiResolvesTo(AcUiPanels::ResolveOp(EOp::Close, EControl::ToggleOnly, true, false),
			EDecision::CallToggle, EResult::Closed));
	TestTrue(TEXT("close on an open open/close window calls its close function"),
		UiResolvesTo(AcUiPanels::ResolveOp(EOp::Close, EControl::OpenClose, true, false),
			EDecision::CallClose, EResult::Closed));
	for (const bool bOpen : {false, true})
	{
		TestTrue(FString::Printf(TEXT("toggle calls the toggle the key calls (open=%d)"), bOpen),
			UiResolvesTo(AcUiPanels::ResolveOp(EOp::Toggle, EControl::OpenClose, bOpen, false),
				EDecision::CallToggle, bOpen ? EResult::Closed : EResult::Opened));
	}
	TestTrue(TEXT("a context-opened window cannot be opened by tooling"),
		UiResolvesTo(AcUiPanels::ResolveOp(EOp::Open, EControl::CloseOnly, true, false),
			EDecision::None, EResult::Refused, ERefusal::RequiresContext));
	TestTrue(TEXT("a context-opened window that is open can be closed"),
		UiResolvesTo(AcUiPanels::ResolveOp(EOp::Close, EControl::CloseOnly, true, false),
			EDecision::CallClose, EResult::Closed));
	TestTrue(TEXT("toggling an open context-opened window closes it"),
		UiResolvesTo(AcUiPanels::ResolveOp(EOp::Toggle, EControl::CloseOnly, true, false),
			EDecision::CallClose, EResult::Closed));
	TestTrue(TEXT("toggling a closed context-opened window would open it: refused"),
		UiResolvesTo(AcUiPanels::ResolveOp(EOp::Toggle, EControl::CloseOnly, false, false),
			EDecision::None, EResult::Refused, ERefusal::RequiresContext));
	for (const EOp Op : {EOp::Open, EOp::Close, EOp::Toggle})
	{
		for (const bool bOpen : {false, true})
		{
			TestTrue(FString::Printf(TEXT("a read-only panel refuses op %d (open=%d)"),
				static_cast<int32>(Op), bOpen),
				UiResolvesTo(AcUiPanels::ResolveOp(Op, EControl::ReadOnly, bOpen, false),
					EDecision::None, EResult::Refused, ERefusal::ReadOnly));
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiPanelGateTest,
	"Mattekar.UI.Panels.Gate",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiPanelGateTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using EOp = EAcUiPanelOp;
	using EControl = EAcUiPanelControl;
	using ERefusal = EAcUiControlRefusal;
	auto Gate = [](EAcUiTier Tier, bool bInWorld, bool bShellOpen, bool bPresentationAllowed)
	{
		FAcUiGateInputs Inputs;
		Inputs.Tier = Tier;
		Inputs.bInWorld = bInWorld;
		Inputs.bShellOpen = bShellOpen;
		Inputs.bPresentationAllowed = bPresentationAllowed;
		return Inputs;
	};
	const FAcUiGateInputs OutOfWorld = Gate(EAcUiTier::Window, false, false, true);
	const FAcUiGateInputs ShellOpen = Gate(EAcUiTier::Window, true, true, true);
	const FAcUiGateInputs WindowOriginalView = Gate(EAcUiTier::Window, true, false, false);
	const FAcUiGateInputs ContextualOriginalView = Gate(EAcUiTier::Contextual, true, false, false);

	TestEqual(TEXT("opening a window out of world is refused not_in_world"),
		AcUiPanels::ResolveGatedOp(EOp::Open, EControl::OpenClose, false, false, OutOfWorld).Refusal,
		ERefusal::NotInWorld);
	TestEqual(TEXT("the System Menu opens out of world"),
		AcUiPanels::ResolveGatedOp(EOp::Open, EControl::OpenClose, false, false,
			Gate(EAcUiTier::Shell, false, false, true)).Decision, EAcUiControlDecision::CallOpen);
	TestEqual(TEXT("opening a window over the System Menu is refused shell_open"),
		AcUiPanels::ResolveGatedOp(EOp::Open, EControl::ToggleOnly, false, false, ShellOpen).Refusal,
		ERefusal::ShellOpen);
	TestEqual(TEXT("opening a window in Original View exclusive is refused"),
		AcUiPanels::ResolveGatedOp(EOp::Open, EControl::OpenClose, false, false, WindowOriginalView).Refusal,
		ERefusal::PresentationNotAllowed);
	TestEqual(TEXT("a contextual window is refused the same way"),
		AcUiPanels::EvaluateGate(ContextualOriginalView), ERefusal::PresentationNotAllowed);
	TestEqual(TEXT("a closed window toggled open over the System Menu is refused"),
		AcUiPanels::ResolveGatedOp(EOp::Toggle, EControl::ToggleOnly, false, false, ShellOpen).Refusal,
		ERefusal::ShellOpen);
	TestEqual(TEXT("opening on a tab while closed is gated"),
		AcUiPanels::ResolveGatedOp(EOp::Open, EControl::ToggleOnly, false, true, ShellOpen).Refusal,
		ERefusal::ShellOpen);
	for (const FAcUiGateInputs& Blocked : {OutOfWorld, ShellOpen, WindowOriginalView})
	{
		const FAcUiControlResolution Toggle =
			AcUiPanels::ResolveGatedOp(EOp::Toggle, EControl::ToggleOnly, true, false, Blocked);
		TestTrue(TEXT("a toggle that closes an open window is never gated"),
			Toggle.Decision == EAcUiControlDecision::CallToggle &&
			Toggle.Result == EAcUiControlResult::Closed && Toggle.Refusal == ERefusal::None);
		const FAcUiControlResolution Close =
			AcUiPanels::ResolveGatedOp(EOp::Close, EControl::OpenClose, true, false, Blocked);
		TestTrue(TEXT("close is never gated"),
			Close.Decision == EAcUiControlDecision::CallClose && Close.Refusal == ERefusal::None);
		const FAcUiControlResolution Context =
			AcUiPanels::ResolveGatedOp(EOp::Close, EControl::CloseOnly, true, false, Blocked);
		TestTrue(TEXT("closing a context window is never gated"),
			Context.Decision == EAcUiControlDecision::CallClose && Context.Refusal == ERefusal::None);
	}
	TestEqual(TEXT("an open window with nothing blocking is not refused"),
		AcUiPanels::EvaluateGate(Gate(EAcUiTier::Window, true, false, true)), ERefusal::None);

	// #5387: while Original View hosts retail's UI, only a window it hosts opens, in the emulated world (no
	// presentation) and over the UI preview's Remastered world (presentation allowed) alike.
	for (const bool bPresentationAllowed : {false, true})
	{
		FAcUiGateInputs Hosted = Gate(EAcUiTier::Window, true, false, bPresentationAllowed);
		Hosted.bRetailUiHosted = true;
		TestEqual(TEXT("a Mattekar window is refused while retail's UI is hosted"),
			AcUiPanels::EvaluateGate(Hosted), ERefusal::PresentationNotAllowed);
		Hosted.bHasRetailWindow = true;
		TestEqual(TEXT("a window whose retail window is hosted opens"),
			AcUiPanels::EvaluateGate(Hosted), ERefusal::None);
	}
	// #5893: hosting retail's UI collapses Mattekar's HUD, so Edit HUD (a HUD-tier panel that opens) is refused there.
	TestEqual(TEXT("Edit HUD opens outside Original View"),
		AcUiPanels::EvaluateGate(Gate(EAcUiTier::Hud, true, false, true)), ERefusal::None);
	FAcUiGateInputs EditHud = Gate(EAcUiTier::Hud, true, false, true);
	EditHud.bRetailUiHosted = true;
	TestEqual(TEXT("Edit HUD is refused while retail's UI is hosted"),
		AcUiPanels::ResolveGatedOp(EOp::Toggle, EControl::OpenClose, false, false, EditHud).Refusal,
		ERefusal::PresentationNotAllowed);
	TestTrue(TEXT("closing an open Edit HUD there is never gated"),
		AcUiPanels::ResolveGatedOp(EOp::Close, EControl::OpenClose, true, false, EditHud).Refusal == ERefusal::None);
	TestFalse(TEXT("Edit HUD has no retail window"), UAcRetailUiDomain::HostsPanel(AcUiPanels::EditHudPanelId));
	TestTrue(TEXT("the inventory's retail window is hosted"), UAcRetailUiDomain::HostsPanel(TEXT("Inventory")));
	TestFalse(TEXT("Mattekar's own chat settings have none"), UAcRetailUiDomain::HostsPanel(TEXT("ChatSettings")));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
