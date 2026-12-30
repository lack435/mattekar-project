#include "AcNameplateDomain.h"

#include "AcActionBarDomain.h"
#include "AcBridgeLog.h"
#include "AcBridgeReader.h"
#include "AcBridgeSubsystem.h"
#include "AcEffectEstimates.h"
#include "AcFrameContext.h"
#include "AcLegacyViewDomain.h"
#include "AcMagicModel.h"
#include "AcNameplateModel.h"
#include "AcObjectMirror.h"
#include "AcSettingsModel.h"
#include "AcSocialDomain.h"
#include "AcSocialModel.h"
#include "AcSpellIconArt.h"
#include "AcTeleportGate.h"
#include "AcTextStyle.h"
#include "AcUiModel.h"
#include "AcUiZBands.h"
#include "AcWorldOverlayAnchor.h"
#include "MattekarPlayerSettings.h"
#include "Kit/AcUiKitMetrics.h"
#include "Util/AcManifest.h"

#include "Camera/PlayerCameraManager.h"
#include "CollisionQueryParams.h"
#include "Components/MeshComponent.h"
#include "Engine/EngineTypes.h"
#include "Engine/GameViewportClient.h"
#include "Engine/HitResult.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/Actor.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformTime.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "UObject/Package.h"
#include "UObject/ObjectKey.h"
#include "UObject/StrongObjectPtr.h"
#include "HAL/IConsoleManager.h"
#include "Rendering/DrawElements.h"
#include "Rendering/SlateRenderer.h"
#include "Styling/CoreStyle.h"
#include "Widgets/SLeafWidget.h"

static TAutoConsoleVariable<int32> CVarNameplates(
	TEXT("ac.Nameplates"), 1,
	TEXT("Diagnostic master switch for floating nameplates (#2340). 0 hides them whatever Settings > Interface ")
	TEXT("says; 1 (the default) leaves them to those rows."),
	ECVF_Default);

static TAutoConsoleVariable<int32> CVarNameplateDeclutter(
	TEXT("ac.NameplateDeclutter"), 1,
	TEXT("Diagnostic switch for the nameplates' crowd declutter (#2394). 0 draws every plate at its true place, ")
	TEXT("overlapping, for a before/after comparison; 1 (the default) lifts or drops plates that would overlap."),
	ECVF_Default);

static TAutoConsoleVariable<int32> CVarNameplateBackground(
	TEXT("ac.NameplateBackground"), 0,
	TEXT("Diagnostic switch for the nameplates' dark plate (#2411). 0 (the default) draws the name outlined over a ")
	TEXT("keylined health bar with no plate; 1 draws #2340's dark plate behind them, as before, for a comparison. Not a ")
	TEXT("player setting."),
	ECVF_Default);

#if !UE_BUILD_SHIPPING
static TAutoConsoleVariable<float> CVarNameplateEffectIconPreview(
	TEXT("ac.NameplateEffectIconPreview"), -1.0f,
	TEXT("Diagnostic preview of the estimated effects' icon size (#7818), for captures, never saved. Below 0 (the ")
	TEXT("default) follows Settings > Interface; a percent (75 to 200) draws them that size and shows My Casts while ")
	TEXT("Estimated Effects is Off."),
	ECVF_Default);
#endif

/** #7818: the icon-size preview, in percent, the console asks for, if any (never in shipping builds). */
static bool AcEffectIconPreview(float& OutPercent)
{
#if UE_BUILD_SHIPPING
	return false;
#else
	const float Preview = CVarNameplateEffectIconPreview.GetValueOnGameThread();
	if (!FMath::IsFinite(Preview) || Preview < 0.0f)
	{
		return false;
	}
	OutPercent = Preview;
	return true;
#endif
}

/** What the domain remembers between frames. */
struct FAcNameplateMemory
{
	AcNameplates::FHealthCache Health;
	TMap<int64, AcNameplates::FSight> Sights;
	/** The last radar accent seen per creature, so a plate keeps its colour past the radar's 75 m. */
	TMap<int64, FLinearColor> Accents;
	/** The screen-space declutter's slots from the last paint (#2394); only the paint uses it. */
	AcNameplates::FDeclutter Declutter;
	/** #2345: the player's spells (spell_effects.json), read once on first need. */
	AcEffectEstimates::FSpellTable Spells;
	bool bSpellsTried = false;
	/** #2345: the estimated effects on every creature. */
	AcEffectEstimates::FBook Estimates;
	/** #2345: the objects the player selected lately, newest first, and when each stopped being the selection. */
	TArray<TPair<uint32, double>> RecentSelections;
	/** #2345 S2: own Magic lines waiting for their target's script, and scripts waiting for a line. */
	AcEffectEstimates::FCastPairing Pairing;
	/** #2345 S2: the play-script-type ring's cursor (~0u: baseline on the next read). */
	uint32 ScriptTypeLastSeq = ~0u;
	/** #2345 S3: the Magic snapshot generation the own-cast duration factor was last read from (-1: none). */
	int64 CalibratedGeneration = -1;
	/** #2345 S3: whether this session has read a factor yet (the first is logged even when it is 1). */
	bool bOwnFactorRead = false;
	/** #2345: each spell icon's greyed instance (the drain's spent band), kept across paints. */
	TMap<uint64, TStrongObjectPtr<UMaterialInstanceDynamic>> GreyIcons;
	/** #7821: each Reversed rim's greyed copy (the spent band's), kept across paints. */
	TMap<FObjectKey, TStrongObjectPtr<UMaterialInstanceDynamic>> GreyRims;
	/** #2345: each plate's estimated-effects row at the last paint, in Slate's absolute space (the tooltip's hover). */
	TArray<TPair<uint32, FSlateRect>> RowHits;
};

/** #2345: a cast's selection is remembered this long after it changes (a cast takes a few seconds to land). */
static constexpr double GEstimateSelectionMemorySeconds = 10.0;
/** #2345: retail's Magic chat type (ACE ChatMessageType.Magic). */
static constexpr int32 GMagicChatType = 0x07;
/** #2345: the "+N" after the icons: its size. */
static constexpr int32 GMoreFontSize = 9;
/** #2345 S2: an observed estimate's icon opacity against an own cast's (the user's "dimmed"). */
static constexpr float GObservedIconOpacity = 0.55f;

/** #2345: the kit's desaturate material (the effect pins' drain), loaded once; null when missing (a scrim instead). */
static UMaterialInterface* AcNameplateDesaturateMaterial()
{
	static TWeakObjectPtr<UMaterialInterface> Material;
	static bool bTried = false;
	if (!Material.IsValid() && !bTried)
	{
		bTried = true;
		Material = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Mattekar/UI/M_ItemDesaturate.M_ItemDesaturate"));
	}
	return Material.Get();
}

/** #2345: the "+N" font: the badge face, outlined like the name. */
/** The "+N" after the icons; Scale (#7818) grows it with the player's Effect Icon Size. */
static FSlateFontInfo AcNameplateMoreFont(float Opacity, float Scale)
{
	FSlateFontInfo Font = AcTextStyle::Font(AcTextStyle::EAcTextRole::Badge, AcTextStyle::EAcTextSurface::Hud,
		FMath::Max(1, FMath::RoundToInt32(static_cast<float>(GMoreFontSize) * Scale)));
	Font.OutlineSettings.OutlineSize = 1;
	Font.OutlineSettings.OutlineColor = FLinearColor(0.0f, 0.0f, 0.0f, 0.9f * Opacity);
	return Font;
}

// The name's size, layout units before UI Scale (the overlay's geometry carries it); AcNameplates::ShapePlate
// places the name and the bar.
static constexpr int32 GNameFontSize = 12;
/** The name's dark outline with no plate behind it (#2411): the floating combat text's, a step thinner for 12 pt. */
static constexpr int32 GNameOutlineSize = 1;
static constexpr float GNameOutlineAlpha = 0.9f;
/** The bar's dark keyline with no plate behind it (#2411). */
static constexpr float GKeylineAlpha = 0.85f;
/** The gap between the head and the plate's bottom edge. */
static constexpr float GPlateLift = 6.0f;
/** A remembered bar draws at this share of its opacity (the user's 5: dimmed). */
static constexpr float GStaleBarOpacity = 0.45f;
/** The sight line ends this share of the head height below the top, inside the creature's upper body. */
static constexpr double GSightPointDrop = 0.2;

/** The fill colour a health fraction takes: positive, then warning under half, negative under a quarter. */
static FLinearColor AcNameplateHealthColor(float Fraction)
{
	return Fraction >= 0.5f ? AcTextStyle::Positive() : Fraction >= 0.25f ? AcTextStyle::Warning() : AcTextStyle::Negative();
}

/** False for an actor the client is not drawing (NODRAW hides every mesh) or one hidden outright. */
static bool AcIsActorDrawn(const AActor& Actor)
{
	if (Actor.IsHidden())
	{
		return false;
	}
	for (const UActorComponent* Component : Actor.GetComponents())
	{
		const UMeshComponent* Mesh = Cast<UMeshComponent>(Component);
		if (Mesh && Mesh->GetVisibleFlag())
		{
			return true;
		}
	}
	// No visible mesh: NODRAW, or a creature still composing.
	return false;
}

class SAcNameplates final : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SAcNameplates) {}
		SLATE_ARGUMENT(TWeakObjectPtr<const UAcNameplateDomain>, Owner)
	SLATE_END_ARGS()

	void Construct(const FArguments& Args)
	{
		Owner = Args._Owner;
		SetVisibility(EVisibility::HitTestInvisible);
		ForceVolatile(true); // the creatures and the camera move every frame
	}

	virtual FVector2D ComputeDesiredSize(float) const override
	{
		return FVector2D::ZeroVector;
	}

	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry,
		const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements,
		int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override
	{
		const UAcNameplateDomain* Domain = Owner.Get();
		if (!Domain || !FSlateApplication::IsInitialized())
		{
			return LayerId;
		}
		return Domain->PaintPlates(AllottedGeometry, OutDrawElements, LayerId,
			InWidgetStyle.GetColorAndOpacityTint().A);
	}

private:
	TWeakObjectPtr<const UAcNameplateDomain> Owner;
};

UAcNameplateDomain::UAcNameplateDomain() = default;
UAcNameplateDomain::~UAcNameplateDomain() = default;

void UAcNameplateDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
	Mirror = Owner.GetDomain<UAcObjectMirror>();
	Social = Owner.GetDomain<UAcSocialDomain>();
	LegacyView = Owner.GetDomain<UAcLegacyViewDomain>();
	TeleportGate = Owner.GetDomain<UAcTeleportGate>();
	ActionBar = Owner.GetDomain<UAcActionBarDomain>();
	UiModel = Owner.GetUiModel();
	Memory = MakeShared<FAcNameplateMemory>();
	if (UiModel)
	{
		UiModel->OnSystemMessage.AddUniqueDynamic(this, &UAcNameplateDomain::HandleSystemMessage);
	}
}

void UAcNameplateDomain::Deinitialize()
{
	TeardownOverlay();
	ResetAll();
	Memory.Reset();
	if (UiModel)
	{
		UiModel->OnSystemMessage.RemoveDynamic(this, &UAcNameplateDomain::HandleSystemMessage);
	}
	ActionBar = nullptr;
	UiModel = nullptr;
	TeleportGate = nullptr;
	LegacyView = nullptr;
	Social = nullptr;
	Mirror = nullptr;
	Subsystem = nullptr;
}

void UAcNameplateDomain::OnBridgeLost()
{
	TeardownOverlay();
	ResetAll();
}

void UAcNameplateDomain::ResetAll()
{
	Plates.Reset();
	if (Memory)
	{
		Memory->Health.Clear();
		Memory->Sights.Reset();
		Memory->Accents.Reset();
		Memory->Declutter.Clear();
		Memory->Estimates.Clear();
		Memory->RecentSelections.Reset();
		Memory->RowHits.Reset();
		Memory->Pairing.Reset();
		Memory->ScriptTypeLastSeq = ~0u;
		// #2345 S3: the factor is the character's; out of world it may be another character next.
		Memory->Estimates.SetOwnDurationFactor(1.0);
		Memory->CalibratedGeneration = -1;
		Memory->bOwnFactorRead = false;
	}
}

bool UAcNameplateDomain::IsPresentationSuppressed() const
{
	// Original View owns the HUD even in its UI-only preview. The portal tunnel also suppresses plates.
	if (LegacyView && LegacyView->GetHudPresentationMode() != EAcLegacyViewMode::Remastered)
	{
		return true;
	}
	// The world's first frame is dispatched before portal space begins to cover it.
	return TeleportGate && (TeleportGate->IsHolding() || TeleportGate->IsEntryAhead());
}

void UAcNameplateDomain::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	const UMattekarPlayerSettings* Settings = UMattekarPlayerSettings::Get();
	const bool bAnyToggle = !Settings || Settings->GetNameplateHostiles() || Settings->GetNameplatePlayers() ||
		Settings->GetNameplateNpcs();
	if (CVarNameplates.GetValueOnGameThread() == 0 || !bAnyToggle || !Ctx.bInWorld || !UiModel || !Mirror || !Memory)
	{
		// Out of world (and so before OnBridgeLost reaps it) or switched off: nothing shows or is remembered.
		TeardownOverlay();
		ResetAll();
		return;
	}
	TSet<int64> FellowIids;
	if (const UAcSocialModel* SocialModel = Social ? Social->GetModel() : nullptr)
	{
		for (const FAcFellowshipMemberValue& Member : SocialModel->GetFellowshipMembers())
		{
			if (Member.ObjectId != 0 && Member.ObjectId != static_cast<int64>(Ctx.PlayerGuid))
			{
				FellowIids.Add(Member.ObjectId);
			}
		}
	}
	UpdateHealth(Ctx, Dt, FellowIids);
	UpdateEstimates(Ctx);
	if (IsPresentationSuppressed())
	{
		Plates.Reset();
		TeardownOverlay();
		return;
	}
	BuildPlates(Ctx, FellowIids);
	EnsureOverlay();
}

void UAcNameplateDomain::UpdateHealth(const FAcFrameContextV2& Ctx, float Dt, const TSet<int64>& FellowIids)
{
	ClockSeconds += FMath::Max(Dt, 0.0f);
	AcNameplates::FHealthCache& Health = Memory->Health;
	const FAcUiSelection& Selection = UiModel->GetSelection();
	if (Selection.bValid && Selection.bHasTarget && Selection.bHealthValid && Selection.SelectedIid != 0)
	{
		Health.ReportLive(Selection.SelectedIid, Selection.HealthFraction, ClockSeconds);
	}
	if (const UAcSocialModel* SocialModel = Social ? Social->GetModel() : nullptr)
	{
		for (const FAcFellowshipMemberValue& Member : SocialModel->GetFellowshipMembers())
		{
			if (FellowIids.Contains(Member.ObjectId) && Member.MaxHealth > 0)
			{
				Health.ReportLive(Member.ObjectId,
					static_cast<float>(Member.CurrentHealth) / static_cast<float>(Member.MaxHealth), ClockSeconds);
			}
		}
	}
	TSet<int64> Present;
	const FAcNameplateRoster& Roster = UiModel->GetNameplates();
	if (Roster.bValid)
	{
		for (const FAcNameplate& Entry : Roster.Entries)
		{
			Present.Add(Entry.ObjectIid);
		}
	}
	Health.EndFrame(ClockSeconds, Present, Roster.bValid);
}

void UAcNameplateDomain::BuildPlates(const FAcFrameContextV2& Ctx, const TSet<int64>& FellowIids)
{
	Plates.Reset();
	++FrameCounter;
	const FAcNameplateRoster& Roster = UiModel->GetNameplates();
	UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	const APlayerController* Controller = World ? World->GetFirstPlayerController() : nullptr;
	if (!Roster.bValid || !World || !Controller || !Controller->PlayerCameraManager)
	{
		Memory->Sights.Reset();
		return;
	}
	const UMattekarPlayerSettings* Settings = UMattekarPlayerSettings::Get();
	AcNameplates::FToggles Toggles;
	EAcNameplateVisibility Mode = EAcNameplateVisibility::LineOfSightAndHurt;
	float MaxDistance = FMattekarLocalSettingsValues::DefaultNameplateDistance;
	if (Settings)
	{
		Toggles.bHostiles = Settings->GetNameplateHostiles();
		Toggles.bPlayers = Settings->GetNameplatePlayers();
		Toggles.bNpcs = Settings->GetNameplateNpcs();
		Mode = Settings->GetNameplateVisibility();
		MaxDistance = Settings->GetNameplateDistance();
	}
	const FAcUiSelection& Selection = UiModel->GetSelection();
	const int64 SelectedIid = Selection.bValid && Selection.bHasTarget ? Selection.SelectedIid : 0;
	const bool bTraceSight = AcNameplates::NeedsSight(Mode);
	const bool bEstimates = AreEstimatesWanted();
	const double Now = FPlatformTime::Seconds();

	// Pass 1: whose plates are wanted, in range and drawn, nearest first.
	struct FWork
	{
		const FAcNameplate* Entry = nullptr;
		AActor* Actor = nullptr;
		FVector HeadOffset = FVector::ZeroVector;
		bool bSelected = false;
	};
	TArray<FWork> Work;
	TMap<int64, AcNameplates::FSight> KeptSights;
	for (const FAcNameplate& Entry : Roster.Entries)
	{
		const int64 Iid = Entry.ObjectIid;
		if (Iid == 0 || Iid == static_cast<int64>(Ctx.PlayerGuid) || Entry.Name.IsEmpty())
		{
			continue; // never yourself; never a plate with no name (never an id)
		}
		const bool bSelected = Iid == SelectedIid;
		const AcNameplates::EGroup Group = AcNameplates::ClassifyGroup(Entry.Relation, FellowIids.Contains(Iid));
		if (!AcNameplates::IsWanted(Group, Toggles, bSelected) || (!bSelected && Entry.DistanceMeters >= MaxDistance))
		{
			continue;
		}
		AActor* Actor = Mirror->FindMirroredActor(Entry.ObjectIid);
		if (!Actor || !AcIsActorDrawn(*Actor))
		{
			continue;
		}
		FWork& Item = Work.AddDefaulted_GetRef();
		Item.Entry = &Entry;
		Item.Actor = Actor;
		Item.HeadOffset = AcWorldOverlayAnchor::HeadOffset(*Actor);
		Item.bSelected = bSelected;
		if (bTraceSight && !bSelected)
		{
			const AcNameplates::FSight* Previous = Memory->Sights.Find(Iid);
			KeptSights.Add(Iid, Previous ? *Previous : AcNameplates::FSight());
		}
	}
	Memory->Sights = MoveTemp(KeptSights);

	// The budgeted round-robin sight traces (the pick occlusion's semantics: ECC_Camera, complex, the
	// player and the creature itself ignored).
	if (bTraceSight && Memory->Sights.Num() > 0)
	{
		TArray<int32> Traceable;
		TArray<uint64> LastFrames;
		for (int32 Index = 0; Index < Work.Num(); ++Index)
		{
			if (const AcNameplates::FSight* Sight = Memory->Sights.Find(Work[Index].Entry->ObjectIid))
			{
				Traceable.Add(Index);
				LastFrames.Add(Sight->LastTraceFrame);
			}
		}
		const FVector Eye = Controller->PlayerCameraManager->GetCameraCacheView().Location;
		FCollisionQueryParams Params(SCENE_QUERY_STAT(AcNameplateSight), /*bTraceComplex*/ true);
		if (AActor* PlayerActor = Mirror->FindMirroredActor(Ctx.PlayerGuid))
		{
			Params.AddIgnoredActor(PlayerActor);
		}
		for (const int32 Pick : AcNameplates::PickTraces(LastFrames, TraceBudget))
		{
			const FWork& Item = Work[Traceable[Pick]];
			FCollisionQueryParams ItemParams = Params;
			ItemParams.AddIgnoredActor(Item.Actor);
			const FVector Target = Item.Actor->GetActorLocation() + Item.HeadOffset -
				FVector(0.0, 0.0, Item.HeadOffset.Z * GSightPointDrop);
			FHitResult Hit;
			const bool bBlocked = World->LineTraceSingleByChannel(Hit, Eye, Target, ECC_Camera, ItemParams);
			AcNameplates::FSight& Sight = Memory->Sights.FindChecked(Item.Entry->ObjectIid);
			Sight.Observe(!bBlocked);
			Sight.LastTraceFrame = FrameCounter;
		}
	}

	// Pass 2: when each shows, then the nearest MaxPlates with their distance fade.
	TArray<AcNameplates::FCandidate> Candidates;
	TArray<int32> CandidateWork;
	for (int32 Index = 0; Index < Work.Num(); ++Index)
	{
		const FWork& Item = Work[Index];
		const AcNameplates::FHealth* Known = Memory->Health.Find(Item.Entry->ObjectIid);
		if (!Item.bSelected)
		{
			const AcNameplates::FSight* Sight = Memory->Sights.Find(Item.Entry->ObjectIid);
			const bool bInSight = Sight && Sight->bKnown && Sight->bInSight;
			if (!AcNameplates::PassesVisibility(Mode, bInSight, Known != nullptr, Known ? Known->Fraction : 0.0f))
			{
				continue;
			}
		}
		Candidates.Add({Item.Entry->ObjectIid, Item.Entry->DistanceMeters, Item.bSelected});
		CandidateWork.Add(Index);
	}
	for (const AcNameplates::FPlacedPlate& Placed : AcNameplates::Layout(Candidates, MaxDistance, MaxPlates))
	{
		const FWork& Item = Work[CandidateWork[Placed.CandidateIndex]];
		const int64 Iid = Item.Entry->ObjectIid;
		FAcNameplateDraw& Plate = Plates.AddDefaulted_GetRef();
		Plate.Iid = static_cast<uint32>(Iid);
		Plate.Name = FText::FromString(Item.Entry->Name);
		Plate.HeadOffset = Item.HeadOffset;
		Plate.Opacity = Placed.Opacity;
		Plate.bSelected = Item.bSelected;
		FLinearColor Accent = FLinearColor::White;
		if (UiModel->FindContactAccent(Iid, Accent))
		{
			Memory->Accents.Add(Iid, Accent);
			Plate.Accent = Accent;
		}
		else if (const FLinearColor* Remembered = Memory->Accents.Find(Iid))
		{
			Plate.Accent = *Remembered;
		}
		else
		{
			Plate.Accent = AcTextStyle::Accent(); // off the radar and never on it: horn gold (#2187 Q4(a))
		}
		if (const AcNameplates::FHealth* Known = Memory->Health.Find(Iid))
		{
			Plate.bHealthKnown = true;
			Plate.bHealthStale = !Known->bLive;
			Plate.HealthFraction = Known->Fraction;
		}
		if (bEstimates && Memory->Estimates.HasAny(Plate.Iid))
		{
			const AcEffectEstimates::FIconRow Row = AcEffectEstimates::MakeIconRow(Memory->Estimates.GetSorted(Plate.Iid));
			for (const AcEffectEstimates::FEstimate& Estimate : Row.Shown)
			{
				const AcEffectEstimates::FSpell* Spell = Memory->Spells.Find(Estimate.SpellId);
				FAcNameplateEstimateIcon& Icon = Plate.EstimateIcons.AddDefaulted_GetRef();
				Icon.SpellId = Estimate.SpellId;
				Icon.IconId = Spell ? Spell->IconId : 0u;
				Icon.bReversed = Spell && AcSpellIconArt::IsReversed(Spell->Bitfield);
				Icon.Fill = Estimate.Fill(Now);
				Icon.bObserved = Estimate.Source == AcEffectEstimates::ESource::Observed;
			}
			Plate.MoreEstimates = Row.More;
		}
	}
	// Remembered accents only for creatures still on the roster.
	for (auto It = Memory->Accents.CreateIterator(); It; ++It)
	{
		if (!Roster.Entries.ContainsByPredicate([&It](const FAcNameplate& Entry) { return Entry.ObjectIid == It.Key(); }))
		{
			It.RemoveCurrent();
		}
	}
}

/**
 * #2345: one plate's estimated-effects row: each icon with no backdrop, its spent share (time gone over the spell's
 * duration) from the top in greys through the kit's desaturate material, as an effect pin drains (#2408, #2486), the
 * rest in colour; then the "+N". The row's rect is kept for the world tooltip's hover.
 */
/** #7821: Rim (a Reversed spell's red rim) in greys, for a drain's spent band; null when it is not an instance. */
static UMaterialInstanceDynamic* AcNameplateGreyRim(FAcNameplateMemory& Memory, UMaterialInterface& Rim)
{
	UMaterialInstance* const Source = Cast<UMaterialInstance>(&Rim);
	if (!Source)
	{
		return nullptr;
	}
	TStrongObjectPtr<UMaterialInstanceDynamic>& Instance = Memory.GreyRims.FindOrAdd(FObjectKey(&Rim));
	if (!Instance.IsValid())
	{
		Instance.Reset(UMaterialInstanceDynamic::Create(Source->Parent, GetTransientPackage()));
		if (Instance.IsValid())
		{
			Instance->CopyParameterOverrides(Source);
			Instance->SetScalarParameterValue(TEXT("Desaturation"), AcUiKitMetrics::ItemSlotDesaturation);
			Instance->SetScalarParameterValue(TEXT("Shade"), AcUiKitMetrics::ItemSlotDesaturatedShade);
		}
	}
	return Instance.Get();
}

static void AcPaintEstimateIcons(FAcNameplateMemory& Memory, UAcActionBarDomain* ActionBar, const FGeometry& Geometry,
	FSlateWindowElementList& OutDrawElements, int32 LayerId, const FVector2f& TopLeft,
	const AcNameplates::FPlateShape& Shape, const FAcNameplateDraw& Plate, const FText& More, float Opacity)
{
	const FSlateBrush* White = FCoreStyle::Get().GetBrush(TEXT("WhiteBrush"));
	const auto PaintRect = [&Geometry, &TopLeft](float Left, float Top, float Width, float Height)
	{
		return Geometry.ToPaintGeometry(FVector2f(Width, Height), FSlateLayoutTransform(FVector2f(TopLeft.X + Left,
			TopLeft.Y + Top)));
	};
	FSlateRect Row(TNumericLimits<float>::Max(), TNumericLimits<float>::Max(), TNumericLimits<float>::Lowest(),
		TNumericLimits<float>::Lowest());
	const auto Extend = [&Row, &Geometry, &TopLeft](const AcNameplates::FPlateRect& Rect)
	{
		const FVector2f Min = Geometry.LocalToAbsolute(FVector2f(TopLeft.X + Rect.Left, TopLeft.Y + Rect.Top));
		const FVector2f Max = Geometry.LocalToAbsolute(FVector2f(TopLeft.X + Rect.Left + Rect.Width,
			TopLeft.Y + Rect.Top + Rect.Height));
		Row = FSlateRect(FMath::Min(Row.Left, Min.X), FMath::Min(Row.Top, Min.Y), FMath::Max(Row.Right, Max.X),
			FMath::Max(Row.Bottom, Max.Y));
	};
	UMaterialInterface* const Desaturate = AcNameplateDesaturateMaterial();
	for (int32 Index = 0; Index < Shape.Icons.Num() && Index < Plate.EstimateIcons.Num(); ++Index)
	{
		const AcNameplates::FPlateRect& Rect = Shape.Icons[Index];
		const FAcNameplateEstimateIcon& Icon = Plate.EstimateIcons[Index];
		Extend(Rect);
		// #2345 S2: an observed estimate (a guess from a spell effect) is dimmed against the player's own casts.
		const float IconOpacity = Icon.bObserved ? Opacity * GObservedIconOpacity : Opacity;
		const FLinearColor Tint(1.0f, 1.0f, 1.0f, IconOpacity);
		// No backdrop: the remastered art is drawn on transparency, and a box behind it showed as a black square.
		bool bReversedFill = false;
		UTexture2D* Texture = ActionBar && Icon.IconId != 0u
			? ActionBar->ResolveSpellIcon(Icon.IconId, Icon.bReversed, &bReversedFill) : nullptr;
		if (!Texture)
		{
			// Not resident yet (or no icon): the well, so the count still reads.
			FLinearColor Well = AcTextStyle::PanelInset();
			Well.A *= IconOpacity;
			FSlateDrawElement::MakeBox(OutDrawElements, LayerId + 2, PaintRect(Rect.Left, Rect.Top, Rect.Width, Rect.Height),
				White, ESlateDrawEffect::None, Well);
			continue;
		}
		// #7821: a Reversed spell's icon without the red fill wears the red rim, under the icon on its own layer,
		// ReversedRimScale times the icon and centred on it, so the rim is not cut at the icon's edge.
		UMaterialInterface* const Rim = Icon.bReversed && !bReversedFill ? ActionBar->ResolveSpellIconRim(*Texture) : nullptr;
		const float Margin = Rim ? 0.5f * (AcSpellIconArt::ReversedRimScale - 1.0f) * Rect.Width : 0.0f;
		const auto DrawLayers = [&](UObject* Art, UObject* RimArt)
		{
			if (RimArt)
			{
				FSlateBrush RimBrush;
				RimBrush.SetResourceObject(RimArt);
				RimBrush.ImageSize = FVector2D(Rect.Width + 2.0f * Margin, Rect.Height + 2.0f * Margin);
				RimBrush.DrawAs = ESlateBrushDrawType::Image;
				FSlateDrawElement::MakeBox(OutDrawElements, LayerId + 1, PaintRect(Rect.Left - Margin, Rect.Top - Margin,
					Rect.Width + 2.0f * Margin, Rect.Height + 2.0f * Margin), &RimBrush, ESlateDrawEffect::None, Tint);
			}
			FSlateBrush Brush;
			Brush.SetResourceObject(Art);
			Brush.ImageSize = FVector2D(Rect.Width, Rect.Height);
			Brush.DrawAs = ESlateBrushDrawType::Image;
			FSlateDrawElement::MakeBox(OutDrawElements, LayerId + 2, PaintRect(Rect.Left, Rect.Top, Rect.Width, Rect.Height),
				&Brush, ESlateDrawEffect::None, Tint);
		};
		// The drain: the remaining band in colour, the spent band in greys. Each band reaches over the rim's margin on
		// its outer sides, so the rim takes its band's colour or grey with the icon.
		const float Spent = FMath::RoundToFloat(Rect.Height * (1.0f - FMath::Clamp(Icon.Fill, 0.0f, 1.0f)));
		if (Rect.Height - Spent > 0.0f)
		{
			OutDrawElements.PushClip(FSlateClippingZone(PaintRect(Rect.Left - Margin, Rect.Top + Spent,
				Rect.Width + 2.0f * Margin, Rect.Height - Spent + Margin)));
			DrawLayers(Texture, Rim);
			OutDrawElements.PopClip();
		}
		if (Spent <= 0.0f)
		{
			continue;
		}
		OutDrawElements.PushClip(FSlateClippingZone(PaintRect(Rect.Left - Margin, Rect.Top - Margin,
			Rect.Width + 2.0f * Margin, Spent + Margin)));
		UMaterialInstanceDynamic* Grey = nullptr;
		if (Desaturate)
		{
			const uint64 Key = (static_cast<uint64>(Icon.bReversed ? 1u : 0u) << 32) | Icon.IconId;
			TStrongObjectPtr<UMaterialInstanceDynamic>& Instance = Memory.GreyIcons.FindOrAdd(Key);
			if (!Instance.IsValid())
			{
				Instance.Reset(UMaterialInstanceDynamic::Create(Desaturate, GetTransientPackage()));
				if (Instance.IsValid())
				{
					Instance->SetScalarParameterValue(TEXT("Desaturation"), AcUiKitMetrics::ItemSlotDesaturation);
					Instance->SetScalarParameterValue(TEXT("Shade"), AcUiKitMetrics::ItemSlotDesaturatedShade);
				}
			}
			if (Instance.IsValid())
			{
				Instance->SetTextureParameterValue(TEXT("Art"), Texture);
				Grey = Instance.Get();
			}
		}
		if (Grey)
		{
			DrawLayers(Grey, Rim ? AcNameplateGreyRim(Memory, *Rim) : nullptr);
		}
		else
		{
			// No material: the art under a scrim, as a cooldown's.
			DrawLayers(Texture, Rim);
			FSlateDrawElement::MakeBox(OutDrawElements, LayerId + 3, PaintRect(Rect.Left - Margin, Rect.Top - Margin,
				Rect.Width + 2.0f * Margin, Spent + Margin), White, ESlateDrawEffect::None,
				FLinearColor(0.0f, 0.0f, 0.0f, 0.55f * IconOpacity));
		}
		OutDrawElements.PopClip();
	}
	if (Shape.bMore && !More.IsEmpty())
	{
		Extend(Shape.More);
		// #7818: the "+N" as the layout measured it, at the icons' scale.
		const float MoreScale = Shape.Icons.IsEmpty() ? 1.0f : Shape.Icons[0].Width / AcNameplates::IconSize;
		FSlateDrawElement::MakeText(OutDrawElements, LayerId + 3, PaintRect(Shape.More.Left, Shape.More.Top,
			Shape.More.Width, Shape.More.Height), More, AcNameplateMoreFont(Opacity, MoreScale), ESlateDrawEffect::None,
			FLinearColor(AcTextStyle::Text().R, AcTextStyle::Text().G, AcTextStyle::Text().B, Opacity));
	}
	if (Row.Left <= Row.Right)
	{
		Memory.RowHits.Emplace(Plate.Iid, Row);
	}
}

int32 UAcNameplateDomain::PaintPlates(const FGeometry& Geometry, FSlateWindowElementList& OutDrawElements,
	int32 LayerId, float InheritedOpacity) const
{
	if (Memory)
	{
		Memory->RowHits.Reset();
	}
	if (Plates.IsEmpty() || !Mirror || !Subsystem || !Memory)
	{
		return LayerId;
	}
	const FVector2f LocalSize = UE::Slate::CastToVector2f(Geometry.GetLocalSize());
	const UWorld* World = Subsystem->GetWorld();
	APlayerController* Controller = World ? World->GetFirstPlayerController() : nullptr;
	UGameViewportClient* Viewport = World ? World->GetGameViewport() : nullptr;
	if (LocalSize.X <= 0.0f || LocalSize.Y <= 0.0f || !Controller || !Controller->PlayerCameraManager || !Viewport)
	{
		return LayerId;
	}
	FVector2D PixelSize = FVector2D::ZeroVector;
	Viewport->GetViewportSize(PixelSize);
	if (PixelSize.X <= 0.0 || PixelSize.Y <= 0.0)
	{
		return LayerId;
	}
	const float PixelToLocal = LocalSize.X / static_cast<float>(PixelSize.X);
	const FMinimalViewInfo& View = Controller->PlayerCameraManager->GetCameraCacheView();
	const FVector Forward = View.Rotation.Vector();
	const TSharedRef<FSlateFontMeasure> Measure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
	const FSlateBrush* White = FCoreStyle::Get().GetBrush(TEXT("WhiteBrush"));
	const bool bBackground = CVarNameplateBackground.GetValueOnGameThread() != 0;
	const FSlateFontInfo MeasureFont = NameFont(!bBackground, 1.0f);
	const FLinearColor Ground = AcTextStyle::Panel();
	const FLinearColor Track = AcTextStyle::PanelInset();
	const UMattekarPlayerSettings* PlayerSettings = UMattekarPlayerSettings::Get();
	float IconPercent = PlayerSettings ? PlayerSettings->GetNameplateEffectIconSize()
		: FMattekarLocalSettingsValues::DefaultNameplateEffectIconSize;
	AcEffectIconPreview(IconPercent);
	const float IconSize = AcNameplates::EffectIconSize(IconPercent);
	// The "+N" grows with the icons it counts.
	const float MoreScale = IconSize / AcNameplates::IconSize;

	// Pass 1: each plate's true place on screen (over its head), nearest first.
	struct FOnScreen
	{
		int32 PlateIndex = INDEX_NONE;
		FVector2f TopLeft = FVector2f::ZeroVector;
		AcNameplates::FPlateShape Shape;
		/** #2345: the "+N" after the estimated effects' icons (empty: none). */
		FText More;
	};
	TArray<FOnScreen> OnScreen;
	TArray<AcNameplates::FPlateBox> Boxes;
	OnScreen.Reserve(Plates.Num());
	Boxes.Reserve(Plates.Num());
	for (int32 Index = 0; Index < Plates.Num(); ++Index)
	{
		const FAcNameplateDraw& Plate = Plates[Index];
		const AActor* Actor = Mirror->FindMirroredActor(Plate.Iid);
		if (!Actor || Plate.Opacity * InheritedOpacity <= 0.0f)
		{
			continue;
		}
		const FVector Head = Actor->GetActorLocation() + Plate.HeadOffset;
		FVector2D HeadPixels = FVector2D::ZeroVector;
		if (FVector::DotProduct(Head - View.Location, Forward) <= 1.0 ||
			!Controller->ProjectWorldLocationToScreen(Head, HeadPixels))
		{
			continue; // behind the camera
		}
		FOnScreen& Item = OnScreen.AddDefaulted_GetRef();
		Item.PlateIndex = Index;
		const FVector2f TextSize = UE::Slate::CastToVector2f(Measure->Measure(Plate.Name, MeasureFont));
		Item.Shape = AcNameplates::ShapePlate(TextSize.X, TextSize.Y, Plate.bHealthKnown, bBackground,
			AcNameplates::OutlineExtent(MeasureFont.OutlineSettings.OutlineSize, Geometry.Scale));
		if (!Plate.EstimateIcons.IsEmpty())
		{
			FVector2f MoreSize = FVector2f::ZeroVector;
			if (Plate.MoreEstimates > 0)
			{
				Item.More = FText::Format(NSLOCTEXT("MattekarNameplates", "MoreEstimates", "+{0}"),
					FText::AsNumber(Plate.MoreEstimates));
				MoreSize = UE::Slate::CastToVector2f(Measure->Measure(Item.More, AcNameplateMoreFont(1.0f, MoreScale)));
			}
			AcNameplates::AddIconRow(Item.Shape, Plate.EstimateIcons.Num(), MoreSize.X, MoreSize.Y, IconSize);
		}
		const FVector2f PlateSize(Item.Shape.Width, Item.Shape.Height);
		const FVector2f Anchor = UE::Slate::CastToVector2f(HeadPixels) * PixelToLocal;
		Item.TopLeft = FVector2f(FMath::RoundToFloat(Anchor.X - PlateSize.X * 0.5f),
			FMath::RoundToFloat(Anchor.Y - GPlateLift - PlateSize.Y));
		if (Item.TopLeft.X > LocalSize.X || Item.TopLeft.Y > LocalSize.Y || Item.TopLeft.X + PlateSize.X < 0.0f ||
			Item.TopLeft.Y + PlateSize.Y < 0.0f)
		{
			OnScreen.Pop(EAllowShrinking::No);
			continue; // off screen: it takes no room from the plates that show
		}
		// The box is what shows (#2411: with no plate, the name and the keylined bar), so stacking separates that.
		Boxes.Add({Plate.Iid, Item.TopLeft.X, Item.TopLeft.Y, PlateSize.X, PlateSize.Y, Plate.bSelected});
	}

	// Pass 2: declutter (#2394). The slots are remembered for the next paint, so the declutter state
	// lives in the memory the paint may write (the one overlay paints once a frame).
	TArray<AcNameplates::FDeclutterSlot> Slots;
	if (CVarNameplateDeclutter.GetValueOnGameThread() != 0)
	{
		Slots = Memory->Declutter.Place(Boxes, /*ScreenTop*/ 0.0f);
	}
	else
	{
		Memory->Declutter.Clear();
		Slots.SetNum(Boxes.Num()); // every plate at its true place
	}

	// Pass 3: farthest first, so a nearer plate paints over a farther one where any still touch.
	for (int32 Index = OnScreen.Num() - 1; Index >= 0; --Index)
	{
		if (Slots[Index].bDropped)
		{
			continue; // no room in the crowd: the nearer plates win
		}
		const FOnScreen& Item = OnScreen[Index];
		const AcNameplates::FPlateShape& Shape = Item.Shape;
		const FAcNameplateDraw& Plate = Plates[Item.PlateIndex];
		const float Opacity = Plate.Opacity * InheritedOpacity;
		const FVector2f TopLeft(Item.TopLeft.X,
			FMath::RoundToFloat(Item.TopLeft.Y - AcNameplates::FDeclutter::LiftFor(Shape.Height, Slots[Index].Step)));
		if (TopLeft.X > LocalSize.X || TopLeft.Y > LocalSize.Y || TopLeft.X + Shape.Width < 0.0f ||
			TopLeft.Y + Shape.Height < 0.0f)
		{
			continue; // off screen
		}
		const auto Faded = [Opacity](FLinearColor Color, float Extra = 1.0f)
		{
			Color.A *= Opacity * Extra;
			return Color;
		};
		const auto PaintAt = [&Geometry, &TopLeft](const AcNameplates::FPlateRect& Rect, float Width)
		{
			return Geometry.ToPaintGeometry(FVector2f(Width, Rect.Height),
				FSlateLayoutTransform(FVector2f(TopLeft.X + Rect.Left, TopLeft.Y + Rect.Top)));
		};
		if (Shape.bBackground)
		{
			FSlateDrawElement::MakeBox(OutDrawElements, LayerId,
				Geometry.ToPaintGeometry(FVector2f(Shape.Width, Shape.Height), FSlateLayoutTransform(TopLeft)), White,
				ESlateDrawEffect::None, Faded(Ground));
		}
		FSlateDrawElement::MakeText(OutDrawElements, LayerId + 1, PaintAt(Shape.Text, Shape.Text.Width), Plate.Name,
			NameFont(!Shape.bBackground, Opacity), ESlateDrawEffect::None, Faded(Plate.Accent));
		if (Shape.bBar)
		{
			const float BarExtra = Plate.bHealthStale ? GStaleBarOpacity : 1.0f;
			if (Shape.Keyline.Width > 0.0f)
			{
				FSlateDrawElement::MakeBox(OutDrawElements, LayerId + 1, PaintAt(Shape.Keyline, Shape.Keyline.Width),
					White, ESlateDrawEffect::None, FLinearColor(0.0f, 0.0f, 0.0f, GKeylineAlpha * Opacity * BarExtra));
			}
			FSlateDrawElement::MakeBox(OutDrawElements, LayerId + 2, PaintAt(Shape.Bar, Shape.Bar.Width), White,
				ESlateDrawEffect::None, Faded(Track, BarExtra));
			const float Fill = FMath::Clamp(Plate.HealthFraction, 0.0f, 1.0f) * Shape.Bar.Width;
			if (Fill > 0.0f)
			{
				FSlateDrawElement::MakeBox(OutDrawElements, LayerId + 3, PaintAt(Shape.Bar, Fill), White,
					ESlateDrawEffect::None, Faded(AcNameplateHealthColor(Plate.HealthFraction), BarExtra));
			}
		}
		if (!Shape.Icons.IsEmpty())
		{
			AcPaintEstimateIcons(*Memory, ActionBar.Get(), Geometry, OutDrawElements, LayerId + 3, TopLeft, Shape, Plate,
				Item.More, Opacity);
		}
	}
	return LayerId + 7;
}

FSlateFontInfo UAcNameplateDomain::NameFont(bool bOutlined, float Opacity)
{
	FSlateFontInfo Font = AcTextStyle::Font(AcTextStyle::EAcTextRole::Identity, AcTextStyle::EAcTextSurface::Hud,
		GNameFontSize);
	if (bOutlined)
	{
		Font.OutlineSettings.OutlineSize = GNameOutlineSize;
		Font.OutlineSettings.OutlineColor = FLinearColor(0.0f, 0.0f, 0.0f, GNameOutlineAlpha * Opacity);
	}
	return Font;
}

void UAcNameplateDomain::EnsureOverlay()
{
	if (Overlay.IsValid())
	{
		return;
	}
	UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	UGameViewportClient* Viewport = World ? World->GetGameViewport() : nullptr;
	if (!Viewport)
	{
		return; // no viewport yet (early load): try again next tick
	}
	Overlay = SNew(SAcNameplates).Owner(this);
	Viewport->AddViewportWidgetContent(Overlay.ToSharedRef(), AcUiZBands::Nameplates);
	OverlayViewport = Viewport;
}

void UAcNameplateDomain::TeardownOverlay()
{
	if (Overlay.IsValid())
	{
		if (UGameViewportClient* Viewport = OverlayViewport.Get())
		{
			Viewport->RemoveViewportWidgetContent(Overlay.ToSharedRef());
		}
	}
	Overlay.Reset();
	OverlayViewport.Reset();
}

bool UAcNameplateDomain::AreEstimatesWanted()
{
	const UMattekarPlayerSettings* Settings = UMattekarPlayerSettings::Get();
	float Preview = 0.0f;
	return AcEffectIconPreview(Preview) ||
		(Settings && Settings->GetNameplateEstimatedEffects() != EAcNameplateEstimatedEffects::Off);
}

bool UAcNameplateDomain::AreObservedWanted()
{
	const UMattekarPlayerSettings* Settings = UMattekarPlayerSettings::Get();
	return Settings && Settings->GetNameplateEstimatedEffects() == EAcNameplateEstimatedEffects::AllObserved;
}

bool UAcNameplateDomain::EnsureSpellTable()
{
	if (!Memory)
	{
		return false;
	}
	if (!Memory->bSpellsTried)
	{
		Memory->bSpellsTried = true;
		const FString Path = AcUtil::AcClassicRuntimeManifestPath(TEXT("spell_effects.json"));
		FString Error;
		if (Memory->Spells.LoadFromFile(Path, Error))
		{
			UE_LOG(LogAcBridge, Log, TEXT("estimated effects: %d spells from %s"), Memory->Spells.Num(), *Path);
		}
		else
		{
			// The Local set predates the export: the feature shows nothing until the content is regenerated.
			UE_LOG(LogAcBridge, Warning, TEXT("estimated effects: no spell table at %s (%s); none will show"), *Path,
				*Error);
		}
	}
	return !Memory->Spells.IsEmpty();
}

void UAcNameplateDomain::HandleSystemMessage(const FAcUiSystemMessage& Message)
{
	if (Message.ChatType != GMagicChatType || !UiModel || !AreEstimatesWanted() || !EnsureSpellTable())
	{
		return;
	}
	const AcEffectEstimates::FSpellTable& Spells = Memory->Spells;
	const AcEffectEstimates::FParsedLine Line = AcEffectEstimates::ParseLine(Message.Text,
		[&Spells](const FString& Name) { return Spells.FindByName(Name) != nullptr; });
	if (Line.Kind != AcEffectEstimates::ELineKind::Cast)
	{
		return; // a resist or a fizzle lands nothing
	}
	// The line names the target only by its display name: bind it to the creature the cast was on.
	TArray<TPair<uint32, FString>> Roster;
	const FAcNameplateRoster& Nameplates = UiModel->GetNameplates();
	if (Nameplates.bValid)
	{
		for (const FAcNameplate& Entry : Nameplates.Entries)
		{
			Roster.Emplace(Entry.ObjectIid, Entry.Name);
		}
	}
	TArray<uint32> Recent;
	const FAcUiSelection& Selection = UiModel->GetSelection();
	if (Selection.bValid && Selection.bHasTarget && Selection.SelectedIid > 0 && Selection.SelectedIid <= MAX_uint32)
	{
		const uint32 SelectedIid = static_cast<uint32>(Selection.SelectedIid);
		Recent.Add(SelectedIid);
		if (!Selection.Name.IsEmpty() && !Roster.ContainsByPredicate(
			[SelectedIid](const TPair<uint32, FString>& Entry) { return Entry.Key == SelectedIid; }))
		{
			Roster.Emplace(SelectedIid, Selection.Name);
		}
	}
	for (const TPair<uint32, double>& Earlier : Memory->RecentSelections)
	{
		Recent.AddUnique(Earlier.Key);
	}
	// S2: the script that follows the line names the exact object; S1's binding, taken now, is the fallback when none
	// comes (an older bridge, or a spell with no TargetEffect).
	AcEffectEstimates::FPendingCast Cast;
	Cast.Line = Line;
	const AcEffectEstimates::FSpell* Spell = Spells.FindByName(Line.SpellName);
	Cast.TargetEffect = Spell ? Spell->TargetEffect : 0u;
	Cast.FallbackIid = AcEffectEstimates::BindTarget(Line.TargetName, Recent, Roster);
	Cast.bNamesCreature = Roster.ContainsByPredicate([&Line](const TPair<uint32, FString>& Entry)
	{
		return Entry.Value.Equals(Line.TargetName, ESearchCase::CaseSensitive);
	});
	Cast.RecentSelections = MoveTemp(Recent);
	Cast.ArrivedSeconds = FPlatformTime::Seconds();
	Memory->Pairing.AddCast(Cast);
}

void UAcNameplateDomain::UpdateEstimates(const FAcFrameContextV2& Ctx)
{
	if (!AreEstimatesWanted())
	{
		Memory->Estimates.Clear();
		Memory->RecentSelections.Reset();
		Memory->Pairing.Reset();
		Memory->ScriptTypeLastSeq = ~0u;
		return;
	}
	if (TeleportGate && TeleportGate->IsHolding())
	{
		// #2345 S3: through a portal or a teleport the roster churns and the creatures left behind are gone from view:
		// every estimate goes, and the ring re-baselines past the load.
		Memory->Estimates.Clear();
		Memory->RecentSelections.Reset();
		Memory->Pairing.Reset();
		Memory->ScriptTypeLastSeq = ~0u;
		return;
	}
	CalibrateOwnDurations(Ctx);
	const double Now = FPlatformTime::Seconds();
	PairScripts(Ctx, Now);
	// The selection history: when an object stops being the selection it is remembered for a cast's time.
	const FAcUiSelection& Selection = UiModel->GetSelection();
	const uint32 Selected = Selection.bValid && Selection.bHasTarget && Selection.SelectedIid > 0 &&
		Selection.SelectedIid <= MAX_uint32 ? static_cast<uint32>(Selection.SelectedIid) : 0u;
	TArray<TPair<uint32, double>>& Recent = Memory->RecentSelections;
	Recent.RemoveAll([Selected, Now](const TPair<uint32, double>& Entry)
	{
		return Entry.Key == Selected || Now - Entry.Value > GEstimateSelectionMemorySeconds;
	});
	if (Selected != 0u)
	{
		// The selection now heads the list, its time kept fresh while it stays selected.
		Recent.Insert(TPair<uint32, double>(Selected, Now), 0);
	}
	Memory->Estimates.Expire(Now);
	const FAcNameplateRoster& Roster = UiModel->GetNameplates();
	if (Roster.bValid)
	{
		TSet<int64> Present;
		for (const FAcNameplate& Entry : Roster.Entries)
		{
			Present.Add(Entry.ObjectIid);
			// #2345 S3: health read at 0 is a death; a creature's enchantments end with it.
			const AcNameplates::FHealth* Health = Memory->Health.Find(Entry.ObjectIid);
			if (Health && Health->Fraction <= 0.0f)
			{
				Memory->Estimates.RemoveTarget(Entry.ObjectIid);
			}
		}
		Memory->Estimates.RetainTargets(Present);
	}
}

void UAcNameplateDomain::CalibrateOwnDurations(const FAcFrameContextV2& Ctx)
{
	const UAcMagicModel* Magic = Subsystem ? Subsystem->GetMagicModel() : nullptr;
	if (!Magic || !Magic->IsValid() || Magic->GetGeneration() == Memory->CalibratedGeneration || !EnsureSpellTable())
	{
		return;
	}
	Memory->CalibratedGeneration = Magic->GetGeneration();
	// Only the player's own casts on themselves show their augmentation; a fellow's buff carries the fellow's.
	double Factor = 0.0;
	for (const FAcMagicEffectValue& Effect : Magic->GetEffectValues())
	{
		if (Effect.SourceObjectId == static_cast<int64>(Ctx.PlayerGuid) && Effect.SpellId > 0 &&
			Effect.SpellId <= MAX_uint32 && Effect.Lifetime == EAcMagicEffectLifetime::Timed)
		{
			Factor = FMath::Max(Factor, AcEffectEstimates::DurationFactorFromEffect(Memory->Spells,
				static_cast<uint32>(Effect.SpellId), Effect.DurationSeconds));
		}
	}
	if (Factor > 0.0 && (!Memory->bOwnFactorRead || Factor != Memory->Estimates.GetOwnDurationFactor()))
	{
		Memory->bOwnFactorRead = true;
		Memory->Estimates.SetOwnDurationFactor(Factor);
		UE_LOG(LogAcBridge, Log, TEXT("estimated effects: own casts last x%.1f the DAT duration (from a self-cast effect)"),
			Factor);
	}
}

void UAcNameplateDomain::PairScripts(const FAcFrameContextV2& Ctx, double Now)
{
	const FAcNameplateRoster& Roster = UiModel->GetNameplates();
	const auto FindEntry = [&Roster](uint32 Iid) -> const FAcNameplate*
	{
		return Roster.bValid ? Roster.Entries.FindByPredicate(
			[Iid](const FAcNameplate& Entry) { return Entry.ObjectIid == Iid; }) : nullptr;
	};
	// #2345 S2 (v134): the scripts the client handled since the last tick. Only a timed spell's effect or a dispel's
	// matters; the rest (projectiles, emotes, fizzles) never reaches the pairing.
	// #2661: an item spell's script plays on the creature's wielded weapon or shield; the client's own child attachment
	// (v95, same frame) names the creature wielding it, so the estimate goes on that creature's plate.
	const auto FindWielder = [&Ctx, &FindEntry](uint32 ObjectId) -> uint32
	{
		if (!Ctx.Attachments || !Ctx.Frame || Ctx.Attachments->frame_index != Ctx.Frame->header.frame_index)
		{
			return 0u;
		}
		const uint32 Count = FMath::Min<uint32>(Ctx.Attachments->count, AC_ATTACHMENT_MAX_RECORDS);
		for (uint32 Index = 0; Index < Count; ++Index)
		{
			const AcObjectAttachment& Record = Ctx.Attachments->records[Index];
			if (Record.object_id == ObjectId)
			{
				return Record.parent_id != Ctx.PlayerGuid && FindEntry(Record.parent_id) ? Record.parent_id : 0u;
			}
		}
		return 0u;
	};
	if (Ctx.Reader && EnsureSpellTable())
	{
		TArray<AcScriptTypeEvent> Events;
		uint32 Dropped = 0;
		Ctx.Reader->ReadScriptTypeEvents(Memory->ScriptTypeLastSeq, Events, Dropped);
		for (const AcScriptTypeEvent& Event : Events)
		{
			const bool bDispel = Event.script_type >= AcEffectEstimates::DispelLifeScript &&
				Event.script_type <= AcEffectEstimates::DispelAllScript;
			if (Event.object_id == 0u || Event.object_id == Ctx.PlayerGuid ||
				(!bDispel && !Memory->Spells.FindByTargetEffect(Event.script_type)))
			{
				continue;
			}
			AcEffectEstimates::FScriptSighting Sighting;
			Sighting.ObjectId = Event.object_id;
			Sighting.WielderId = FindWielder(Event.object_id);
			Sighting.ScriptType = Event.script_type;
			Sighting.Speed = Event.speed;
			Sighting.ArrivedSeconds = Now;
			Memory->Pairing.AddScript(Sighting);
		}
	}
	const FAcUiSelection& Selection = UiModel->GetSelection();
	TArray<TPair<uint32, AcEffectEstimates::FPendingCast>> Casts;
	TArray<AcEffectEstimates::FScriptSighting> Observed;
	Memory->Pairing.Resolve(Now, [&FindEntry, &Selection](uint32 Iid) -> const FString*
	{
		if (const FAcNameplate* Entry = FindEntry(Iid))
		{
			return &Entry->Name;
		}
		return Selection.bValid && Selection.bHasTarget && Selection.SelectedIid == static_cast<int64>(Iid)
			? &Selection.Name : nullptr;
	}, Casts, Observed);
	for (const TPair<uint32, AcEffectEstimates::FPendingCast>& Cast : Casts)
	{
		Memory->Estimates.Apply(Cast.Key, Cast.Value.Line, Memory->Spells, Cast.Value.ArrivedSeconds);
	}
	const bool bObservedWanted = AreObservedWanted();
	for (const AcEffectEstimates::FScriptSighting& Sighting : Observed)
	{
		// Only creatures with a plate; a player (or one whose relation is unknown) shows harmful spells only.
		const uint32 TargetId = Sighting.GetTargetId();
		const FAcNameplate* Entry = FindEntry(TargetId);
		if (!Entry)
		{
			continue;
		}
		if (Sighting.ScriptType >= AcEffectEstimates::DispelLifeScript &&
			Sighting.ScriptType <= AcEffectEstimates::DispelAllScript)
		{
			// Another's dispel ends the player's estimates too (#2345 S3: My Casts as well).
			Memory->Estimates.ApplyDispelScript(TargetId, Sighting.ScriptType, Memory->Spells);
			continue;
		}
		if (!bObservedWanted)
		{
			// #2345 S3, My Casts: what others cast is not shown, but a stronger cast of the family ends the player's.
			Memory->Estimates.ApplySurpassingSighting(TargetId, AcEffectEstimates::ResolveObserved(
				Memory->Spells, Sighting.ScriptType, Sighting.Speed, false), Memory->Spells);
			continue;
		}
		const bool bHarmfulOnly = Entry->bPlayer || Entry->Relation == EAcNameplateRelation::Unknown;
		const AcEffectEstimates::FObservation Observation = AcEffectEstimates::ResolveObserved(Memory->Spells,
			Sighting.ScriptType, Sighting.Speed, bHarmfulOnly);
		Memory->Estimates.ApplyObserved(TargetId, Observation, Memory->Spells, Sighting.ArrivedSeconds);
	}
}

uint32 UAcNameplateDomain::FindEstimateRowAt(const FVector2D& ScreenPosition) const
{
	if (!Memory || !Overlay.IsValid())
	{
		return 0u;
	}
	const FVector2f Point = UE::Slate::CastToVector2f(ScreenPosition);
	// Nearest first was painted last; a row painted over another wins.
	for (int32 Index = Memory->RowHits.Num() - 1; Index >= 0; --Index)
	{
		if (Memory->RowHits[Index].Value.ContainsPoint(Point))
		{
			return Memory->RowHits[Index].Key;
		}
	}
	return 0u;
}

TArray<FString> UAcNameplateDomain::DescribeEstimates(uint32 Iid) const
{
	TArray<FString> Lines;
	if (!Memory || Iid == 0u || !AreEstimatesWanted())
	{
		return Lines;
	}
	const double Now = FPlatformTime::Seconds();
	for (const AcEffectEstimates::FEstimate& Estimate : Memory->Estimates.GetSorted(Iid))
	{
		const AcEffectEstimates::FSpell* Spell = Memory->Spells.Find(Estimate.SpellId);
		if (Spell && Estimate.RemainingSeconds(Now) > 0.0)
		{
			Lines.Add(AcEffectEstimates::TooltipLine(Spell->Name, Estimate.RemainingSeconds(Now), Estimate));
		}
	}
	return Lines;
}
