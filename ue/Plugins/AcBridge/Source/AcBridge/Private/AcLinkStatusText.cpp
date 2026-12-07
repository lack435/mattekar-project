#include "AcLinkStatusText.h"

#include "Internationalization/Internationalization.h"

EAcLinkStatusBand AcLinkStatusText::ClassifyBand(bool bValid, EAcLinkConnectionState State, bool bHeartbeatValid,
	int32 HeartbeatAgeMs)
{
	if (!bValid)
	{
		return EAcLinkStatusBand::Unavailable;
	}
	switch (State)
	{
	case EAcLinkConnectionState::Disconnected:
		return EAcLinkStatusBand::Bad;
	case EAcLinkConnectionState::Created:
	case EAcLinkConnectionState::Initialized:
	case EAcLinkConnectionState::Connecting:
		return EAcLinkStatusBand::Degraded;
	case EAcLinkConnectionState::Connected:
		break;
	default:
		return EAcLinkStatusBand::Unavailable;
	}
	if (bHeartbeatValid && HeartbeatAgeMs >= BadHeartbeatMs)
	{
		return EAcLinkStatusBand::Bad;
	}
	if (bHeartbeatValid && HeartbeatAgeMs >= DegradedHeartbeatMs)
	{
		return EAcLinkStatusBand::Degraded;
	}
	return EAcLinkStatusBand::Good;
}

EAcLinkStatusBand AcLinkStatusText::ClassifyBand(const UAcLinkStatusModel* Model)
{
	if (!Model)
	{
		return EAcLinkStatusBand::Unavailable;
	}
	return ClassifyBand(Model->IsValid(), Model->GetConnectionState(), Model->HasHeartbeat(), Model->GetHeartbeatAgeMs());
}

FAcLinkStatusText AcLinkStatusText::Describe(const UAcLinkStatusModel* Model)
{
	// Moved verbatim from the System Menu (UAcSettingsWidget::RefreshLinkStatus): its keys stay in
	// the MattekarSettings namespace, so the menu's line and tooltip are unchanged.
	FAcLinkStatusText Out;
	Out.Band = ClassifyBand(Model);
	if (!Model || !Model->IsValid())
	{
		const FText Unavailable = NSLOCTEXT(
			"MattekarSettings", "LatencyUnavailable", "Latency: Unavailable");
		const FText Detail = NSLOCTEXT(
			"MattekarSettings", "LinkStatusUnavailableDetail",
			"Server link details are unavailable.");
		Out.MainLine = Unavailable;
		Out.Detail = Detail;
		Out.Accessible = FText::Format(NSLOCTEXT("MattekarSettings", "LinkAccessibleUnavailable",
			"{0}. {1}"), Unavailable, Detail);
		return Out;
	}

	FText StateText;
	switch (Model->GetConnectionState())
	{
	case EAcLinkConnectionState::Created:
		StateText = NSLOCTEXT("MattekarSettings", "LinkCreated", "Starting"); break;
	case EAcLinkConnectionState::Initialized:
		StateText = NSLOCTEXT("MattekarSettings", "LinkInitialized", "Initialized"); break;
	case EAcLinkConnectionState::Connecting:
		StateText = NSLOCTEXT("MattekarSettings", "LinkConnecting", "Connecting"); break;
	case EAcLinkConnectionState::Connected:
		StateText = NSLOCTEXT("MattekarSettings", "LinkConnected", "Connected"); break;
	case EAcLinkConnectionState::Disconnected:
		StateText = NSLOCTEXT("MattekarSettings", "LinkDisconnected", "Disconnected"); break;
	default:
		StateText = NSLOCTEXT("MattekarSettings", "LinkUnavailable", "Unavailable"); break;
	}

	const FText MainText = Model->HasLatency()
		? FText::Format(NSLOCTEXT("MattekarSettings", "LatencyValue", "Latency: {0} ms"),
			FText::AsNumber(Model->GetLatencyMs()))
		: NSLOCTEXT("MattekarSettings", "LatencyUnavailable", "Latency: Unavailable");

	FNumberFormattingOptions LossFormat;
	LossFormat.MinimumFractionalDigits = 2;
	LossFormat.MaximumFractionalDigits = 2;
	const FText LossText = Model->HasPacketLoss()
		? FText::Format(NSLOCTEXT("MattekarSettings", "PacketLossValue", "{0}%"),
			FText::AsNumber(Model->GetPacketLossPercent(), &LossFormat))
		: NSLOCTEXT("MattekarSettings", "LinkDetailUnavailable", "Unavailable");
	FNumberFormattingOptions AgeFormat;
	AgeFormat.MinimumFractionalDigits = 0;
	AgeFormat.MaximumFractionalDigits = 1;
	const FText HeartbeatText = Model->HasHeartbeat()
		? FText::Format(NSLOCTEXT("MattekarSettings", "HeartbeatAgeValue", "{0} s ago"),
			FText::AsNumber(Model->GetHeartbeatAgeMs() / 1000.0, &AgeFormat))
		: NSLOCTEXT("MattekarSettings", "LinkDetailUnavailable", "Unavailable");
	const FText SampleText = Model->HasLatency()
		? FText::Format(NSLOCTEXT("MattekarSettings", "LatencyAgeValue", "{0} s ago"),
			FText::AsNumber(Model->GetSampleAgeMs() / 1000))
		: (Model->IsPingPending()
			? NSLOCTEXT("MattekarSettings", "LatencyMeasuring", "Measuring...")
			: NSLOCTEXT("MattekarSettings", "LinkDetailUnavailable", "Unavailable"));
	const FText Tooltip = FText::Format(
		NSLOCTEXT("MattekarSettings", "LinkStatusTooltip",
			"Connection: {0}\nPacket loss: {1}\nLast packet: {2}\nLatency sample: {3}"),
		StateText, LossText, HeartbeatText, SampleText);
	Out.MainLine = MainText;
	Out.Detail = Tooltip;
	Out.Accessible = FText::Format(
		NSLOCTEXT("MattekarSettings", "LinkAccessibleDetail", "{0}. {1}"),
		MainText, Tooltip);
	return Out;
}

AcTextStyle::EAcPaletteRole AcLinkStatusText::GetBandRole(EAcLinkStatusBand Band)
{
	switch (Band)
	{
	case EAcLinkStatusBand::Good: return AcTextStyle::EAcPaletteRole::Positive;
	case EAcLinkStatusBand::Degraded: return AcTextStyle::EAcPaletteRole::Warning;
	case EAcLinkStatusBand::Bad: return AcTextStyle::EAcPaletteRole::Negative;
	case EAcLinkStatusBand::Unavailable: break;
	}
	return AcTextStyle::EAcPaletteRole::TextMuted;
}
