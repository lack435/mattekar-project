#include "AcMotionCapture.h"

#include "AcNativeMotionCapture.h"
#include "AcObjectMirror.h"
#include "Containers/Map.h"
#include "AcUiZBands.h"
#include "Engine/GameViewportClient.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/PlayerController.h"
#include "Rendering/DrawElements.h"
#include "Rendering/SlateRenderer.h"
#include "Styling/CoreStyle.h"
#include "Widgets/SLeafWidget.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Logging/LogMacros.h"
#include "Misc/OutputDevice.h"
#include "Util/AcFrameMath.h"

DEFINE_LOG_CATEGORY_STATIC(LogAcMotionDebug, Log, All);

// #7283 motion debug view: what each nearby creature's simulation is doing, projected over the view each frame.
// The colours, also logged and shown on screen while the view is on:
static const FColor SimulatedColor = FColor::White;     // the client simulation's position (cross) and facing
static const FColor ServerColor = FColor::Cyan;         // the newest server position, a line from the simulation
static const FColor DrawnColor = FColor::Green;         // where the actor is drawn (after smoothing)
static const FColor VelocityColor = FColor::Yellow;     // velocity, the distance covered in 0.5 s
static const FColor MoveToColor = FColor(64, 128, 255); // the move-to steering point, and a line to its target
static const FColor StickyColor = FColor::Magenta;      // the sticky target, while stuck to one
static const FColor CollisionColor = FColor::Red;       // a collision push off the intended path, x5, held 0.5 s

static bool bMotionDebugDrawing = false;
// A push lasts one native step; hold it on screen long enough to see.
static constexpr double PushHoldSeconds = 0.5;
static constexpr double PushDrawScale = 5.0;

struct FHeldPush
{
	FVector Push{FVector::ZeroVector};
	uint32 ObjectId = 0;
	double Seconds = 0.0;
};

static TMap<uint32, FHeldPush> HeldPushes;

struct FMotionDebugLabel
{
	FVector Location{FVector::ZeroVector};
	FString Text;
};

struct FMotionDebugLine
{
	FVector Start{FVector::ZeroVector};
	FVector End{FVector::ZeroVector};
	FColor Color{FColor::White};
	float Thickness = 1.0f;
};

// The newest frame's shapes and labels, painted by a viewport overlay: world debug lines and strings do not reach the
// Original View image, and strings need a HUD the game view does not run.
static TArray<FMotionDebugLine> MotionDebugLines;
static TArray<FMotionDebugLabel> MotionDebugLabels;
static TSharedPtr<SWidget> MotionDebugOverlay;
static TWeakObjectPtr<UGameViewportClient> MotionDebugViewport;
static TWeakObjectPtr<UWorld> MotionDebugWorld;

struct FMotionDebugLegendEntry
{
	const FColor* Color = nullptr;
	const TCHAR* Text = nullptr;
};

static const FMotionDebugLegendEntry MotionDebugLegend[] = {
	{&SimulatedColor, TEXT("white cross = client sim (+ facing line)")},
	{&ServerColor, TEXT("cyan ring = last server position (age in label)")},
	{&DrawnColor, TEXT("green square = drawn actor")},
	{&VelocityColor, TEXT("yellow arrow = velocity (0.5 s)")},
	{&MoveToColor, TEXT("blue cross = move-to steering point, thin line = to its target")},
	{&StickyColor, TEXT("magenta line = sticky target")},
	{&CollisionColor, TEXT("red arrow = collision push x5 (held 0.5 s), label: what it hit")},
};

static FString DescribeLegend()
{
	FString Legend = TEXT("ac.Mirror.DebugMotion:");
	for (const FMotionDebugLegendEntry& Entry : MotionDebugLegend)
	{
		Legend += FString(TEXT(" ")) + Entry.Text + TEXT(";");
	}
	return Legend;
}

bool AcMotionCapture::IsDebugDrawing()
{
	return bMotionDebugDrawing;
}

/** AC world metres to a UE location; an AC direction or offset maps with the same axes, no origin. */
static FVector AcOffsetToUe(const FVector& AcMeters)
{
	return FVector(AcMeters.X * AcUtil::AcToUe, -AcMeters.Y * AcUtil::AcToUe, AcMeters.Z * AcUtil::AcToUe);
}

static void AddLine(const FVector& Start, const FVector& End, const FColor& Color, float Thickness = 1.0f)
{
	MotionDebugLines.Add({Start, End, Color, Thickness});
}

/** A three-axis cross: a point marker. */
static void AddMarker(const FVector& Center, double Size, const FColor& Color, float Thickness = 1.0f)
{
	AddLine(Center - FVector(Size, 0.0, 0.0), Center + FVector(Size, 0.0, 0.0), Color, Thickness);
	AddLine(Center - FVector(0.0, Size, 0.0), Center + FVector(0.0, Size, 0.0), Color, Thickness);
	AddLine(Center - FVector(0.0, 0.0, Size), Center + FVector(0.0, 0.0, Size), Color, Thickness);
}

/** A horizontal ring. */
static void AddRing(const FVector& Center, double Radius, const FColor& Color, float Thickness = 1.0f)
{
	constexpr int32 Segments = 12;
	for (int32 Index = 0; Index < Segments; ++Index)
	{
		const double A = 2.0 * UE_DOUBLE_PI * Index / Segments;
		const double B = 2.0 * UE_DOUBLE_PI * (Index + 1) / Segments;
		AddLine(Center + FVector(FMath::Cos(A), FMath::Sin(A), 0.0) * Radius,
			Center + FVector(FMath::Cos(B), FMath::Sin(B), 0.0) * Radius, Color, Thickness);
	}
}

/** A horizontal square. */
static void AddSquare(const FVector& Center, double HalfSize, const FColor& Color, float Thickness = 1.0f)
{
	const FVector Corners[4] = {Center + FVector(-HalfSize, -HalfSize, 0.0), Center + FVector(HalfSize, -HalfSize, 0.0),
		Center + FVector(HalfSize, HalfSize, 0.0), Center + FVector(-HalfSize, HalfSize, 0.0)};
	for (int32 Index = 0; Index < 4; ++Index)
	{
		AddLine(Corners[Index], Corners[(Index + 1) % 4], Color, Thickness);
	}
}

/** A horizontal arrow from Start to End. */
static void AddArrow(const FVector& Start, const FVector& End, const FColor& Color, float Thickness = 1.0f)
{
	AddLine(Start, End, Color, Thickness);
	const FVector Direction = (End - Start).GetSafeNormal2D();
	const double HeadSize = FMath::Min(20.0, 0.4 * FVector::Dist2D(Start, End));
	const FVector Side(-Direction.Y, Direction.X, 0.0);
	AddLine(End, End - Direction * HeadSize + Side * HeadSize * 0.5, Color, Thickness);
	AddLine(End, End - Direction * HeadSize - Side * HeadSize * 0.5, Color, Thickness);
}

static FString DescribeForward(uint32 Command)
{
	switch (Command)
	{
	case 0x41000003u:
		return TEXT("Ready");
	case 0x44000007u:
		return TEXT("Run");
	case 0x45000005u:
		return TEXT("Walk");
	case 0x45000006u:
		return TEXT("WalkBack");
	default:
		return FString::Printf(TEXT("%08X"), Command);
	}
}

static void EnsureMotionDebugOverlay(UWorld& World);

void AcMotionCapture::DrawMotionDebug(UWorld& World, const UAcObjectMirror& Mirror)
{
	const TArray<FAcNativeMotionRow> Rows = AcNativeMotionCapture::CopyLiveView();
	EnsureMotionDebugOverlay(World);
	MotionDebugLines.Reset();
	MotionDebugLabels.Reset();
	TMap<uint32, FVector> Positions;
	for (const FAcNativeMotionRow& Row : Rows)
	{
		Positions.Add(Row.ObjectId, AcUtil::AcWorldToUe(Row.Simulated, &World));
	}
	const double Now = FPlatformTime::Seconds();
	const FVector Lift(0.0, 0.0, 50.0);
	for (const FAcNativeMotionRow& Row : Rows)
	{
		const FVector Simulated = Positions[Row.ObjectId] + Lift;
		AddMarker(Simulated, 12.0, SimulatedColor, 2.0f);
		AddLine(Simulated, Simulated + AcOffsetToUe(Row.Facing) * 60.0 / AcUtil::AcToUe, SimulatedColor);
		if (Row.bPlayer)
		{
			continue;
		}
		if (const AActor* Actor = Mirror.FindMirroredActor(Row.ObjectId))
		{
			AddSquare(Actor->GetActorLocation() + Lift, 18.0, DrawnColor);
		}
		if (Row.bHasServer)
		{
			const FVector Server = AcUtil::AcWorldToUe(Row.Server, &World) + Lift;
			AddRing(Server, 12.0, ServerColor);
			AddLine(Simulated, Server, ServerColor);
		}
		const FVector Velocity = AcOffsetToUe(Row.Velocity) * 0.5;
		if (Velocity.SizeSquared2D() > 1.0)
		{
			AddArrow(Simulated, Simulated + FVector(Velocity.X, Velocity.Y, 0.0), VelocityColor);
		}
		if (Row.bHasMoveToPoint)
		{
			const FVector Point = AcUtil::AcWorldToUe(Row.MoveToPoint, &World) + Lift;
			AddMarker(Point, 25.0, MoveToColor);
			AddLine(Simulated, Point, MoveToColor);
		}
		if (const FVector* Target = Row.MoveTargetId ? Positions.Find(Row.MoveTargetId) : nullptr)
		{
			AddLine(Simulated + FVector(0.0, 0.0, 10.0), *Target + Lift, MoveToColor);
		}
		if (const FVector* Target = Row.StickyTargetId ? Positions.Find(Row.StickyTargetId) : nullptr)
		{
			AddLine(Simulated + FVector(0.0, 0.0, 20.0), *Target + Lift, StickyColor, 2.0f);
		}
		if (Row.CollisionPush.SizeSquared2D() > 1.0e-4)
		{
			HeldPushes.Add(Row.ObjectId, {Row.CollisionPush, Row.CollisionObjectId, Now});
		}
		FString PushText;
		if (const FHeldPush* Held = HeldPushes.Find(Row.ObjectId); Held && Now - Held->Seconds <= PushHoldSeconds)
		{
			const FVector Push = AcOffsetToUe(Held->Push) * PushDrawScale;
			AddArrow(Simulated, Simulated + FVector(Push.X, Push.Y, 0.0), CollisionColor, 3.0f);
			PushText = FString::Printf(TEXT(" push %.2fm vs %s"), Held->Push.Size2D(),
				Held->ObjectId ? *FString::Printf(TEXT("%08X"), Held->ObjectId) : TEXT("world"));
		}
		const FString State = Row.StickyTargetId ? TEXT("STICKY") : (Row.bMoveToActive ? TEXT("MOVETO") : TEXT("IDLE"));
		const FString Label = FString::Printf(TEXT("%08X %s %s q%u srv %.2fs%s"), Row.ObjectId,
			*DescribeForward(Row.Forward), *State, Row.Queued, Row.ServerAgeSeconds, *PushText);
		MotionDebugLabels.Add({Simulated + FVector(0.0, 0.0, 70.0), Label});
	}
}

/** Hit-test-invisible overlay that paints the legend and each creature's shapes and label. */
class SAcMotionDebugOverlay final : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SAcMotionDebugOverlay) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& Args)
	{
		SetVisibility(EVisibility::HitTestInvisible);
		ForceVolatile(true);
	}

	FVector2D ComputeDesiredSize(float) const override
	{
		return FVector2D::ZeroVector;
	}

	int32 OnPaint(const FPaintArgs& Args, const FGeometry& Geometry, const FSlateRect& CullingRect,
		FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& Style, bool bParentEnabled) const override
	{
		const UWorld* World = MotionDebugWorld.Get();
		APlayerController* Controller = World ? World->GetFirstPlayerController() : nullptr;
		UGameViewportClient* Viewport = MotionDebugViewport.Get();
		FVector2D PixelSize = FVector2D::ZeroVector;
		if (Viewport)
		{
			Viewport->GetViewportSize(PixelSize);
		}
		const FVector2f LocalSize = UE::Slate::CastToVector2f(Geometry.GetLocalSize());
		if (!Controller || PixelSize.X <= 0.0 || LocalSize.X <= 0.0f || !FSlateApplication::IsInitialized())
		{
			return LayerId;
		}
		const float PixelToLocal = LocalSize.X / static_cast<float>(PixelSize.X);
		const FSlateFontInfo Font = FCoreStyle::GetDefaultFontStyle("Mono", 9);
		const TSharedRef<FSlateFontMeasure> Measure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
		const auto DrawText = [&](const FString& Text, const FVector2f& Position, const FLinearColor& Color)
		{
			const FVector2f Size = UE::Slate::CastToVector2f(Measure->Measure(Text, Font));
			FSlateDrawElement::MakeText(OutDrawElements, LayerId + 1,
				Geometry.ToPaintGeometry(Size, FSlateLayoutTransform(Position + FVector2f(1.0f, 1.0f))), Text, Font,
				ESlateDrawEffect::None, FLinearColor(0.0f, 0.0f, 0.0f, 0.9f));
			FSlateDrawElement::MakeText(OutDrawElements, LayerId + 2,
				Geometry.ToPaintGeometry(Size, FSlateLayoutTransform(Position)), Text, Font, ESlateDrawEffect::None, Color);
		};
		for (const FMotionDebugLine& Line : MotionDebugLines)
		{
			FVector2D Start;
			FVector2D End;
			if (Controller->ProjectWorldLocationToScreen(Line.Start, Start) && Controller->ProjectWorldLocationToScreen(Line.End, End))
			{
				const TArray<FVector2f> Points{UE::Slate::CastToVector2f(Start) * PixelToLocal,
					UE::Slate::CastToVector2f(End) * PixelToLocal};
				FSlateDrawElement::MakeLines(OutDrawElements, LayerId, Geometry.ToPaintGeometry(), Points,
					ESlateDrawEffect::None, FLinearColor(Line.Color), true, Line.Thickness);
			}
		}
		FVector2f LegendPosition(20.0f, LocalSize.Y * 0.4f);
		for (const FMotionDebugLegendEntry& Entry : MotionDebugLegend)
		{
			DrawText(Entry.Text, LegendPosition, FLinearColor(*Entry.Color));
			LegendPosition.Y += 14.0f;
		}
		for (const FMotionDebugLabel& Label : MotionDebugLabels)
		{
			FVector2D Pixels;
			if (Controller->ProjectWorldLocationToScreen(Label.Location, Pixels))
			{
				DrawText(Label.Text, UE::Slate::CastToVector2f(Pixels) * PixelToLocal, FLinearColor::White);
			}
		}
		return LayerId + 2;
	}
};

static void TeardownMotionDebugOverlay()
{
	if (MotionDebugOverlay.IsValid())
	{
		if (UGameViewportClient* Viewport = MotionDebugViewport.Get())
		{
			Viewport->RemoveViewportWidgetContent(MotionDebugOverlay.ToSharedRef());
		}
	}
	MotionDebugOverlay.Reset();
	MotionDebugViewport.Reset();
}

/** PIE end: drop the overlay and the last frame with the world; the view comes back with the next session's frames. */
static void HandleMotionDebugWorldCleanup(UWorld* World, bool bSessionEnded, bool bCleanupResources)
{
	if (World && World == MotionDebugWorld.Get())
	{
		TeardownMotionDebugOverlay();
		MotionDebugWorld.Reset();
		MotionDebugLines.Reset();
		MotionDebugLabels.Reset();
		HeldPushes.Reset();
	}
}

static void EnsureMotionDebugOverlay(UWorld& World)
{
	static const FDelegateHandle WorldCleanupHandle =
		FWorldDelegates::OnWorldCleanup.AddStatic(&HandleMotionDebugWorldCleanup);
	MotionDebugWorld = &World;
	UGameViewportClient* Viewport = World.GetGameViewport();
	if (MotionDebugOverlay.IsValid() && MotionDebugViewport.Get() == Viewport)
	{
		return;
	}
	TeardownMotionDebugOverlay();
	if (Viewport)
	{
		MotionDebugOverlay = SNew(SAcMotionDebugOverlay);
		Viewport->AddViewportWidgetContent(MotionDebugOverlay.ToSharedRef(), AcUiZBands::PickDebug);
		MotionDebugViewport = Viewport;
	}
}

static void ConfigureMotionDebug(const TArray<FString>& Arguments, FOutputDevice& Output)
{
	const bool bEnable = Arguments.IsEmpty() ? !bMotionDebugDrawing : FCString::Atoi(*Arguments[0]) != 0;
	const double RadiusMeters = Arguments.Num() > 1 ? FCString::Atod(*Arguments[1]) : 40.0;
	bMotionDebugDrawing = bEnable;
	HeldPushes.Reset();
	MotionDebugLines.Reset();
	MotionDebugLabels.Reset();
	if (!bEnable)
	{
		TeardownMotionDebugOverlay();
	}
	AcNativeMotionCapture::SetLiveView(bEnable, RadiusMeters);
	if (bEnable)
	{
		UE_LOG(LogAcMotionDebug, Display, TEXT("%s"), *DescribeLegend());
		Output.Logf(TEXT("ac.Mirror.DebugMotion on, radius %.1f m (native backend). %s"),
			RadiusMeters > 0.0 ? RadiusMeters : 40.0, *DescribeLegend());
	}
	else
	{
		Output.Log(TEXT("ac.Mirror.DebugMotion off"));
	}
}

static FAutoConsoleCommandWithArgsAndOutputDevice MotionDebugCommand(
	TEXT("ac.Mirror.DebugMotion"),
	TEXT("1 [radius_m, default 40] / 0: draw each nearby creature's client sim, last server and drawn positions, ")
	TEXT("velocity, move-to and sticky targets and collision pushes in the world (native backend)."),
	FConsoleCommandWithArgsAndOutputDeviceDelegate::CreateStatic(&ConfigureMotionDebug));
