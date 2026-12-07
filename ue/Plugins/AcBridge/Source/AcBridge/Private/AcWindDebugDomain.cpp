#include "AcWindDebugDomain.h"

#include "AcAssetLibrary.h"
#include "AcBiomeRestingPress.h"
#include "AcBiomeSurfaceResponse.h"
#include "AcBridgeSubsystem.h"
#include "AcFrameContext.h"
#include "AcPresentationFrame.h"
#include "AcVegetationWind.h"
#include "DrawDebugHelpers.h"
#include "AcBridgeLog.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialParameterCollectionInstance.h"
#include "Util/AcWindGust.h"
#include "Util/AcWindWake.h"

static TAutoConsoleVariable<int32> CVarWindDebug(
	TEXT("ac.WindDebug"), 0,
	TEXT("Wind debug overlay: 1 draws the gust field around the player, each class's distance-fade ")
	TEXT("rings and the contact and resting-press stamps, as MF_AcBiomeMotion receives them."),
	ECVF_Default);

// The gust grid spans WindDebugGridHalfCells cells either side of the player, WindDebugGridSpacingCm apart.
static constexpr int32 WindDebugGridHalfCells = 8;
static constexpr double WindDebugGridSpacingCm = 300.0;
// Arrows float this far above the ground, drawn over the scene so grass cannot hide them.
static constexpr double WindDebugArrowLiftCm = 120.0;
static constexpr double WindDebugFullDriveArrowCm = 260.0;

static FLinearColor WindDebugReadVector(const UMaterialParameterCollectionInstance& Instance, const TCHAR* Name)
{
	FLinearColor Value = FLinearColor::Transparent;
	Instance.GetVectorParameterValue(FName(Name), Value);
	return Value;
}

static float WindDebugReadScalar(const UMaterialParameterCollectionInstance& Instance, const TCHAR* Name)
{
	float Value = 0.0f;
	Instance.GetScalarParameterValue(FName(Name), Value);
	return Value;
}

static double WindDebugGroundHeight(const UWorld& World, const FVector& Above, double FallbackZ)
{
	FHitResult Hit;
	const FVector Start = Above + FVector(0.0, 0.0, 1500.0);
	const FVector End = Above - FVector(0.0, 0.0, 3000.0);
	return World.LineTraceSingleByChannel(Hit, Start, End, ECC_Visibility) ? Hit.ImpactPoint.Z : FallbackZ;
}

static void WindDebugDrawFadeRings(const UWorld& World, const FVector& Center, float RadiusCm, const FColor& Color)
{
	if (RadiusCm <= 0.0f)
	{
		return;
	}
	const FVector X{1.0, 0.0, 0.0};
	const FVector Y{0.0, 1.0, 0.0};
	DrawDebugCircle(&World, Center, 0.55 * RadiusCm, 96, Color, false, -1.0f, SDPG_World, 2.0f, X, Y, false);
	DrawDebugCircle(&World, Center, 0.85 * RadiusCm, 96, Color, false, -1.0f, SDPG_World, 6.0f, X, Y, false);
	DrawDebugCircle(&World, Center, RadiusCm, 96, Color.WithAlpha(110), false, -1.0f, SDPG_World, 1.0f, X, Y, false);
}

void UAcWindDebugDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Assets = Owner.GetDomain<UAcAssetLibrary>();
}

void UAcWindDebugDomain::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	if (CVarWindDebug.GetValueOnGameThread() == 0 || !Ctx.bInWorld || !Ctx.World || !Assets ||
		!Assets->BiomeMotionMPC)
	{
		return;
	}
	const UWorld& World = *Ctx.World;
	const UMaterialParameterCollectionInstance* Instance =
		World.GetParameterCollectionInstance(Assets->BiomeMotionMPC);
	if (!Instance)
	{
		return;
	}
	const FLinearColor Wind = WindDebugReadVector(*Instance, TEXT("BiomeWind"));
	const FLinearColor PhaseOffset = WindDebugReadVector(*Instance, TEXT("WindPhaseOffset"));
	const FLinearColor View = WindDebugReadVector(*Instance, TEXT("WindView"));
	const float Snow = AcWindClamp(WindDebugReadScalar(*Instance, TEXT("SnowWindBlend")));
	const bool bReduced = WindDebugReadScalar(*Instance, TEXT("BiomeReducedMotion")) > 0.0f;
	const FVector Player = Ctx.PresentationFrame().PlayerUeLocation;
	const float WindAmount = AcWindClamp(FVector2D(Wind.R, Wind.G).Size());
	const float Time = World.GetTimeSeconds();

	if (WindAmount > 0.0001f)
	{
		// The shader's gust coordinates: absolute XY (rebase-stable) on and across the heading.
		const FVector2D Direction = FVector2D(Wind.R, Wind.G) / WindAmount;
		const FVector2D CrossWind{-Direction.Y, Direction.X};
		const FVector Origin{World.OriginLocation};
		const FVector Downwind{Direction.X, Direction.Y, 0.0};
		for (int32 GridY = -WindDebugGridHalfCells; GridY <= WindDebugGridHalfCells; ++GridY)
		{
			for (int32 GridX = -WindDebugGridHalfCells; GridX <= WindDebugGridHalfCells; ++GridX)
			{
				FVector Point = Player + FVector(GridX * WindDebugGridSpacingCm, GridY * WindDebugGridSpacingCm, 0.0);
				Point.Z = WindDebugGroundHeight(World, Point, Player.Z) + WindDebugArrowLiftCm;
				const FVector2D Absolute{Point.X + Origin.X, Point.Y + Origin.Y};
				const float Along = FVector2D::DotProduct(Absolute, Direction) + PhaseOffset.R;
				const float Across = FVector2D::DotProduct(Absolute, CrossWind) + PhaseOffset.G;
				const float Gust = AcWindGust::Force(Along, Across, Time, WindAmount, Snow);
				const FColor Color = FLinearColor::LerpUsingHSV(FLinearColor(0.1f, 0.3f, 1.0f),
					FLinearColor::Red, AcWindClamp(Gust)).ToFColor(true);
				// The steady wind's share, then each front's gust on top.
				const double Length = WindDebugFullDriveArrowCm * WindAmount * (0.3 + 0.7 * AcWindClamp(Gust));
				const FVector Tip = Point + Downwind * Length;
				DrawDebugDirectionalArrow(&World, Point, Tip, 50.0f, Color, false, -1.0f, SDPG_Foreground, 4.0f);
			}
		}
	}

	if (View.A > 0.0f)
	{
		const FVector Camera{View.R, View.G, Player.Z + 20.0};
		WindDebugDrawFadeRings(World, Camera, AcVegetationWind::GroundCoverRadiusCm(), FColor::Green);
		WindDebugDrawFadeRings(World, Camera, AcVegetationWind::TreeRadiusCm(), FColor::Cyan);
	}

	for (int32 Index = 0; Index < static_cast<int32>(FAcBiomeDeformationFieldV1::MaxShaderStamps); ++Index)
	{
		const FLinearColor Contact = WindDebugReadVector(*Instance, *FString::Printf(TEXT("BiomeContact%d"), Index));
		const FLinearColor Direction =
			WindDebugReadVector(*Instance, *FString::Printf(TEXT("BiomeContactDirection%d"), Index));
		if (Direction.B <= 0.0f)
		{
			continue;
		}
		const FVector Center{Contact.R, Contact.G, Contact.B + 10.0};
		const double Radius = FMath::Max(Contact.A, 1.0f);
		const FColor Color = Direction.A > 0.0f ? FColor::Yellow : FColor::Orange;
		DrawDebugCircle(&World, Center, Radius, 32, Color, false, -1.0f, SDPG_Foreground, 2.0f,
			FVector(1.0, 0.0, 0.0), FVector(0.0, 1.0, 0.0), false);
		DrawDebugDirectionalArrow(&World, Center,
			Center + FVector(Direction.R, Direction.G, 0.0) * Radius * Direction.B, 25.0f, Color, false,
			-1.0f, SDPG_Foreground, 2.0f);
	}

	for (int32 Index = 0; Index < FAcBiomeRestingPressV1::MaxShaderStamps; ++Index)
	{
		const FLinearColor Rest = WindDebugReadVector(*Instance, *FString::Printf(TEXT("BiomeRest%d"), Index));
		const FLinearColor Extent = WindDebugReadVector(*Instance, *FString::Printf(TEXT("BiomeRestExtent%d"), Index));
		if (Extent.B <= 0.0f)
		{
			continue;
		}
		// Kind (w): 0 a resting object (magenta), above 0 a character parting the grass (cyan).
		const FLinearColor Full = Extent.A > 0.0f ? FLinearColor(0.3f, 1.0f, 1.0f) : FLinearColor(1.0f, 0.4f, 1.0f);
		const FColor Color = FLinearColor::LerpUsingHSV(FLinearColor(0.2f, 0.2f, 0.2f), Full,
			AcWindClamp(Extent.B)).ToFColor(true);
		DrawDebugBox(&World, FVector(Rest.R, Rest.G, Rest.B), FVector(Extent.R, Extent.G, 5.0),
			FQuat(FVector::UpVector, Rest.A), Color, false, -1.0f, SDPG_Foreground, 2.0f);
	}

	// The circle the shader tests before any press slot (white): grass outside it skips them all.
	const FLinearColor Bounds = WindDebugReadVector(*Instance, TEXT("BiomeRestBounds"));
	int32 LivePresses = 0;
	for (int32 Index = 0; Index < FAcBiomeRestingPressV1::MaxShaderStamps; ++Index)
	{
		LivePresses += WindDebugReadVector(*Instance, *FString::Printf(TEXT("BiomeRestExtent%d"), Index)).B > 0.0f;
	}
	if (Bounds.A > 0.0f)
	{
		DrawDebugCircle(&World, FVector(Bounds.R, Bounds.G, Player.Z + 15.0), Bounds.B, 64, FColor::White, false,
			-1.0f, SDPG_World, 1.5f, FVector(1.0, 0.0, 0.0), FVector(0.0, 1.0, 0.0), false);
	}

	// Spell wakes (#4951): each stretch of flight a projectile left in the wind, from where it was to where it went,
	// pale as it rings down, with its reach drawn round its newer end.
	AcWindWake::FState Wakes;
	AcWindWake::Read(*Instance, Wakes);
	for (const AcWindWake::FSlot& Slot : Wakes.Slots)
	{
		const FColor Color = FLinearColor::LerpUsingHSV(FLinearColor(0.5f, 0.5f, 0.5f), FLinearColor(1.0f, 0.5f, 0.0f),
			AcWindClamp(Slot.Strength)).ToFColor(true);
		DrawDebugDirectionalArrow(&World, Slot.Start, Slot.End, 60.0f, Color, false, -1.0f, SDPG_Foreground, 5.0f);
		DrawDebugCircle(&World, Slot.End, Slot.ReachCm, 32, Color, false, -1.0f, SDPG_Foreground, 1.5f,
			FVector(1.0, 0.0, 0.0), FVector(0.0, 1.0, 0.0), false);
	}

	// On-screen debug messages do not show in the mirror's viewport, so the numbers go to the log.
	if (Time >= NextStatusLogSeconds)
	{
		NextStatusLogSeconds = Time + 1.0;
		const float Heading = FMath::RadiansToDegrees(FMath::Atan2(Wind.G, Wind.R));
		UE_LOG(LogAcBridge, Display,
			TEXT("AC_WIND_DEBUG strength=%.2f heading=%.0f storm=%.2f snow=%.2f reduced=%d ")
			TEXT("ground_cover_radius_m=%.0f tree_radius_m=%.0f presses=%d press_bounds_m=%.1f wakes=%d wake_bounds_m=%.1f"),
			WindAmount, Heading < 0.0f ? Heading + 360.0f : Heading, AcWindGust::StormAmount(WindAmount),
			Snow, bReduced ? 1 : 0, AcVegetationWind::GroundCoverRadiusCm() / 100.0f,
			AcVegetationWind::TreeRadiusCm() / 100.0f, LivePresses, Bounds.A > 0.0f ? Bounds.B / 100.0f : 0.0f,
			Wakes.Slots.Num(), Wakes.BoundsRadius / 100.0f);
	}
}
