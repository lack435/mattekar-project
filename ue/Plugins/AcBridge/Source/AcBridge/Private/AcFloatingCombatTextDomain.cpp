#include "AcFloatingCombatTextDomain.h"

#include "AcBridgeSubsystem.h"
#include "AcCameraDomain.h"
#include "AcFloatingCombatTextModel.h"
#include "AcFrameContext.h"
#include "AcLegacyViewDomain.h"
#include "AcObjectMirror.h"
#include "AcTextStyle.h"
#include "AcUiPresentation.h"
#include "AcUiTheme.h"
#include "AcUiZBands.h"
#include "AcWorldOverlayAnchor.h"
#include "MattekarPlayerSettings.h"

#include "Camera/PlayerCameraManager.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/Actor.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "Brushes/SlateRoundedBoxBrush.h"
#include "Rendering/DrawElements.h"
#include "Rendering/SlateRenderer.h"
#include "Widgets/SLeafWidget.h"

static TAutoConsoleVariable<int32> CVarFloatingCombatText(
	TEXT("ac.FloatingCombatText"), 1,
	TEXT("Diagnostic master switch for floating damage and miss numbers (#2341). 0 hides them whatever ")
	TEXT("Settings > Interface > Floating Combat Text says; 1 (the default) leaves them to that setting."),
	ECVF_Default);

static TAutoConsoleVariable<float> CVarFloatingCombatTextTimeScale(
	TEXT("ac.FloatingCombatText.TimeScale"), 1.0f,
	TEXT("Diagnostic: how fast floating combat numbers rise, fade and expire (#2485). 1 (the default) is the ")
	TEXT("player's pace; 0 holds every number on screen where it is, so an agent's ac_screenshot can catch one ")
	TEXT("(a number lives about a second, less than a spell's windup plus a tool round trip); 0.1 is ten times ")
	TEXT("slower. Set it back to 1 after the capture."),
	ECVF_Default);

/** The diagnostic time scale, 1 when unset or not a finite number. */
static float AcFloatingCombatTextTimeScale()
{
	const float Scale = CVarFloatingCombatTextTimeScale.GetValueOnGameThread();
	return FMath::IsFinite(Scale) ? Scale : 1.0f;
}

/** The CVar and the player's direction setting both let numbers show (the misses filter is per number). */
static bool AcIsFloatingCombatTextOn()
{
	if (CVarFloatingCombatText.GetValueOnGameThread() == 0)
	{
		return false;
	}
	const UMattekarPlayerSettings* Settings = UMattekarPlayerSettings::Get();
	return !Settings || Settings->GetFloatingCombatText() != EAcFloatingCombatText::Off;
}

// HUD text sizes before Text Scale: a number reads at a glance; a crit a step larger.
static constexpr int32 GNumberFontSize = 18;
static constexpr int32 GCriticalFontSize = 22;
// #2341 S3: a periodic tick, a step smaller (the user's 6(a)).
static constexpr int32 GPeriodicFontSize = 14;
static constexpr int32 GOutlineSize = 2;
static constexpr float GOutlineAlpha = 0.85f;
// #2409: the skull's height at the plain number's size, before Text Scale (it scales with the number's font).
static constexpr float GSkullUnits = 26.0f;

static FLinearColor AcEntryColor(const FAcFloatingCombatTextEntry& Entry)
{
	return AcUiTheme::GetShared()->Get(AcFloatingCombatText::ColorToken(Entry.Tone, Entry.DamageType),
		AcUiPresentation::IsHighContrast());
}

/**
 * #2409: the killing blow's skull, drawn from rounded boxes (no art ships for it): a cranium and a jaw in the
 * text colour over the numbers' dark outline, with dark eye sockets, a nose and two tooth gaps. Its bottom centre
 * sits on BottomCentre; Size is its height.
 */
static void AcPaintSkull(FSlateWindowElementList& OutDrawElements, int32 LayerId, const FGeometry& Geometry,
	const FVector2f& BottomCentre, float Size, float Opacity)
{
	static const FSlateRoundedBoxBrush Round(FLinearColor::White);
	const FLinearColor Bone = AcUiTheme::GetShared()->Get(TEXT("color.text"), AcUiPresentation::IsHighContrast())
		.CopyWithNewOpacity(Opacity);
	const FLinearColor Dark(0.0f, 0.0f, 0.0f, GOutlineAlpha * Opacity);
	const FVector2f Origin(BottomCentre.X - Size * 0.5f, BottomCentre.Y - Size);
	const auto Box = [&](float X, float Y, float Width, float Height, const FLinearColor& Color, int32 Layer)
	{
		FSlateDrawElement::MakeBox(OutDrawElements, Layer,
			Geometry.ToPaintGeometry(FVector2f(Width, Height) * Size, FSlateLayoutTransform(Origin + FVector2f(X, Y) * Size)),
			&Round, ESlateDrawEffect::None, Color);
	};
	const float Rim = FMath::Max(1.5f, Size * 0.07f) / Size;
	// The outline: the cranium and jaw, a rim larger.
	Box(0.1f - Rim, 0.0f - Rim, 0.8f + 2.0f * Rim, 0.72f + 2.0f * Rim, Dark, LayerId);
	Box(0.26f - Rim, 0.56f - Rim, 0.48f + 2.0f * Rim, 0.44f + 2.0f * Rim, Dark, LayerId);
	// The bone.
	Box(0.1f, 0.0f, 0.8f, 0.72f, Bone, LayerId + 1);
	Box(0.26f, 0.56f, 0.48f, 0.44f, Bone, LayerId + 1);
	// Eye sockets, the nose and the gaps between the teeth.
	Box(0.22f, 0.28f, 0.22f, 0.22f, Dark, LayerId + 2);
	Box(0.56f, 0.28f, 0.22f, 0.22f, Dark, LayerId + 2);
	Box(0.455f, 0.52f, 0.09f, 0.12f, Dark, LayerId + 2);
	Box(0.405f, 0.78f, 0.05f, 0.2f, Dark, LayerId + 2);
	Box(0.545f, 0.78f, 0.05f, 0.2f, Dark, LayerId + 2);
}

class SAcFloatingCombatText final : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SAcFloatingCombatText) {}
		SLATE_ARGUMENT(TWeakObjectPtr<const UAcFloatingCombatTextDomain>, Owner)
	SLATE_END_ARGS()

	void Construct(const FArguments& Args)
	{
		Owner = Args._Owner;
		SetVisibility(EVisibility::HitTestInvisible);
		ForceVolatile(true); // the numbers, their anchors and the camera move every frame
	}

	virtual FVector2D ComputeDesiredSize(float) const override
	{
		return FVector2D::ZeroVector;
	}

	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry,
		const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements,
		int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override
	{
		const UAcFloatingCombatTextDomain* Domain = Owner.Get();
		if (!Domain || !FSlateApplication::IsInitialized())
		{
			return LayerId;
		}
		return Domain->PaintNumbers(AllottedGeometry, OutDrawElements, LayerId,
			InWidgetStyle.GetColorAndOpacityTint().A);
	}

private:
	TWeakObjectPtr<const UAcFloatingCombatTextDomain> Owner;
};

UAcFloatingCombatTextDomain::UAcFloatingCombatTextDomain() = default;
UAcFloatingCombatTextDomain::~UAcFloatingCombatTextDomain() = default;

void UAcFloatingCombatTextDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
	Mirror = Owner.GetDomain<UAcObjectMirror>();
	Camera = Owner.GetDomain<UAcCameraDomain>();
	OriginalView = Owner.GetDomain<UAcLegacyViewDomain>();
	UiModel = Owner.GetUiModel();
	Model = MakeShared<FAcFloatingCombatTextModel>();
	if (UiModel)
	{
		UiModel->OnCombatHit.AddUniqueDynamic(this, &UAcFloatingCombatTextDomain::HandleCombatHit);
		VitalChangeHandle = UiModel->OnVitalChange.AddUObject(this, &UAcFloatingCombatTextDomain::HandleVitalChange);
		UiModel->OnSystemMessage.AddUniqueDynamic(this, &UAcFloatingCombatTextDomain::HandleSystemMessage);
	}
}

void UAcFloatingCombatTextDomain::Deinitialize()
{
	TeardownOverlay();
	ClearNumbers();
	if (UiModel)
	{
		UiModel->OnCombatHit.RemoveDynamic(this, &UAcFloatingCombatTextDomain::HandleCombatHit);
		UiModel->OnVitalChange.Remove(VitalChangeHandle);
		UiModel->OnSystemMessage.RemoveDynamic(this, &UAcFloatingCombatTextDomain::HandleSystemMessage);
	}
	VitalChangeHandle.Reset();
	UiModel = nullptr;
	Camera = nullptr;
	OriginalView = nullptr;
	Mirror = nullptr;
	Subsystem = nullptr;
	Model.Reset();
}

void UAcFloatingCombatTextDomain::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	const bool bRemastered = !OriginalView || OriginalView->GetHudPresentationMode() == EAcLegacyViewMode::Remastered;
	if (!bRemastered || !AcIsFloatingCombatTextOn() || !Ctx.bInWorld)
	{
		// Discard live and pending numbers so combat in Original View cannot appear on return.
		TeardownOverlay();
		ClearNumbers();
		return;
	}
	if (Model)
	{
		Model->Advance(Dt, AcFloatingCombatTextTimeScale());
		// #2409: follow the creatures you hit, so a skull can stand where one fell after its object has gone; the
		// selection counts as one (seen live: one blow can kill a creature you never hit before).
		if (Mirror && UiModel)
		{
			const FAcUiSelection& Selection = UiModel->GetSelection();
			if (Selection.bValid && Selection.bHasTarget && Selection.SelectedIid > 0 && Selection.SelectedIid <= MAX_uint32 &&
				Selection.SelectedIid != static_cast<int64>(Ctx.PlayerGuid))
			{
				if (const AActor* Selected = Mirror->FindMirroredActor(static_cast<uint32>(Selection.SelectedIid)))
				{
					Model->NoteSelection(Selection.Name, Selection.SelectedIid,
						Selected->GetActorLocation() + AcWorldOverlayAnchor::HeadOffset(*Selected));
				}
			}
			for (int32 Index = 0; Index < Model->GetRecentTargets().Num(); ++Index)
			{
				const int64 Iid = Model->GetRecentTargets()[Index].Iid;
				const AActor* Actor = Iid > 0 && Iid <= MAX_uint32 ? Mirror->FindMirroredActor(static_cast<uint32>(Iid)) : nullptr;
				if (Actor)
				{
					Model->SetTargetHead(Iid, Actor->GetActorLocation() + AcWorldOverlayAnchor::HeadOffset(*Actor));
				}
			}
		}
	}
	SpawnPending(Ctx.PlayerGuid);
	EnsureOverlay();
}

void UAcFloatingCombatTextDomain::OnBridgeLost()
{
	TeardownOverlay();
	ClearNumbers();
}

int32 UAcFloatingCombatTextDomain::GetLiveCount() const
{
	return Model ? Model->GetEntries().Num() : 0;
}

void UAcFloatingCombatTextDomain::HandleCombatHit(const FAcUiCombatHit& Hit)
{
	// The UI model ticks first and broadcasts (only in world); this domain spawns them on its own tick,
	// which has the frame's player and camera.
	if (AcIsFloatingCombatTextOn())
	{
		PendingHits.Add(Hit);
	}
}

void UAcFloatingCombatTextDomain::HandleVitalChange(const FAcUiVitalChange& Change)
{
	if (AcIsFloatingCombatTextOn())
	{
		PendingVitalChanges.Add(Change);
	}
}

void UAcFloatingCombatTextDomain::HandleSystemMessage(const FAcUiSystemMessage& Message)
{
	AcFloatingCombatText::FNumber Unused;
	if (AcIsFloatingCombatTextOn() && AcFloatingCombatText::MakeNumber(Message, Unused))
	{
		PendingResists.Add(Message);
	}
}

void UAcFloatingCombatTextDomain::SpawnPending(uint32 PlayerGuid)
{
	if (PendingHits.IsEmpty() && PendingVitalChanges.IsEmpty() && PendingResists.IsEmpty())
	{
		return;
	}
	// The ring's order within a frame between hits and vital changes is not kept: they spawn in the same
	// tick, so at most they trade stacking slots.
	TArray<AcFloatingCombatText::FNumber> Numbers;
	// #2409: the killer's lines wait until this frame's hits have spawned, so the blow that killed is a candidate.
	TArray<const FAcUiCombatHit*> KillerLines;
	for (const FAcUiCombatHit& Hit : PendingHits)
	{
		AcFloatingCombatText::FNumber Number;
		if (AcFloatingCombatText::MakeNumber(Hit, Number))
		{
			Numbers.Add(MoveTemp(Number));
		}
		else if (Hit.bText && Hit.bOutgoing && !Hit.bEvasion)
		{
			KillerLines.Add(&Hit);
		}
	}
	for (const FAcUiVitalChange& Change : PendingVitalChanges)
	{
		AcFloatingCombatText::FNumber Number;
		if (AcFloatingCombatText::MakeNumber(Change, Number))
		{
			Numbers.Add(MoveTemp(Number));
		}
	}
	for (const FAcUiSystemMessage& Message : PendingResists)
	{
		AcFloatingCombatText::FNumber Number;
		if (AcFloatingCombatText::MakeNumber(Message, Number))
		{
			Numbers.Add(MoveTemp(Number));
		}
	}
	if (!Model || !Mirror || !UiModel)
	{
		PendingHits.Reset();
		PendingVitalChanges.Reset();
		PendingResists.Reset();
		return;
	}
	const bool bFirstPerson = Camera && Camera->IsFirstPersonView();
	const int64 PlayerIid = static_cast<int64>(PlayerGuid);
	// #2341 S2 and #2409: the player's rows, read each spawn (Apply takes effect on the next number).
	const UMattekarPlayerSettings* Settings = UMattekarPlayerSettings::Get();
	AcFloatingCombatText::FFilters Filters;
	if (Settings)
	{
		Filters.Direction = Settings->GetFloatingCombatText();
		Filters.bShowMisses = Settings->GetFloatingCombatTextMisses();
		Filters.bHideEvadesOnYou = Settings->GetFloatingCombatTextHideSelfEvades();
		Filters.bHideNoDamageOnYou = Settings->GetFloatingCombatTextHideNoDamageTaken();
		Filters.bHideResistsOnYou = Settings->GetFloatingCombatTextHideSelfResists();
		Filters.bHideEvadesOnTarget = Settings->GetFloatingCombatTextHideTargetEvades();
		Filters.bHideNoDamageOnTarget = Settings->GetFloatingCombatTextHideNoDamageDealt();
		Filters.bHideResistsOnTarget = Settings->GetFloatingCombatTextHideTargetResists();
	}
	const auto SpawnOn = [this](int64 AnchorIid, const AcFloatingCombatText::FNumber& Number)
	{
		const AActor* Actor = AnchorIid > 0 && AnchorIid <= MAX_uint32
			? Mirror->FindMirroredActor(static_cast<uint32>(AnchorIid)) : nullptr;
		if (!Actor)
		{
			return; // nothing on screen to ride: drop it
		}
		// #2409: a number on you starts at your legs and falls; the rest stand on the head.
		Model->Spawn(AnchorIid, Number.bOutgoing ? AcWorldOverlayAnchor::HeadOffset(*Actor)
			: AcWorldOverlayAnchor::LegsOffset(*Actor), Number);
	};
	for (const AcFloatingCombatText::FNumber& Number : Numbers)
	{
		const int64 AnchorIid = AcFloatingCombatText::ResolveAnchor(Number, PlayerIid, bFirstPerson,
			UiModel->GetSelection(), UiModel->GetRadar());
		if (Number.bOutgoing && AnchorIid != 0)
		{
			// A kill candidate even when the settings hide its number, with where it stands now.
			Model->NoteTarget(Number.Name, AnchorIid);
			if (const AActor* Target = AnchorIid <= MAX_uint32 ? Mirror->FindMirroredActor(static_cast<uint32>(AnchorIid)) : nullptr)
			{
				Model->SetTargetHead(AnchorIid, Target->GetActorLocation() + AcWorldOverlayAnchor::HeadOffset(*Target));
			}
		}
		if (AcFloatingCombatText::IsShown(Number, Filters))
		{
			SpawnOn(AnchorIid, Number);
		}
	}
	if (!KillerLines.IsEmpty())
	{
		const FAcUiSelection& Selection = UiModel->GetSelection();
		TArray<FString> Candidates;
		for (const AcFloatingCombatText::FRecentTarget& Target : Model->GetRecentTargets())
		{
			Candidates.Add(Target.Name);
		}
		if (Selection.bValid && Selection.bHasTarget)
		{
			Candidates.Add(Selection.Name);
		}
		const AcFloatingCombatText::FRecentTarget* LastSelection = Model->GetLastSelection();
		if (LastSelection)
		{
			Candidates.Add(LastSelection->Name);
		}
		for (const FAcUiCombatHit* Line : KillerLines)
		{
			AcFloatingCombatText::FNumber Skull;
			if (!AcFloatingCombatText::MakeKill(*Line, Candidates, Skull) || !AcFloatingCombatText::IsShown(Skull, Filters))
			{
				continue;
			}
			const int64 AnchorIid = AcFloatingCombatText::ResolveKillAnchor(Skull, Model->GetRecentTargets(), LastSelection,
				PlayerIid, Selection, UiModel->GetRadar());
			const AActor* Actor = AnchorIid > 0 && AnchorIid <= MAX_uint32
				? Mirror->FindMirroredActor(static_cast<uint32>(AnchorIid)) : nullptr;
			const AcFloatingCombatText::FRecentTarget* Fallen = Model->FindRecentTarget(AnchorIid);
			if (!Fallen && LastSelection && LastSelection->Iid == AnchorIid)
			{
				Fallen = LastSelection;
			}
			if (!Actor && Fallen && Fallen->bHasWorldHead)
			{
				// Seen live: the creature's object is gone by the time its killer line lands.
				Model->SpawnAtWorld(AnchorIid, Fallen->WorldHead, Skull);
			}
			else
			{
				SpawnOn(AnchorIid, Skull);
			}
		}
	}
	PendingHits.Reset();
	PendingVitalChanges.Reset();
	PendingResists.Reset();
}

int32 UAcFloatingCombatTextDomain::PaintNumbers(const FGeometry& Geometry, FSlateWindowElementList& OutDrawElements,
	int32 LayerId, float InheritedOpacity) const
{
	if (!Model || Model->IsEmpty() || !Mirror || !Subsystem)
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
	// Incoming numbers never show in first person, those already rising included (the user's 7(b)).
	const bool bFirstPerson = Camera && Camera->IsFirstPersonView();

	for (const FAcFloatingCombatTextEntry& Entry : Model->GetEntries())
	{
		if (bFirstPerson && !Entry.bOutgoing)
		{
			continue;
		}
		const AActor* Actor = Entry.bWorldFixed ? nullptr : Mirror->FindMirroredActor(static_cast<uint32>(Entry.AnchorIid));
		if (!Actor && !Entry.bWorldFixed)
		{
			continue;
		}
		const FVector Start = Actor ? Actor->GetActorLocation() + Entry.AnchorOffset : Entry.AnchorOffset;
		FVector2D StartPixels = FVector2D::ZeroVector;
		if (FVector::DotProduct(Start - View.Location, Forward) <= 1.0 ||
			!Controller->ProjectWorldLocationToScreen(Start, StartPixels))
		{
			continue; // behind the camera
		}
		const FAcFloatingCombatTextPose Pose = FAcFloatingCombatTextModel::PoseFor(Entry);
		const float Opacity = Pose.Opacity * InheritedOpacity;
		if (Opacity <= 0.0f)
		{
			continue;
		}
		FSlateFontInfo Font = AcTextStyle::Font(AcTextStyle::EAcTextRole::Badge, AcTextStyle::EAcTextSurface::Hud,
			Entry.bPeriodic ? GPeriodicFontSize : Entry.bCritical ? GCriticalFontSize : GNumberFontSize);
		const FVector2f Anchor = UE::Slate::CastToVector2f(StartPixels) * PixelToLocal + Pose.Offset;
		if (Entry.bKill)
		{
			// The skull scales with a plain number's font (Text Scale) and pops as a crit does.
			const float Size = GSkullUnits * Pose.Scale * static_cast<float>(Font.Size) / static_cast<float>(GNumberFontSize);
			AcPaintSkull(OutDrawElements, LayerId, Geometry, Anchor, Size, Opacity);
			continue;
		}
		Font.Size *= Pose.Scale;
		Font.OutlineSettings.OutlineSize = GOutlineSize;
		Font.OutlineSettings.OutlineColor = FLinearColor(0.0f, 0.0f, 0.0f, GOutlineAlpha * Opacity);
		const FVector2f TextSize = UE::Slate::CastToVector2f(Measure->Measure(Entry.Text, Font));
		// Centred on its anchor: standing on it (its baseline there), or hanging from it (a number on you).
		const FVector2f TopLeft(Anchor.X - TextSize.X * 0.5f, Pose.bBelowAnchor ? Anchor.Y : Anchor.Y - TextSize.Y);
		FLinearColor Color = AcEntryColor(Entry);
		Color.A *= Opacity;
		FSlateDrawElement::MakeText(OutDrawElements, LayerId,
			Geometry.ToPaintGeometry(TextSize, FSlateLayoutTransform(TopLeft)), Entry.Text, Font,
			ESlateDrawEffect::None, Color);
	}
	return LayerId + 3; // the skull's outline, bone and sockets
}

void UAcFloatingCombatTextDomain::EnsureOverlay()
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
	Overlay = SNew(SAcFloatingCombatText).Owner(this);
	Viewport->AddViewportWidgetContent(Overlay.ToSharedRef(), AcUiZBands::FloatingCombatText);
	OverlayViewport = Viewport;
}

void UAcFloatingCombatTextDomain::TeardownOverlay()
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

void UAcFloatingCombatTextDomain::ClearNumbers()
{
	PendingHits.Reset();
	PendingVitalChanges.Reset();
	PendingResists.Reset();
	if (Model)
	{
		Model->Clear();
	}
}
