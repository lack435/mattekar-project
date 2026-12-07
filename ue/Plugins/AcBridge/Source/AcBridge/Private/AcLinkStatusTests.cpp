#include "AcLinkStatusDomain.h"
#include "AcLinkStatusText.h"
#include "AcLinkStatusWidget.h"

#include "AcBridgeReaderTypes.h"
#include "AcRadar.h"
#include "AcUiPresentation.h"
#include "AcTextStyle.h"
#include "AcUiHudZones.h"
#include "AcUiPanelRegistry.h"
#include "AcUiWindowManager.h"
#include "AcUiZBands.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

#include "AcHudLayoutTestViewport.h"
#include "AcLinkStatusTestAccess.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

// ADR 0039 / ADR 0046 P4-5 (#2219): the link status bands, the shared formatter, the domain's 5 s
// staleness rule and the HUD dot in its zone, the radar's empty top-right corner (#2248).

static FAcLinkStatusState MakeConnectedState(bool bLatency, bool bPingPending)
{
	FAcLinkStatusState State;
	State.bValid = true;
	State.bConnected = true;
	State.bHeartbeatValid = true;
	State.bPacketLossValid = true;
	State.bLatencyValid = bLatency;
	State.bPingPending = bPingPending;
	State.ConnectionState = AC_LINK_CONNECTION_CONNECTED;
	State.LatencyMs = bLatency ? 18u : 0u;
	State.PacketLossPpm = 2500u;
	State.HeartbeatAgeMs = 1500u;
	State.SampleAgeMs = bLatency ? 2000u : 0u;
	return State;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLinkStatusBandsTest,
	"Mattekar.UI.LinkStatus.Bands",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLinkStatusBandsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using EState = EAcLinkConnectionState;
	const auto Band = [](bool bValid, EState State, bool bHeartbeat, int32 AgeMs)
	{
		return AcLinkStatusText::ClassifyBand(bValid, State, bHeartbeat, AgeMs);
	};
	TestTrue(TEXT("4.99 s since the last packet is green"),
		Band(true, EState::Connected, true, 4990) == EAcLinkStatusBand::Good);
	TestTrue(TEXT("5.0 s is yellow"), Band(true, EState::Connected, true, 5000) == EAcLinkStatusBand::Degraded);
	TestTrue(TEXT("19.99 s is still yellow"), Band(true, EState::Connected, true, 19990) == EAcLinkStatusBand::Degraded);
	TestTrue(TEXT("20.0 s is red"), Band(true, EState::Connected, true, 20000) == EAcLinkStatusBand::Bad);
	TestTrue(TEXT("connected with no heartbeat reading yet is green (#2219 decision 2)"),
		Band(true, EState::Connected, false, 0) == EAcLinkStatusBand::Good);
	TestTrue(TEXT("disconnected is red"), Band(true, EState::Disconnected, false, 0) == EAcLinkStatusBand::Bad);
	for (const EState Starting : {EState::Created, EState::Initialized, EState::Connecting})
	{
		TestTrue(FString::Printf(TEXT("starting state %d is yellow"), static_cast<int32>(Starting)),
			Band(true, Starting, false, 0) == EAcLinkStatusBand::Degraded);
	}
	TestTrue(TEXT("an invalid snapshot is grey"), Band(false, EState::Connected, true, 100) ==
		EAcLinkStatusBand::Unavailable);
	TestTrue(TEXT("no model is grey"), AcLinkStatusText::ClassifyBand(nullptr) == EAcLinkStatusBand::Unavailable);
	TestTrue(TEXT("green is the positive role"), AcLinkStatusText::GetBandRole(EAcLinkStatusBand::Good) ==
		AcTextStyle::EAcPaletteRole::Positive);
	TestTrue(TEXT("yellow the warning role"), AcLinkStatusText::GetBandRole(EAcLinkStatusBand::Degraded) ==
		AcTextStyle::EAcPaletteRole::Warning);
	TestTrue(TEXT("red the negative role"), AcLinkStatusText::GetBandRole(EAcLinkStatusBand::Bad) ==
		AcTextStyle::EAcPaletteRole::Negative);
	TestTrue(TEXT("grey the muted text role"), AcLinkStatusText::GetBandRole(EAcLinkStatusBand::Unavailable) ==
		AcTextStyle::EAcPaletteRole::TextMuted);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLinkStatusDescribeTest,
	"Mattekar.UI.LinkStatus.Describe",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLinkStatusDescribeTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FAcLinkStatusText None = AcLinkStatusText::Describe(nullptr);
	TestEqual(TEXT("no model: the menu line"), None.MainLine.ToString(), FString(TEXT("Latency: Unavailable")));
	TestEqual(TEXT("no model: its detail"), None.Detail.ToString(), FString(TEXT("Server link details are unavailable.")));
	TestEqual(TEXT("no model: both, for a screen reader"), None.Accessible.ToString(),
		FString(TEXT("Latency: Unavailable. Server link details are unavailable.")));
	TestTrue(TEXT("no model: grey"), None.Band == EAcLinkStatusBand::Unavailable);

	UAcLinkStatusDomain* Domain = NewObject<UAcLinkStatusDomain>();
	UAcLinkStatusModel* Model = FAcLinkStatusTestAccess::MakeModel(*Domain);
	TestEqual(TEXT("a new model reads unavailable"), AcLinkStatusText::Describe(Model).MainLine.ToString(),
		FString(TEXT("Latency: Unavailable")));

	FAcLinkStatusTestAccess::Apply(*Domain, MakeConnectedState(true, false), 10.0);
	const FAcLinkStatusText Measured = AcLinkStatusText::Describe(Model);
	TestEqual(TEXT("with latency: the menu line"), Measured.MainLine.ToString(), FString(TEXT("Latency: 18 ms")));
	TestEqual(TEXT("with latency: the details"), Measured.Detail.ToString(),
		FString(TEXT("Connection: Connected\nPacket loss: 0.25%\nLast packet: 1.5 s ago\nLatency sample: 2 s ago")));
	TestEqual(TEXT("with latency: the accessible text is the line, then the details"), Measured.Accessible.ToString(),
		Measured.MainLine.ToString() + TEXT(". ") + Measured.Detail.ToString());
	TestTrue(TEXT("with latency: green"), Measured.Band == EAcLinkStatusBand::Good);

	FAcLinkStatusTestAccess::Apply(*Domain, MakeConnectedState(false, false), 11.0);
	const FAcLinkStatusText Unmeasured = AcLinkStatusText::Describe(Model);
	TestEqual(TEXT("without latency: the menu line"), Unmeasured.MainLine.ToString(),
		FString(TEXT("Latency: Unavailable")));
	TestEqual(TEXT("without latency: no sample"), Unmeasured.Detail.ToString(),
		FString(TEXT("Connection: Connected\nPacket loss: 0.25%\nLast packet: 1.5 s ago\nLatency sample: Unavailable")));
	TestTrue(TEXT("without latency: still green"), Unmeasured.Band == EAcLinkStatusBand::Good);

	FAcLinkStatusTestAccess::Apply(*Domain, MakeConnectedState(false, true), 12.0);
	TestEqual(TEXT("ping pending: measuring"), AcLinkStatusText::Describe(Model).Detail.ToString(),
		FString(TEXT("Connection: Connected\nPacket loss: 0.25%\nLast packet: 1.5 s ago\nLatency sample: Measuring...")));

	FAcLinkStatusState Disconnected;
	Disconnected.bValid = true;
	Disconnected.ConnectionState = AC_LINK_CONNECTION_DISCONNECTED;
	FAcLinkStatusTestAccess::Apply(*Domain, Disconnected, 13.0);
	const FAcLinkStatusText Lost = AcLinkStatusText::Describe(Model);
	TestTrue(TEXT("disconnected: red"), Lost.Band == EAcLinkStatusBand::Bad);
	TestEqual(TEXT("disconnected: its details say so, with nothing measured"), Lost.Detail.ToString(),
		FString(TEXT("Connection: Disconnected\nPacket loss: Unavailable\nLast packet: Unavailable\nLatency sample: Unavailable")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLinkStatusStalenessTest,
	"Mattekar.UI.LinkStatus.Staleness",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLinkStatusStalenessTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UAcLinkStatusDomain* Domain = NewObject<UAcLinkStatusDomain>();
	UAcLinkStatusModel* Model = FAcLinkStatusTestAccess::MakeModel(*Domain);
	TestFalse(TEXT("nothing to expire before the first snapshot"), Domain->ExpireIfStale(1000.0));

	FAcLinkStatusTestAccess::Apply(*Domain, MakeConnectedState(true, false), 100.0);
	TestFalse(TEXT("4.99 s after the last snapshot it stays"), Domain->ExpireIfStale(104.99));
	TestTrue(TEXT("and is still green"), Model->IsValid() &&
		AcLinkStatusText::ClassifyBand(Model) == EAcLinkStatusBand::Good);
	TestTrue(TEXT("5 s after it, it is demoted"), Domain->ExpireIfStale(105.0));
	TestFalse(TEXT("to unavailable"), Model->IsValid());
	TestTrue(TEXT("grey on the dot"), AcLinkStatusText::ClassifyBand(Model) == EAcLinkStatusBand::Unavailable);
	TestEqual(TEXT("and unavailable in the System Menu"), AcLinkStatusText::Describe(Model).MainLine.ToString(),
		FString(TEXT("Latency: Unavailable")));
	TestFalse(TEXT("demoted once"), Domain->ExpireIfStale(200.0));

	// The next seq (a fresh snapshot) restores it, and the clock restarts from it.
	FAcLinkStatusTestAccess::Apply(*Domain, MakeConnectedState(true, false), 300.0);
	TestTrue(TEXT("the next snapshot recovers it"), Model->IsValid());
	TestTrue(TEXT("green again"), AcLinkStatusText::ClassifyBand(Model) == EAcLinkStatusBand::Good);
	TestFalse(TEXT("its clock restarted"), Domain->ExpireIfStale(304.0));
	FAcLinkStatusTestAccess::Apply(*Domain, MakeConnectedState(true, false), 304.5);
	TestFalse(TEXT("each fresh snapshot pushes it back"), Domain->ExpireIfStale(309.0));

	// A snapshot out of world, or not valid, clears it at once.
	FAcLinkStatusTestAccess::Apply(*Domain, MakeConnectedState(true, false), 310.0, false);
	TestFalse(TEXT("out of world it is unavailable"), Model->IsValid());
	FAcLinkStatusTestAccess::Apply(*Domain, MakeConnectedState(true, false), 311.0);
	FAcLinkStatusTestAccess::Apply(*Domain, FAcLinkStatusState(), 312.0);
	TestFalse(TEXT("an invalid snapshot is unavailable"), Model->IsValid());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLinkStatusPanelTest,
	"Mattekar.UI.LinkStatus.PanelInZone",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLinkStatusPanelTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FAcUiPanelDescriptor* Descriptor = AcUiPanels::FindDescriptor(TEXT("LinkStatus"));
	if (!TestNotNull(TEXT("registered"), Descriptor))
	{
		return false;
	}
	TestTrue(TEXT("a read-only HUD element in the awareness column, with no key"),
		Descriptor->Tier == EAcUiTier::Hud && Descriptor->Control == EAcUiPanelControl::ReadOnly &&
		Descriptor->DefaultZone == EAcUiZone::AwarenessColumn && Descriptor->ToggleAction.IsNone());
	TestFalse(TEXT("its zone is no longer reserved"), AcUiHudZones::IsReservedId(TEXT("LinkStatus")));
	const FAcUiPanelZ Z = UAcUiWindowManager::ResolvePanelZ(TEXT("LinkStatus"), EAcUiPresentSource::FirstParty);
	TestEqual(TEXT("its own HUD row"), Z.Normal, AcUiZBands::HudZ(AcUiZBands::EHudRow::LinkStatus));

	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted dot is not measured"));
		return true;
	}
	FHudLayoutTestViewport Viewport;
	UAcUiWindowManager* Manager = NewObject<UAcUiWindowManager>();
	UAcLinkStatusWidget* Widget = CreateWidget<UAcLinkStatusWidget>(Viewport.World, UAcLinkStatusWidget::StaticClass());
	if (!TestNotNull(TEXT("the dot is created"), Widget))
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		Widget->RemoveFromParent();
	};
	Manager->Present(Widget);
	TestTrue(TEXT("with no model the dot is grey"), Widget->GetBandForDiagnostics() == EAcLinkStatusBand::Unavailable);
	TestTrue(TEXT("in the muted text colour"),
		Widget->GetDotColorForDiagnostics().Equals(AcTextStyle::Color(AcTextStyle::EAcPaletteRole::TextMuted)));
	TestEqual(TEXT("its tooltip is the menu line, then its detail"), Widget->GetTooltipText().ToString(),
		FString(TEXT("Latency: Unavailable\nServer link details are unavailable.")));

	UAcLinkStatusDomain* Domain = NewObject<UAcLinkStatusDomain>();
	UAcLinkStatusModel* Model = FAcLinkStatusTestAccess::MakeModel(*Domain);
	FAcLinkStatusState Slow = MakeConnectedState(true, false);
	Slow.HeartbeatAgeMs = 6000u;
	FAcLinkStatusTestAccess::Apply(*Domain, Slow, 1.0);
	Widget->ShowStatus(Model);
	TestTrue(TEXT("6 s since the last packet: yellow"), Widget->GetBandForDiagnostics() == EAcLinkStatusBand::Degraded);
	TestTrue(TEXT("in the warning colour"),
		Widget->GetDotColorForDiagnostics().Equals(AcTextStyle::Color(AcTextStyle::EAcPaletteRole::Warning)));
	TestTrue(TEXT("its tooltip starts with the latency"), Widget->GetTooltipText().ToString().StartsWith(TEXT("Latency: 18 ms\n")));

	// #2248: the dot sits in the radar's empty top-right corner, at every viewport and Text Scale. The radar's square
	// is its surface: the frame's top 280 x 280 while the HUD is locked (its drag grip collapsed).
	UAcRadarWidget* Radar = CreateWidget<UAcRadarWidget>(Viewport.World, UAcRadarWidget::StaticClass());
	if (!TestNotNull(TEXT("the radar is created"), Radar))
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		Radar->RemoveFromParent();
	};
	Manager->Present(Radar);
	Radar->SetRadarVisible(true);
	const TOptional<float> PriorScale = AcUiPresentation::GetTextScaleOverride();
	ON_SCOPE_EXIT { AcUiPresentation::SetTextScaleOverride(PriorScale); };
	for (const float Scale : {1.0f, 1.5f})
	{
		AcUiPresentation::SetTextScaleOverride(Scale);
		for (const FIntPoint Size : {FIntPoint(1920, 1080), FIntPoint(1280, 720)})
		{
			for (int32 Frame = 0; Frame < 3; ++Frame)
			{
				PaintHudLayoutTestViewport(Viewport, Size);
			}
			const FAcHudPanelLayoutFacts Facts = Widget->MeasureLayoutFacts();
			const FAcHudPanelLayoutFacts RadarFacts = Radar->MeasureLayoutFacts();
			const FString Case = FString::Printf(TEXT("%dx%d at Text Scale %.1f"), Size.X, Size.Y, Scale);
			if (!TestTrue(Case + TEXT(": the dot and the radar are laid out"), Facts.bHasLiveRect &&
				RadarFacts.bHasLiveRect && Facts.LiveParentSize.Equals(FVector2D(Size), 0.5)))
			{
				return false;
			}
			const FBox2D Rect = Facts.LiveRectLocal;
			FBox2D Zone(ForceInit);
			AcUiHudZones::FindReservedRect(TEXT("LinkStatus"), FVector2D(Size), Zone);
			TestTrue(FString::Printf(TEXT("%s: inside its zone (%.1f,%.1f %.1fx%.1f; zone %.1f,%.1f)"), *Case, Rect.Min.X,
				Rect.Min.Y, Rect.GetSize().X, Rect.GetSize().Y, Zone.Min.X, Zone.Min.Y),
				Rect.Min.X >= Zone.Min.X - 0.5 && Rect.Min.Y >= Zone.Min.Y - 0.5 && Rect.Max.X <= Zone.Max.X + 0.5 &&
				Rect.Max.Y <= Zone.Max.Y + 0.5);
			TestTrue(Case + TEXT(": 24 by 24"), Rect.GetSize().Equals(FVector2D(24.0, 24.0), 0.5));
			const FBox2D Live = RadarFacts.LiveRectLocal;
			const double Side = Live.GetSize().X;
			const FBox2D Square(Live.Min, Live.Min + FVector2D(Side, Side));
			TestEqual(Case + TEXT(": the radar is its 280 square across"), Side, 280.0, 0.5);
			TestTrue(FString::Printf(TEXT("%s: inside the radar's square (dot %.1f,%.1f..%.1f,%.1f; square %.1f,%.1f..%.1f,%.1f)"),
				*Case, Rect.Min.X, Rect.Min.Y, Rect.Max.X, Rect.Max.Y, Square.Min.X, Square.Min.Y, Square.Max.X,
				Square.Max.Y), Rect.Min.X >= Square.Min.X - 0.5 && Rect.Min.Y >= Square.Min.Y - 0.5 &&
				Rect.Max.X <= Square.Max.X + 0.5 && Rect.Max.Y <= Square.Max.Y + 0.5);
			TestTrue(Case + TEXT(": in its top-right corner"),
				Square.Max.X - Rect.Max.X <= 4.5 && Rect.Min.Y - Square.Min.Y <= 4.5);
			const FVector2D Centre = Square.GetCenter();
			const FVector2D Nearest(FMath::Clamp(Centre.X, Rect.Min.X, Rect.Max.X), FMath::Clamp(Centre.Y, Rect.Min.Y,
				Rect.Max.Y));
			const double Clearance = FVector2D::Distance(Centre, Nearest) - Side * 0.5;
			TestTrue(FString::Printf(TEXT("%s: clear of the round plate and its compass letters (%.1f past the rim)"),
				*Case, Clearance), Clearance >= 12.0);
		}
	}
	return true;
}

#endif
