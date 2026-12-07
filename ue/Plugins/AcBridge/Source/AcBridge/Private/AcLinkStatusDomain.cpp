#include "AcLinkStatusDomain.h"
#include "AcBridgeReader.h"
#include "AcBridgeSubsystem.h"
#include "AcFrameContext.h"
#include "AcLinkStatusWidget.h"
#include "AcRadarDomain.h"
#include "AcUiWindowManager.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "HAL/PlatformTime.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

static EAcLinkConnectionState ConvertLinkConnectionState(uint32 State)
{
	switch (State)
	{
	case AC_LINK_CONNECTION_CREATED: return EAcLinkConnectionState::Created;
	case AC_LINK_CONNECTION_INITIALIZED: return EAcLinkConnectionState::Initialized;
	case AC_LINK_CONNECTION_CONNECTING: return EAcLinkConnectionState::Connecting;
	case AC_LINK_CONNECTION_CONNECTED: return EAcLinkConnectionState::Connected;
	case AC_LINK_CONNECTION_DISCONNECTED: return EAcLinkConnectionState::Disconnected;
	default: return EAcLinkConnectionState::Unavailable;
	}
}

void UAcLinkStatusDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
	Model = NewObject<UAcLinkStatusModel>(this);
	Model->OnLinkStatusChanged.AddDynamic(this, &UAcLinkStatusDomain::HandleModelChanged);
	Model->SetUnavailable();
}

void UAcLinkStatusDomain::Deinitialize()
{
	TeardownWidget();
	if (Model)
	{
		Model->OnLinkStatusChanged.RemoveDynamic(this, &UAcLinkStatusDomain::HandleModelChanged);
		Model->SetUnavailable();
	}
	Model = nullptr;
	Subsystem = nullptr;
	LastSeq = 0u;
	LastFreshSeconds = -1.0;
}

void UAcLinkStatusDomain::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	(void)Dt;
	if (!Subsystem || !Model)
	{
		return;
	}
	// The dot shows in world only, like the rest of the HUD. It sits in the native radar's free corner, where retail's
	// radar (Original View, #5142) has its move handle and no such dot: there it leaves the HUD, and the System Menu's
	// line still shows the link. The radar domain ticks first.
	const UAcRadarDomain* Radar = Subsystem->GetDomain<UAcRadarDomain>();
	if (Ctx.bInWorld && !(Radar && Radar->IsRetailRadarShown()))
	{
		EnsureWidget();
	}
	else
	{
		TeardownWidget();
	}
	FAcBridgeReader* Reader = Subsystem->GetReader();
	if (!Reader)
	{
		return;
	}
	const double Now = FPlatformTime::Seconds();
	FAcLinkStatusState State;
	bool bRejected = false;
	if (Reader->ReadLinkStatus(LastSeq, State, &bRejected))
	{
		ApplySnapshot(State, Ctx.bInWorld, Now);
	}
	else if (bRejected || !Ctx.bInWorld)
	{
		ClearModel();
	}
	else
	{
		ExpireIfStale(Now);
	}
}

void UAcLinkStatusDomain::ApplySnapshot(const FAcLinkStatusState& State, bool bInWorld, double Now)
{
	if (!Model)
	{
		return;
	}
	if (!State.bValid || !bInWorld)
	{
		ClearModel();
		return;
	}
	LastFreshSeconds = Now;
	Model->Replace(State.bConnected, State.bHeartbeatValid,
		State.bLatencyValid, State.bPacketLossValid, State.bPingPending,
		ConvertLinkConnectionState(State.ConnectionState),
		static_cast<int32>(FMath::Min<uint32>(State.LatencyMs, MAX_int32)),
		static_cast<float>(State.PacketLossPpm) / 10000.0f,
		static_cast<int32>(FMath::Min<uint32>(State.HeartbeatAgeMs, MAX_int32)),
		static_cast<int32>(FMath::Min<uint32>(State.SampleAgeMs, MAX_int32)));
}

bool UAcLinkStatusDomain::ExpireIfStale(double Now)
{
	if (!Model || !Model->IsValid() || LastFreshSeconds < 0.0 || Now - LastFreshSeconds < StaleSeconds)
	{
		return false;
	}
	ClearModel();
	return true;
}

void UAcLinkStatusDomain::ClearModel()
{
	LastFreshSeconds = -1.0;
	if (Model)
	{
		Model->SetUnavailable();
	}
}

void UAcLinkStatusDomain::HandleModelChanged()
{
	if (Widget)
	{
		Widget->ShowStatus(Model);
	}
}

void UAcLinkStatusDomain::OnBridgeLost()
{
	LastSeq = 0u;
	ClearModel();
	TeardownWidget();
}

void UAcLinkStatusDomain::EnsureWidget()
{
	if (Widget)
	{
		return;
	}
	UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	if (!World || !GEngine || !GEngine->GameViewport)
	{
		return;
	}
	Widget = CreateWidget<UAcLinkStatusWidget>(World, UAcLinkStatusWidget::StaticClass());
	if (Widget)
	{
		Widget->ShowStatus(Model);
		UAcUiWindowManager::PresentIn(Subsystem, Widget);
	}
}

void UAcLinkStatusDomain::TeardownWidget()
{
	if (Widget)
	{
		Widget->RemoveFromParent();
		Widget = nullptr;
	}
}
