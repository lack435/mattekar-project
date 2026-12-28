#include "AcPaperDollPortraitDomain.h"

#include "AcBridgeLog.h"
#include "AcBridgeReader.h"
#include "AcBridgeSubsystem.h"
#include "AcCharacterPreviewStage.h"
#include "AcFrameContext.h"
#include "AcInventoryDomain.h"
#include "AcInventoryWidget.h"
#include "AcLegacyViewDomain.h"
#include "AcOriginalViewPaperDoll.h"
#include "AcOriginalViewUiAppearance.h"
#include "AcRuntimeContentCacheDomain.h"
#include "AcPaperDollPortrait.h"
#include "AcRuntimeSkeletalCacheDomain.h"
#include "AcUiInventoryModel.h"
#include "AcUiModel.h"
#include "Engine/World.h"
#include "HAL/PlatformTime.h"

/**
 * Retail's selection flash (gmPaperDollUI UpdatePartSelectionLighting): the parts lit full for 0.2 s, then dimmed
 * for 0.2 s, then as they were.
 */
static constexpr float GAcFlashStepSeconds = 0.2f;
static constexpr float GAcFlashBrightIntensity = 1.0f;
static constexpr float GAcFlashDimIntensity = 0.35f;
/** A hovered region's steady light: plainly there, under a selection's flash. */
static constexpr float GAcHoverIntensity = 0.45f;

void UAcPaperDollPortraitDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
}

void UAcPaperDollPortraitDomain::Deinitialize()
{
	Teardown();
	Subsystem = nullptr;
}

void UAcPaperDollPortraitDomain::OnBridgeLost()
{
	Teardown();
}

void UAcPaperDollPortraitDomain::Teardown()
{
	if (UAcInventoryWidget* Widget = ShownOn.Get())
	{
		Widget->SetPortraitFigure(nullptr, nullptr);
	}
	ShownOn.Reset();
	if (Stage != nullptr)
	{
		Stage->Teardown();
	}
	Stage = nullptr;
	ClearRetailDoll();
	SpawnedPlayerGuid = 0u;
	PartSwaps.Reset();
	TextureOverrides.Reset();
	PartTextureChanges.Reset();
	PaletteShifts.Reset();
	Palettes.Reset();
	DressSignature = 0u;
	PartSources.Reset();
	HoveredRegion = 0u;
	FlashRegions = 0u;
	FlashSeconds = -1.0f;
	SeenSelectedIid = 0;
	bReady = false;
	bParked = false;
}

bool UAcPaperDollPortraitDomain::IsPortraitAliveForTooling() const
{
	return Stage != nullptr && Stage->GetActor() != nullptr && !bParked;
}

void UAcPaperDollPortraitDomain::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	UAcInventoryDomain* Inventory = Subsystem ? Subsystem->GetInventoryDomain() : nullptr;
	UAcInventoryWidget* Widget = Inventory ? Inventory->GetInventoryWidget() : nullptr;
	UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	if (!Ctx.bInWorld || Ctx.PlayerGuid == 0u || !Ctx.Frame || !World || !Widget)
	{
		if (Stage || ShownOn.IsValid() || RetailPlayerGuid != 0u)
		{
			Teardown();
		}
		return;
	}
	TickRetailDoll(Ctx, *Widget);
	if (!Widget->IsPortraitShown())
	{
		Park();
		return;
	}
	const FAcAnimatedObjectPresentationFrameV1* Player = Ctx.PresentationFrame().FindObject(Ctx.PlayerGuid);
	const uint32 SetupId = Player ? Player->Object.setup_id : 0u;
	if (SetupId == 0u)
	{
		// Not published this frame: keep what shows.
		return;
	}
	if (Stage == nullptr || SpawnedPlayerGuid != Ctx.PlayerGuid)
	{
		// Another character: the old figure leaves the page (the widget's hover with it), and no hover or flash of
		// the old one carries over to the new.
		if (UAcInventoryWidget* Previous = ShownOn.Get())
		{
			Previous->SetPortraitFigure(nullptr, nullptr);
		}
		HoveredRegion = 0u;
		FlashRegions = 0u;
		FlashSeconds = -1.0f;
		SeenSelectedIid = 0;
		if (Stage != nullptr)
		{
			Stage->Teardown();
		}
		else
		{
			Stage = NewObject<UAcCharacterPreviewStage>(this);
		}
		Stage->SetFraming(EAcCharacterPreviewFraming::Fill, 0u);
		Stage->SetDefaultYawDegrees(AcPaperDollPortrait::DefaultYawDegrees);
		SpawnedPlayerGuid = Ctx.PlayerGuid;
		DressSignature = 0u;
		bReady = false;
	}
	bParked = false;
	// Dress from the player's own entries this frame; an incomplete collection (the frame ran out of palettes)
	// holds the last dress.
	AcPaperDollPortrait::FComposition Composition;
	const TConstArrayView<AcCore::FTextureMapChange> NativeRemaps = Ctx.Reader
		? Ctx.Reader->ReadNativePartTextureChanges(Ctx.Frame->header.frame_index, Ctx.PlayerGuid)
		: TConstArrayView<AcCore::FTextureMapChange>();
	if (AcPaperDollPortrait::CollectObjectComposition(*Ctx.Frame, Ctx.PlayerGuid, Composition, NativeRemaps) &&
		(DressSignature == 0u || Composition.Signature != DressSignature))
	{
		PartSources = AcPaperDollPortrait::CollectPartSources(Composition);
		PartSwaps = MoveTemp(Composition.PartSwaps);
		TextureOverrides = MoveTemp(Composition.TextureOverrides);
		PartTextureChanges = MoveTemp(Composition.PartTextureChanges);
		PaletteShifts = MoveTemp(Composition.PaletteShifts);
		Palettes = MoveTemp(Composition.Palettes);
		// Never 0: the stage takes 0 as "not dressed yet".
		DressSignature = Composition.Signature != 0u ? Composition.Signature : 1u;
	}
	if (DressSignature == 0u)
	{
		return;
	}
	const FVector2D Presented = Widget->GetPortraitPresentedSize();
	Stage->SetPresentedSize(static_cast<float>(Presented.X), static_cast<float>(Presented.Y));
	// A new selection in the Inventory of something worn flashes what it covers (retail's RecvNotice_SetSelectedItem).
	const int64 Selected = Widget->GetSelectedItemIid();
	if (Selected != SeenSelectedIid)
	{
		SeenSelectedIid = Selected;
		if (Selected != 0)
		{
			FlashSelection(Selected);
		}
	}
	UpdateHighlight(Dt);
	Stage->SetFigureScale(Player->Object.scale);
	const FAcCharacterPreviewComposition Dress{PartSwaps, TextureOverrides, PaletteShifts, Palettes, PartTextureChanges};
	Stage->Update(*World, *Subsystem, SetupId, DressSignature, Dress, Dt);
	if (ShownOn.Get() != Widget)
	{
		if (UAcInventoryWidget* Previous = ShownOn.Get())
		{
			Previous->SetPortraitFigure(nullptr, nullptr);
		}
		ShownOn = Widget;
		bReady = false;
	}
	// Handed over once the figure is dressed and captured (#2417: after a park the target still holds the last one).
	if (!bReady && Stage->GetAppliedGeneration() == DressSignature && Stage->GetFigureMaterial() != nullptr)
	{
		bReady = true;
		Widget->SetPortraitFigure(Stage->GetFigureMaterial(), this);
	}
}

void UAcPaperDollPortraitDomain::Park()
{
	if (bParked || Stage == nullptr)
	{
		return;
	}
	// #2417: the band, the portrait or the window was hidden. The figure, its camera and lights, and the target with
	// its last capture are kept (the stage captures only in Update), so showing it again respawns, re-dresses and
	// re-captures nothing that has not changed.
	if (UAcInventoryWidget* Widget = ShownOn.Get())
	{
		Widget->SetPortraitFigure(nullptr, nullptr);
	}
	HoveredRegion = 0u;
	FlashSeconds = -1.0f;
	Stage->SetHighlight({}, 0.0f);
	bReady = false;
	bParked = true;
}

void UAcPaperDollPortraitDomain::TickRetailDoll(const FAcFrameContextV2& Ctx, UAcInventoryWidget& Widget)
{
	if (RetailPlayerGuid != Ctx.PlayerGuid)
	{
		ClearRetailDoll();
		RetailPlayerGuid = Ctx.PlayerGuid;
	}
	if (!Widget.IsRetailWindowShown())
	{
		// #6113: Remastered or a raw stock frame. The doll stays for the next Original View entry, which then has no
		// figure to rebuild; it draws only when updated, so a hidden one costs no render time.
		if (UAcInventoryWidget* Shown = RetailShownOn.Get())
		{
			Shown->SetRetailDollFigure(nullptr, FIntRect(0, 0, 0, 0), nullptr);
		}
		RetailShownOn.Reset();
		return;
	}
	if (RetailShownOn.Get() != &Widget)
	{
		if (UAcInventoryWidget* Previous = RetailShownOn.Get())
		{
			Previous->SetRetailDollFigure(nullptr, FIntRect(0, 0, 0, 0), nullptr);
		}
		RetailShownOn = &Widget;
	}
	const UAcUiInventoryModel* Model = Widget.GetBoundModel();
	UAcRuntimeContentCacheDomain* Cache = Subsystem->GetDomain<UAcRuntimeContentCacheDomain>();
	const bool bPrewarmOnly = !Widget.IsInventoryOpen();
	if (!bPrewarmOnly)
	{
		AcPaperDollPortrait::CollectPartSources(*Ctx.Frame, Ctx.PlayerGuid, RetailPartSources);
	}
	const double Now = FPlatformTime::Seconds();
	const UAcUiModel* UiModel = Subsystem->GetUiModel();
	const int64 PlayerIid = Model ? Model->GetPlayerIid() : 0;
	const int64 ItemIid = Widget.GetSelectedItemIid();
	const int64 Selected = ItemIid != 0 ? ItemIid
		: UiModel && UiModel->GetSelection().SelectedIid == PlayerIid ? PlayerIid : 0;
	if (!bPrewarmOnly && Selected != RetailSelectedIid)
	{
		RetailSelectedIid = Selected;
		RetailFlashStartedSeconds = Now;
		RetailFlashRegions = Selected == 0 || !Model ? 0u
			: Selected == PlayerIid ? AcPaperDollPortrait::WholeFigure
			: AcPaperDollPortrait::CoveredRegions(Model->GetEquippedItems(), Selected, RetailPartSources);
	}
	FIntRect Viewport{};
	FAcOriginalViewDollPose Pose{};
	const UAcLegacyViewDomain* Legacy = Subsystem->GetDomain<UAcLegacyViewDomain>();
	const TSharedPtr<const IAcOriginalViewUiAppearance> Appearance = Legacy ? Legacy->GetNativeUiPreviewAppearance() : nullptr;
	if (!Model || !Model->IsHeritageKnown() || !Cache || !Appearance || !Widget.FindRetailDollViewport(Viewport) ||
		!Appearance->FindPaperDollPose(Model->GetHeritageGroup(), Pose))
	{
		Widget.SetRetailDollFigure(nullptr, Viewport, this);
		return;
	}
	if (!RetailDoll)
	{
		RetailDoll = MakeShared<AcOriginalView::FPaperDoll>();
	}
	const double FlashAge = Now - RetailFlashStartedSeconds;
	const uint32 ActiveFlash = !bPrewarmOnly && FlashAge < 2.0 * GAcFlashStepSeconds ? RetailFlashRegions : 0u;
	UTextureRenderTarget2D* Figure = RetailDoll->UpdateInventory(Ctx, *Cache, Pose, Viewport.Size(),
		ActiveFlash, FlashAge < GAcFlashStepSeconds, bPrewarmOnly);
	Widget.SetRetailDollFigure(Figure, Viewport, this);
}

FString UAcPaperDollPortraitDomain::DescribeRetailFigure() const
{
	return RetailDoll ? RetailDoll->Describe() : FString();
}

void UAcPaperDollPortraitDomain::ClearRetailDoll()
{
	if (UAcInventoryWidget* Widget = RetailShownOn.Get())
	{
		Widget->SetRetailDollFigure(nullptr, FIntRect(0, 0, 0, 0), nullptr);
	}
	RetailShownOn.Reset();
	RetailDoll.Reset();
	RetailPartSources.Reset();
	RetailPlayerGuid = 0u;
	RetailFlashRegions = 0u;
	RetailSelectedIid = 0;
	RetailFlashStartedSeconds = 0.0;
}

int64 UAcPaperDollPortraitDomain::PickRetailWornItem(const UAcInventoryWidget& Widget, uint32 Region) const
{
	const UAcUiInventoryModel* Model = Widget.GetBoundModel();
	return Model && Region != 0u
		? AcPaperDollPortrait::FindUpperWornItem(Model->GetEquippedItems(), Region, RetailPartSources) : 0;
}

TArray<FAcUiInventoryItem> UAcPaperDollPortraitDomain::GetWornItems() const
{
	const UAcInventoryWidget* Widget = ShownOn.Get();
	const UAcUiInventoryModel* Model = Widget != nullptr ? Widget->GetBoundModel() : nullptr;
	return Model != nullptr ? Model->GetEquippedItems() : TArray<FAcUiInventoryItem>();
}

int64 UAcPaperDollPortraitDomain::PickWornItem(const FVector2D& Uv, uint32& OutRegion) const
{
	OutRegion = 0u;
	const UAcRuntimeSkeletalCacheDomain* SkeletalCache =
		Subsystem != nullptr ? Subsystem->GetDomain<UAcRuntimeSkeletalCacheDomain>() : nullptr;
	if (Stage == nullptr || SkeletalCache == nullptr || bParked)
	{
		return 0;
	}
	OutRegion = AcPaperDollPortrait::RegionOfPart(Stage->PickPart(Uv, *SkeletalCache));
	return OutRegion != 0u ? AcPaperDollPortrait::FindUpperWornItem(GetWornItems(), OutRegion, PartSources) : 0;
}

void UAcPaperDollPortraitDomain::SetHoveredRegion(uint32 Region)
{
	HoveredRegion = Region;
}

void UAcPaperDollPortraitDomain::FlashSelection(int64 Iid)
{
	const UAcInventoryWidget* Widget = ShownOn.Get();
	const UAcUiInventoryModel* Model = Widget != nullptr ? Widget->GetBoundModel() : nullptr;
	const bool bPlayer = Model != nullptr && Iid != 0 && Iid == Model->GetPlayerIid();
	const uint32 Regions = bPlayer ? AcPaperDollPortrait::AllRegions
		: AcPaperDollPortrait::CoveredRegions(GetWornItems(), Iid, PartSources);
	if (Regions != 0u)
	{
		FlashRegions = Regions;
		FlashSeconds = 0.0f;
	}
}

void UAcPaperDollPortraitDomain::SelectPlayer(bool bExamine) const
{
	if (const UAcInventoryWidget* Widget = ShownOn.Get())
	{
		SelectPlayerOn(*Widget, bExamine);
	}
}

void UAcPaperDollPortraitDomain::SelectRetailPlayer(UAcInventoryWidget& Widget, bool bExamine) const
{
	Widget.SelectItem(0);
	SelectPlayerOn(Widget, bExamine);
}

void UAcPaperDollPortraitDomain::SelectPlayerOn(const UAcInventoryWidget& Widget, bool bExamine) const
{
	UAcUiModel* UiModel = Subsystem != nullptr ? Subsystem->GetUiModel() : nullptr;
	const UAcUiInventoryModel* Model = Widget.GetBoundModel();
	const int64 PlayerIid = Model != nullptr ? Model->GetPlayerIid() : 0;
	if (UiModel == nullptr || PlayerIid == 0)
	{
		return;
	}
	// Retail's click on the figure where nothing is worn (gmPaperDollUI ListenToElementMessage): the player is
	// selected, and a double-click examines it too.
	UiModel->Select(PlayerIid);
	if (bExamine)
	{
		UiModel->Examine(PlayerIid);
	}
}

void UAcPaperDollPortraitDomain::UpdateHighlight(float Dt)
{
	TArray<int32> Parts;
	float Intensity = 0.0f;
	if (FlashSeconds >= 0.0f)
	{
		FlashSeconds += Dt;
		if (FlashSeconds >= 2.0f * GAcFlashStepSeconds)
		{
			FlashSeconds = -1.0f;
		}
	}
	if (FlashSeconds >= 0.0f)
	{
		AcPaperDollPortrait::AppendRegionParts(FlashRegions, Parts);
		Intensity = FlashSeconds < GAcFlashStepSeconds ? GAcFlashBrightIntensity : GAcFlashDimIntensity;
	}
	else if (HoveredRegion != 0u)
	{
		AcPaperDollPortrait::AppendRegionParts(HoveredRegion, Parts);
		Intensity = GAcHoverIntensity;
	}
	Stage->SetHighlight(Parts, Intensity);
}
