#include "AcCoveredWorldRendering.h"

#include "Containers/Map.h"
#include "Engine/GameViewportClient.h"

namespace
{
	struct FAcCoveredViewportState
	{
		int32 CoverCount = 0;
		bool bWasDisabled = false;
	};
}

static TMap<TWeakObjectPtr<UGameViewportClient>, FAcCoveredViewportState> CoveredViewports;

FAcCoveredWorldRendering::~FAcCoveredWorldRendering()
{
	SetViewport(nullptr);
}

void FAcCoveredWorldRendering::SetViewport(UGameViewportClient* Viewport)
{
	if (Viewport && SuspendedViewport.Get() == Viewport)
	{
		return;
	}
	if (FAcCoveredViewportState* State = CoveredViewports.Find(SuspendedViewport))
	{
		if (--State->CoverCount == 0)
		{
			if (UGameViewportClient* Previous = SuspendedViewport.Get())
			{
				Previous->bDisableWorldRendering = State->bWasDisabled;
			}
			CoveredViewports.Remove(SuspendedViewport);
		}
	}
	SuspendedViewport = Viewport;
	if (Viewport)
	{
		FAcCoveredViewportState& State = CoveredViewports.FindOrAdd(SuspendedViewport);
		if (State.CoverCount++ == 0)
		{
			State.bWasDisabled = Viewport->bDisableWorldRendering;
		}
		Viewport->bDisableWorldRendering = true;
	}
}
