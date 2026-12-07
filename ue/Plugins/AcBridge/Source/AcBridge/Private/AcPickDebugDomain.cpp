#include "AcPickDebugDomain.h"

#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcFrameContext.h" // FAcFrameContextV2 -- own the include (unity-blob independence)
#include "AcUiZBands.h"
#include "AcWorldPick.h"

#include "Camera/PlayerCameraManager.h"
#include "DrawDebugHelpers.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Rendering/DrawElements.h"
#include "Rendering/SlateRenderer.h"
#include "Styling/CoreStyle.h"
#include "Widgets/SLeafWidget.h"

using AcWorldPick::EVerdict;

static TAutoConsoleVariable<int32> CVarPickDebug(
	TEXT("ac.PickDebug"), 0,
	TEXT("Cursor-pick debug display: 1 shows what a click would pick under the cursor and why, and logs ")
	TEXT("every click's pick as AC_PICK lines. See also ac.PickDebug.Freeze and ac.PickDebug.Dump."),
	ECVF_Default);

// The panel lists at most this many objects; the dump always has them all.
static constexpr int32 MaxPanelRows = 14;

static FColor VerdictColor(EVerdict Verdict)
{
	switch (Verdict)
	{
	case EVerdict::Chosen: return FColor::Green;
	case EVerdict::Behind: return FColor::Yellow;
	case EVerdict::Occluded: return FColor::Red;
	case EVerdict::NearMissLost: return FColor::Orange;
	case EVerdict::NearMissOccluded: return FColor(200, 70, 70);
	case EVerdict::SelfDeferred: return FColor::Cyan;
	case EVerdict::NoGeometry: return FColor::Magenta;
	default: return FColor(170, 170, 170);
	}
}

/** "triangles hit 3.4m" / "bone-boxes off 9.5px 4.1m" / "... behind X @ 8.2m": the numbers behind a verdict. */
static FString DescribeEvidence(const FAcWorldPickCandidateReport& Candidate)
{
	const AcWorldPick::FCandidate& R = Candidate.Result;
	FString Text = AcWorldPick::ShapeSourceName(Candidate.Source);
	if (R.bExactHit)
	{
		Text += FString::Printf(TEXT(" hit %.1fm"), R.HitDistance / 100.0);
	}
	else if (R.bNearMiss)
	{
		Text += FString::Printf(TEXT(" off %.1fpx %.1fm"), R.MissPixels, R.NearDistance / 100.0);
	}
	else if (Candidate.Boxes.Num() > 0)
	{
		Text += TEXT(" through its bounds, missed its surface");
	}
	if (!Candidate.OccluderName.IsEmpty())
	{
		Text += FString::Printf(TEXT(" behind %s @ %.1fm"), *Candidate.OccluderName, Candidate.OccluderDistance / 100.0);
	}
	return Text;
}

static UAcPickDebugDomain* FindPickDebugDomain(UWorld* World)
{
	// The editor console may hand the editor world; the stack runs in PIE.
	if (GEngine)
	{
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
		{
			if (Context.WorldType == EWorldType::PIE && Context.World())
			{
				World = Context.World();
				break;
			}
		}
	}
	UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	return Bridge ? Bridge->GetDomain<UAcPickDebugDomain>() : nullptr;
}

static FAutoConsoleCommandWithWorldAndArgs GPickDebugFreezeCommand(
	TEXT("ac.PickDebug.Freeze"),
	TEXT("Hold (or release) the pick the debug display shows, so the camera can move around it."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		if (UAcPickDebugDomain* Domain = FindPickDebugDomain(World))
		{
			const bool bFrozen = Domain->ToggleFreeze();
			UE_LOG(LogAcBridge, Display, TEXT("ac.PickDebug.Freeze: %s"), bFrozen ? TEXT("held") : TEXT("live"));
		}
	}));

static FAutoConsoleCommandWithWorldAndArgs GPickDebugDumpCommand(
	TEXT("ac.PickDebug.Dump"),
	TEXT("Log the debug display's current pick (or the last click's) as AC_PICK lines. Optional arg: a nonce."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		const FString Nonce = Args.Num() > 0 ? Args[0] : TEXT("0");
		if (UAcPickDebugDomain* Domain = FindPickDebugDomain(World))
		{
			Domain->Dump(Nonce);
		}
		else
		{
			UE_LOG(LogAcBridge, Display, TEXT("AC_PICK_DUMP nonce=%s ok=0 reason=no-bridge"), *Nonce);
		}
	}));

/** Hit-test-invisible overlay; all the drawing is the domain's PaintOverlay. */
class SAcPickDebugOverlay final : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SAcPickDebugOverlay) {}
		SLATE_ARGUMENT(TWeakObjectPtr<const UAcPickDebugDomain>, Owner)
	SLATE_END_ARGS()

	void Construct(const FArguments& Args)
	{
		Owner = Args._Owner;
		SetVisibility(EVisibility::HitTestInvisible);
		ForceVolatile(true); // the pick and camera change every frame
	}

	virtual FVector2D ComputeDesiredSize(float) const override
	{
		return FVector2D::ZeroVector;
	}

	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry,
		const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements,
		int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override
	{
		const UAcPickDebugDomain* Domain = Owner.Get();
		if (!Domain || !FSlateApplication::IsInitialized())
		{
			return LayerId;
		}
		return Domain->PaintOverlay(AllottedGeometry, OutDrawElements, LayerId);
	}

private:
	TWeakObjectPtr<const UAcPickDebugDomain> Owner;
};

void UAcPickDebugDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
}

void UAcPickDebugDomain::Deinitialize()
{
	OnBridgeLost();
	Subsystem = nullptr;
}

void UAcPickDebugDomain::OnBridgeLost()
{
	TeardownOverlay();
	LiveReport.Reset();
	ClickReport.Reset();
	bFrozen = false;
}

bool UAcPickDebugDomain::IsEnabled()
{
	return CVarPickDebug.GetValueOnGameThread() != 0;
}

void UAcPickDebugDomain::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	if (!IsEnabled())
	{
		TeardownOverlay();
		LiveReport.Reset();
		bFrozen = false;
		return;
	}
	if (!Ctx.bInWorld || !Subsystem)
	{
		return;
	}
	if (!bFrozen || !LiveReport)
	{
		if (!LiveReport)
		{
			LiveReport = MakeShared<FAcWorldPickReport>();
		}
		Subsystem->PickUseTargetUnderCursor(Ctx.PlayerGuid, LiveReport.Get());
	}
	DrawWorldShapes(*LiveReport);
	EnsureOverlay();
}

void UAcPickDebugDomain::NoteCommandPick(const FAcWorldPickReport& Report, const FString& Verbs)
{
	ClickReport = MakeShared<FAcWorldPickReport>(Report);
	ClickVerbs = Verbs;
	ClickSeconds = FPlatformTime::Seconds();
	TArray<FString> Lines;
	Report.Describe(Lines);
	UE_LOG(LogAcBridge, Display, TEXT("AC_PICK_CLICK verbs=%s"), *Verbs);
	for (const FString& Line : Lines)
	{
		UE_LOG(LogAcBridge, Display, TEXT("%s"), *Line);
	}
}

bool UAcPickDebugDomain::ToggleFreeze()
{
	bFrozen = !bFrozen;
	return bFrozen;
}

void UAcPickDebugDomain::Dump(const FString& Nonce) const
{
	const TSharedPtr<FAcWorldPickReport>& Report = LiveReport ? LiveReport : ClickReport;
	if (!Report)
	{
		UE_LOG(LogAcBridge, Display, TEXT("AC_PICK_DUMP nonce=%s ok=0 reason=%s"), *Nonce,
			IsEnabled() ? TEXT("no-pick-yet") : TEXT("ac.PickDebug-off"));
		return;
	}
	UE_LOG(LogAcBridge, Display, TEXT("AC_PICK_DUMP nonce=%s ok=1 source=%s frozen=%d"), *Nonce,
		LiveReport ? TEXT("live") : TEXT("click"), bFrozen ? 1 : 0);
	TArray<FString> Lines;
	Report->Describe(Lines);
	for (const FString& Line : Lines)
	{
		UE_LOG(LogAcBridge, Display, TEXT("%s"), *Line);
	}
}

void UAcPickDebugDomain::DrawWorldShapes(const FAcWorldPickReport& Report) const
{
	const UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	if (!World)
	{
		return;
	}
	// One-frame lines (lifetime -1), redrawn every tick, in the foreground group so walls do not
	// hide the shapes being explained.
	constexpr uint8 Depth = SDPG_Foreground;
	if (Report.bHaveBlocker)
	{
		DrawDebugPoint(World, Report.BlockerPoint, 12.0f, FColor::Magenta, false, -1.0f, Depth);
	}
	for (const FAcWorldPickCandidateReport& Candidate : Report.Candidates)
	{
		const FColor Color = VerdictColor(Candidate.Verdict);
		const bool bChosen = Candidate.Verdict == EVerdict::Chosen;
		const float Thickness = bChosen ? 2.0f : 0.0f;
		for (const AcWorldPick::FPickBox& Box : Candidate.Boxes)
		{
			DrawDebugBox(World, Box.Center, Box.Extent, Box.Rotation, Color, false, -1.0f, Depth, Thickness);
		}
		if (Candidate.Result.bExactHit)
		{
			DrawDebugPoint(World, Candidate.HitPoint, bChosen ? 14.0f : 9.0f, Color, false, -1.0f, Depth);
			if (Candidate.bHaveTriangle)
			{
				for (int32 Corner = 0; Corner < 3; ++Corner)
				{
					DrawDebugLine(World, Candidate.Triangle[Corner], Candidate.Triangle[(Corner + 1) % 3],
						Color, false, -1.0f, Depth, 1.5f);
				}
			}
		}
		else if (Candidate.Result.bNearMiss)
		{
			DrawDebugLine(World, Candidate.NearRayPoint, Candidate.NearPoint, Color, false, -1.0f, Depth, 1.0f);
			DrawDebugPoint(World, Candidate.NearPoint, 8.0f, Color, false, -1.0f, Depth);
		}
	}
}

int32 UAcPickDebugDomain::PaintOverlay(const FGeometry& Geometry, FSlateWindowElementList& OutDrawElements,
	int32 LayerId) const
{
	const FAcWorldPickReport* Report = LiveReport.Get();
	const UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	APlayerController* Controller = World ? World->GetFirstPlayerController() : nullptr;
	UGameViewportClient* Viewport = World ? World->GetGameViewport() : nullptr;
	const FVector2f LocalSize = UE::Slate::CastToVector2f(Geometry.GetLocalSize());
	FVector2D PixelSize = FVector2D::ZeroVector;
	if (Viewport)
	{
		Viewport->GetViewportSize(PixelSize);
	}
	if (!Report || !Controller || PixelSize.X <= 0.0 || LocalSize.X <= 0.0f)
	{
		return LayerId;
	}
	const float PixelToLocal = LocalSize.X / static_cast<float>(PixelSize.X);
	const FVector CameraForward = Controller->PlayerCameraManager
		? Controller->PlayerCameraManager->GetCameraRotation().Vector() : Report->RayDirection;
	const FVector CameraLocation = Controller->PlayerCameraManager
		? Controller->PlayerCameraManager->GetCameraLocation() : Report->RayOrigin;
	const auto Project = [&](const FVector& WorldPoint, FVector2f& OutLocal)
	{
		FVector2D Pixels;
		if (FVector::DotProduct(WorldPoint - CameraLocation, CameraForward) <= 1.0 ||
			!Controller->ProjectWorldLocationToScreen(WorldPoint, Pixels))
		{
			return false;
		}
		OutLocal = UE::Slate::CastToVector2f(Pixels) * PixelToLocal;
		return true;
	};

	const FSlateFontInfo LabelFont = FCoreStyle::GetDefaultFontStyle("Bold", 9);
	const FSlateFontInfo PanelFont = FCoreStyle::GetDefaultFontStyle("Mono", 9);
	const TSharedRef<FSlateFontMeasure> Measure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
	const FSlateBrush* White = FCoreStyle::Get().GetBrush(TEXT("WhiteBrush"));
	const auto DrawText = [&](const FString& Text, const FVector2f& Position, const FLinearColor& Color,
		const FSlateFontInfo& Font)
	{
		const FVector2f Size = UE::Slate::CastToVector2f(Measure->Measure(Text, Font));
		FSlateDrawElement::MakeText(OutDrawElements, LayerId + 1,
			Geometry.ToPaintGeometry(Size, FSlateLayoutTransform(Position + FVector2f(1.0f, 1.0f))),
			Text, Font, ESlateDrawEffect::None, FLinearColor(0.0f, 0.0f, 0.0f, 0.9f));
		FSlateDrawElement::MakeText(OutDrawElements, LayerId + 2,
			Geometry.ToPaintGeometry(Size, FSlateLayoutTransform(Position)),
			Text, Font, ESlateDrawEffect::None, Color);
	};

	// The pick point and the near-miss ring: an object whose shape reaches inside the ring is taken
	// when the ray itself touches nothing.
	FVector2f Cursor;
	if (Project(Report->RayOrigin + Report->RayDirection * 500.0, Cursor))
	{
		const float Radius = FMath::Max(2.0f, static_cast<float>(Report->TolerancePixels) * PixelToLocal);
		TArray<FVector2f> Ring;
		for (int32 Segment = 0; Segment <= 32; ++Segment)
		{
			const float Angle = 2.0f * UE_PI * static_cast<float>(Segment) / 32.0f;
			Ring.Add(Cursor + FVector2f(FMath::Cos(Angle), FMath::Sin(Angle)) * Radius);
		}
		FSlateDrawElement::MakeLines(OutDrawElements, LayerId + 1, Geometry.ToPaintGeometry(), MoveTemp(Ring),
			ESlateDrawEffect::None, FLinearColor(1.0f, 1.0f, 1.0f, 0.8f), true, 1.0f);
	}

	FVector2f Anchor;
	if (Report->bHaveBlocker && Project(Report->BlockerPoint, Anchor))
	{
		DrawText(FString::Printf(TEXT("first wall: %s %.1fm"), *Report->BlockerName, Report->BlockerDistance / 100.0),
			Anchor + FVector2f(8.0f, 4.0f), FLinearColor(FColor::Magenta), LabelFont);
	}
	for (const FAcWorldPickCandidateReport& Candidate : Report->Candidates)
	{
		if (Project(Candidate.LabelLocation, Anchor))
		{
			DrawText(FString::Printf(TEXT("0x%08X %s | %s"), Candidate.Id,
					AcWorldPick::VerdictName(Candidate.Verdict), *DescribeEvidence(Candidate)),
				Anchor + FVector2f(8.0f, -18.0f), FLinearColor(VerdictColor(Candidate.Verdict)), LabelFont);
		}
	}

	// The panel: what a click here would do, then every object weighed, nearest first.
	TArray<TPair<FString, FLinearColor>> Lines;
	Lines.Emplace(FString::Printf(TEXT("PICK DEBUG%s  ray=%s  near-miss ring %.0fpx  first wall: %s"),
		bFrozen ? TEXT(" [FROZEN]") : TEXT(""), Report->bCursorRay ? TEXT("cursor") : TEXT("screen center"),
		Report->TolerancePixels,
		Report->bHaveBlocker ? *FString::Printf(TEXT("%s %.1fm"), *Report->BlockerName, Report->BlockerDistance / 100.0)
			: TEXT("none")), FLinearColor::White);
	Lines.Emplace(Report->ChosenId != 0
		? FString::Printf(TEXT("click here -> 0x%08X (%s)"), Report->ChosenId, AcWorldPick::RuleName(Report->Rule))
		: FString(TEXT("click here -> nothing (a select clears the selection)")),
		FLinearColor(VerdictColor(Report->ChosenId != 0 ? EVerdict::Chosen : EVerdict::Missed)));
	for (int32 Index = 0; Index < Report->Candidates.Num() && Index < MaxPanelRows; ++Index)
	{
		const FAcWorldPickCandidateReport& Candidate = Report->Candidates[Index];
		Lines.Emplace(FString::Printf(TEXT("  0x%08X %-18s %s  [%s%s]"), Candidate.Id,
			AcWorldPick::VerdictName(Candidate.Verdict), *DescribeEvidence(Candidate),
			Candidate.MeshName.IsEmpty() ? *Candidate.ActorName : *Candidate.MeshName,
			Candidate.bSelf ? TEXT(", you") : (Candidate.bCharacter ? TEXT(", character") : TEXT(""))),
			FLinearColor(VerdictColor(Candidate.Verdict)));
	}
	if (Report->Candidates.Num() > MaxPanelRows)
	{
		Lines.Emplace(FString::Printf(TEXT("  ... %d more (ac.PickDebug.Dump)"),
			Report->Candidates.Num() - MaxPanelRows), FLinearColor::White);
	}
	Lines.Emplace(FString::Printf(TEXT("%d objects in range, %d near the cursor, %.2f ms"),
		Report->ConsideredCount, Report->Candidates.Num(), Report->PickMilliseconds), FLinearColor::Gray);
	if (const FAcWorldPickReport* Click = ClickReport.Get())
	{
		Lines.Emplace(FString::Printf(TEXT("last click (%s, %.0fs ago) -> 0x%08X (%s); full record: AC_PICK_CLICK in the log"),
			*ClickVerbs, FPlatformTime::Seconds() - ClickSeconds, Click->ChosenId,
			AcWorldPick::RuleName(Click->Rule)), FLinearColor(FColor::Cyan));
	}
	Lines.Emplace(TEXT("green chosen | yellow behind | red occluded | orange near miss | grey missed | cyan you"),
		FLinearColor::Gray);

	const float LineHeight = UE::Slate::CastToVector2f(Measure->Measure(TEXT("0x"), PanelFont)).Y + 2.0f;
	float Width = 0.0f;
	for (const TPair<FString, FLinearColor>& Line : Lines)
	{
		Width = FMath::Max(Width, static_cast<float>(Measure->Measure(Line.Key, PanelFont).X));
	}
	// Top center: clear of the vitals (top left) and the radar (top right).
	const FVector2f Origin(FMath::Max(8.0f, (LocalSize.X - Width) * 0.5f), 8.0f);
	FSlateDrawElement::MakeBox(OutDrawElements, LayerId,
		Geometry.ToPaintGeometry(FVector2f(Width + 16.0f, LineHeight * Lines.Num() + 12.0f),
			FSlateLayoutTransform(Origin - FVector2f(8.0f, 6.0f))),
		White, ESlateDrawEffect::None, FLinearColor(0.0f, 0.0f, 0.0f, 0.65f));
	for (int32 Index = 0; Index < Lines.Num(); ++Index)
	{
		DrawText(Lines[Index].Key, Origin + FVector2f(0.0f, LineHeight * Index), Lines[Index].Value, PanelFont);
	}
	return LayerId + 2;
}

void UAcPickDebugDomain::EnsureOverlay()
{
	if (Overlay.IsValid())
	{
		return;
	}
	UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	UGameViewportClient* Viewport = World ? World->GetGameViewport() : nullptr;
	if (!Viewport)
	{
		return; // no viewport yet (early load) -- try again next tick
	}
	Overlay = SNew(SAcPickDebugOverlay).Owner(this);
	Viewport->AddViewportWidgetContent(Overlay.ToSharedRef(), AcUiZBands::PickDebug);
	OverlayViewport = Viewport;
}

void UAcPickDebugDomain::TeardownOverlay()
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
