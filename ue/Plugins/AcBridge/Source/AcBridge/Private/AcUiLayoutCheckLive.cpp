#include "AcUiLayoutCheck.h"

#include "AcHudPanel.h"
#include "AcUiPanelRegistry.h"
#include "AcUiTextCheck.h"

#include "Containers/Map.h"
#include "Engine/UserInterfaceSettings.h"
#include "Engine/World.h"

TArray<FIntPoint> AcUiLayoutCheck::GetDefaultResolutions()
{
	return {FIntPoint(1280, 720), FIntPoint(1920, 1080), FIntPoint(2560, 1440), FIntPoint(3840, 2160),
		FIntPoint(1024, 768), FIntPoint(3440, 1440)};
}

TArray<float> AcUiLayoutCheck::GetDefaultUiScales()
{
	return {0.75f, 1.0f, 1.25f, 1.5f};
}

/** The UI scale the game layer applies now: Mattekar writes it as ApplicationScale. */
static float GetLiveUiScale()
{
	return GetDefault<UUserInterfaceSettings>()->ApplicationScale;
}

/** Each text of a shown panel that its box cuts off, in the viewport's layout units. */
static void MeasureContentOverflows(const UAcHudPanel& Panel, const FAcUiPanelState& State,
	const FAcUiSnapshot& Snapshot, TArray<AcUiLayoutCheck::FContentOverflow>& OutOverflows)
{
	if (Snapshot.ViewportPx.X <= 0)
	{
		return;
	}
	const double UnitsPerPx = Snapshot.ViewportUnits.X / Snapshot.ViewportPx.X;
	TArray<FAcUiTextRun> Runs;
	bool bTruncated = false;
	AcUiTextCheck::CollectVisibleRuns(Panel, State, Runs, bTruncated);
	for (const FAcUiTextRun& Run : Runs)
	{
		if (Run.OverflowPx <= 0)
		{
			continue;
		}
		AcUiLayoutCheck::FContentOverflow& Overflow = OutOverflows.AddDefaulted_GetRef();
		Overflow.Text = Run.Text;
		Overflow.Rect = FBox2D(FVector2D(Run.RectPx.Min) * UnitsPerPx, FVector2D(Run.RectPx.Max) * UnitsPerPx);
		Overflow.Shortfall = Run.OverflowPx * UnitsPerPx;
	}
}

/** The DPI curve's own scale at a resolution, with the UI scale divided back out. */
static float GetCurveScale(const FIntPoint& Pixels)
{
	const UUserInterfaceSettings* Settings = GetDefault<UUserInterfaceSettings>();
	const float ApplicationScale = Settings->ApplicationScale;
	const float DpiScale = Settings->GetDPIScaleBasedOnSize(Pixels);
	return ApplicationScale > 0.0f ? DpiScale / ApplicationScale : DpiScale;
}

static AcUiLayoutCheck::FCase MakeUiLayoutCase(const FIntPoint& Pixels, float UiScale)
{
	AcUiLayoutCheck::FCase Case;
	Case.Label = FString::Printf(TEXT("%dx%d@%.2f"), Pixels.X, Pixels.Y, UiScale);
	Case.Pixels = Pixels;
	Case.UiScale = UiScale;
	Case.LayoutSize = AcUiLayoutCheck::LayoutSizeFor(Pixels, GetCurveScale(Pixels), UiScale);
	return Case;
}

bool AcUiLayoutCheck::RunLive(UWorld& World, const FLiveRequest& Request, FReport& OutReport, FString& OutError)
{
	OutReport = FReport();
	OutError.Reset();
	// The registry supplies the live viewport, z-orders, and the one panel enumeration.
	FAcUiSnapshot Snapshot;
	if (!AcUiPanels::Snapshot(World, Snapshot))
	{
		OutError = TEXT("the game world has no game viewport");
		return false;
	}
	TMap<FName, UAcHudPanel*> LivePanels;
	TArray<FName> LiveOrder;
	AcUiPanels::ForEachLivePanel(World, [&LivePanels, &LiveOrder](UAcHudPanel& Panel)
	{
		LivePanels.Add(Panel.GetHudPanelId(), &Panel);
		LiveOrder.Add(Panel.GetHudPanelId());
	});

	TArray<FPanelInput> Inputs;
	const UAcUiWindowManager* WindowManager = UAcUiWindowManager::Get(&World);
	auto AddInput = [&](FName Id, bool bRegistered, EAcUiTier Tier, bool bRequiresPlayerDetach)
	{
		FPanelInput Input;
		Input.Id = Id;
		Input.bRegistered = bRegistered;
		Input.Tier = Tier;
		if (WindowManager != nullptr)
		{
			WindowManager->DescribeDock(Id, Input.Dock);
		}
		const FAcUiPanelState* State = Snapshot.Panels.FindByPredicate(
			[Id](const FAcUiPanelState& Candidate) { return Candidate.Id == Id; });
		if (State != nullptr)
		{
			Input.ZOrder = State->ZOrder;
		}
		if (UAcHudPanel* const* Panel = LivePanels.Find(Id))
		{
			Input.Facts = (*Panel)->MeasureLayoutFacts();
			if (Input.Facts.bShown && State != nullptr)
			{
				MeasureContentOverflows(**Panel, *State, Snapshot, Input.ContentOverflows);
			}
		}
		else
		{
			// Shells are full-viewport surfaces, not placed frames; a detached-only panel waits
			// on a player drag no tool can make; other ids are simply not built yet (a domain
			// creates its window on first use).
			Input.UnmeasuredReason = Tier == EAcUiTier::Shell ? TEXT("shell")
				: bRequiresPlayerDetach ? TEXT("requires_detach") : TEXT("not_constructed");
		}
		Inputs.Add(MoveTemp(Input));
	};
	for (const FAcUiPanelDescriptor& Descriptor : AcUiPanels::GetDescriptors())
	{
		AddInput(Descriptor.Id, true, Descriptor.Tier, Descriptor.bRequiresPlayerDetach);
	}
	for (const FName Id : LiveOrder)
	{
		if (!AcUiPanels::IsListedPanelId(Id))
		{
			// A mod's panel, or a player's chat tab window (registered through the chat-tab row).
			const FAcUiPanelDescriptor* Descriptor = AcUiPanels::FindDescriptor(Id);
			AddInput(Id, Descriptor != nullptr, Descriptor != nullptr ? Descriptor->Tier : EAcUiTier::Hud,
				Descriptor != nullptr && Descriptor->bRequiresPlayerDetach);
		}
	}

	const TArray<FIntPoint> Resolutions = Request.Resolutions.IsEmpty() ? GetDefaultResolutions() : Request.Resolutions;
	const TArray<float> UiScales = Request.UiScales.IsEmpty() ? GetDefaultUiScales() : Request.UiScales;
	TArray<FCase> Cases;
	for (const FIntPoint& Resolution : Resolutions)
	{
		for (const float UiScale : UiScales)
		{
			Cases.Add(MakeUiLayoutCase(Resolution, UiScale));
		}
	}
	// The live case uses the registry's host geometry, so it exists with no panel shown.
	FCase Live;
	Live.Label = TEXT("live");
	Live.Pixels = Snapshot.ViewportPx;
	Live.UiScale = GetLiveUiScale();
	Live.LayoutSize = Snapshot.ViewportUnits;
	Live.bLive = true;
	Cases.Add(Live);

	FOptions Options;
	Options.Source = Request.Source;
	Options.Panels = Request.Panels;
	OutReport = Check(MoveTemp(Inputs), MoveTemp(Cases), Options);
	return true;
}
