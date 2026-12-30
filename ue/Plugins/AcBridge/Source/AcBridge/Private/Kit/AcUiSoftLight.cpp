#include "Kit/AcUiSoftLight.h"

#include "AcTextStyle.h"

#include "Brushes/SlateRoundedBoxBrush.h"
#include "Framework/Application/SlateApplication.h"
#include "Layout/Geometry.h"
#include "MaterialShared.h"
#include "Materials/Material.h"
#include "Materials/MaterialInterface.h"
#include "Misc/CoreDelegates.h"
#include "RHI.h"
#include "Rendering/DrawElements.h"
#include "Rendering/SlateRenderer.h"
#include "SlateMaterialBrush.h"
#include "Templates/Function.h"
#include "UObject/StrongObjectPtr.h"

using EAcLightRole = AcTextStyle::EAcPaletteRole;

namespace
{
	static constexpr const TCHAR* GAcSoftLightMaterialPath = TEXT("/Game/Mattekar/UI/M_UiSoftLight.M_UiSoftLight");

	struct FAcSoftLightCache
	{
		TStrongObjectPtr<UMaterialInterface> Material;
		TUniquePtr<FSlateMaterialBrush> Brush;
		bool bLoadAttempted = false;
		bool bShutdownBound = false;

		void Reset()
		{
			Brush.Reset();
			Material.Reset();
			bLoadAttempted = false;
		}

		const FSlateBrush* GetBrush()
		{
			if (!bShutdownBound)
			{
				bShutdownBound = true;
				FCoreDelegates::OnEnginePreExit.AddLambda([this]() { Reset(); });
			}
			if (!bLoadAttempted)
			{
				bLoadAttempted = true;
				if (UMaterialInterface* Loaded = LoadObject<UMaterialInterface>(nullptr, GAcSoftLightMaterialPath))
				{
					// Submits and waits for this tiny UI material's shader map on first load so frame 0 draws it
					// with no hitch or fallback (in cooked builds the shader map is already complete).
					Loaded->EnsureIsComplete();
					Material.Reset(Loaded);
					Brush = MakeUnique<FSlateMaterialBrush>(*Loaded, FVector2D(64.0, 64.0));
				}
			}
			if (!Material.IsValid() || !Brush.IsValid())
			{
				return nullptr;
			}
			const FMaterialResource* Resource = Material->GetMaterialResource(GMaxRHIShaderPlatform);
			if (!Resource || !Resource->IsGameThreadShaderMapComplete())
			{
				return nullptr;
			}
			return Brush.Get();
		}
	};

	FAcSoftLightCache& SoftLightCache()
	{
		static FAcSoftLightCache Cache;
		return Cache;
	}

	bool AcTryGetSoftLightHandle(FSlateResourceHandle& OutHandle)
	{
		if (!FSlateApplication::IsInitialized())
		{
			return false;
		}
		FSlateRenderer* Renderer = FSlateApplication::Get().GetRenderer();
		if (!Renderer)
		{
			return false;
		}
		const FSlateBrush* Brush = SoftLightCache().GetBrush();
		if (!Brush)
		{
			return false;
		}
		OutHandle = Renderer->GetResourceHandle(*Brush);
		return OutHandle.IsValid();
	}

	bool AcPaintSoftLightBox(FSlateWindowElementList& OutDrawElements, int32 LayerId, const FGeometry& Geometry,
		const FLinearColor& Color, float Outset, float Inset, bool bPool)
	{
		const float Whole = FMath::Clamp(Color.A, 0.0f, 0.98f);
		if (Whole <= 0.002f)
		{
			return true;
		}
		FSlateResourceHandle Handle;
		if (!AcTryGetSoftLightHandle(Handle))
		{
			return false;
		}
		const FVector2f Size(Geometry.GetLocalSize());
		const FVector2f OuterSize = Size + FVector2f(2.0f * Outset, 2.0f * Outset);
		if (OuterSize.X <= 2.0f || OuterSize.Y <= 2.0f)
		{
			return true;
		}
		const FVector2f OuterHalf = OuterSize * 0.5f;
		const float Span = FMath::Max(0.001f, Outset + Inset);
		const FVector2f HalfNorm = OuterHalf / Span;
		const bool bTight = !bPool && Inset <= 0.001f;
		const float BaseRadius = bPool ? 1.0f : (bTight ? 1.15f : 2.0f);
		const FVector2f InnerNorm(HalfNorm.X - BaseRadius, HalfNorm.Y - BaseRadius);
		const FVector2f EncodedInner(
			bPool ? InnerNorm.X - 1000.0f : InnerNorm.X,
			bTight ? InnerNorm.Y + 1000.0f : InnerNorm.Y);
		const FColor VertexColor = FLinearColor(Color.R, Color.G, Color.B, Whole).ToFColor(true);
		const FSlateRenderTransform& Transform = Geometry.GetAccumulatedRenderTransform();

		const FVector2f MinPos(-Outset, -Outset);
		const FVector2f MaxPos(Size.X + Outset, Size.Y + Outset);
		TArray<FSlateVertex> Vertices;
		Vertices.Reserve(4);
		Vertices.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(Transform, FVector2f(MinPos.X, MinPos.Y),
			FVector2f(-HalfNorm.X, -HalfNorm.Y), EncodedInner, VertexColor));
		Vertices.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(Transform, FVector2f(MaxPos.X, MinPos.Y),
			FVector2f(HalfNorm.X, -HalfNorm.Y), EncodedInner, VertexColor));
		Vertices.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(Transform, FVector2f(MaxPos.X, MaxPos.Y),
			FVector2f(HalfNorm.X, HalfNorm.Y), EncodedInner, VertexColor));
		Vertices.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(Transform, FVector2f(MinPos.X, MaxPos.Y),
			FVector2f(-HalfNorm.X, HalfNorm.Y), EncodedInner, VertexColor));
		static const TArray<SlateIndex> Indices = {0, 1, 2, 0, 2, 3};
		FSlateDrawElement::MakeCustomVerts(OutDrawElements, LayerId, Handle, Vertices, Indices, nullptr, 0, 0);
		return true;
	}
}

void AcUiSoftLight::WarmMaterial()
{
	SoftLightCache().GetBrush();
}

static FLinearColor AcLightScale(const FLinearColor& Color, float Scale, float Alpha)
{
	return FLinearColor(Color.R * Scale, Color.G * Scale, Color.B * Scale, Alpha);
}

/** Fallback when M_UiSoftLight cannot load: GrowAt gives how far past Geometry's box each step reaches. */
static int32 AcPaintLightSteps(FSlateWindowElementList& OutDrawElements, int32 LayerId, const FGeometry& Geometry,
	const FLinearColor& Color, float Outset, float Inset, int32 StepCount, TFunctionRef<float(float)> GrowAt)
{
	const float Whole = FMath::Clamp(Color.A, 0.0f, 0.98f);
	if (Whole <= 0.002f)
	{
		return LayerId;
	}
	// Each step covers the same share of what is left, so the middle, under all of them, comes to Whole.
	const float StepAlpha = 1.0f - FMath::Pow(1.0f - Whole, 1.0f / StepCount);
	const FVector2f Size(Geometry.GetLocalSize());
	for (int32 Step = 0; Step < StepCount; ++Step)
	{
		const float Grow = GrowAt((Step + 0.5f) / StepCount);
		const FVector2f StepSize = Size + FVector2f(2.0f * Grow, 2.0f * Grow);
		if (StepSize.X <= 2.0f || StepSize.Y <= 2.0f)
		{
			break;
		}
		const float Radius = FMath::Min(FMath::Min(StepSize.X, StepSize.Y) * 0.5f, FMath::Max(4.0f, Outset + Inset));
		const FSlateRoundedBoxBrush Box(FLinearColor::White, Radius);
		FSlateDrawElement::MakeBox(OutDrawElements, LayerId,
			Geometry.ToPaintGeometry(StepSize, FSlateLayoutTransform(FVector2f(-Grow, -Grow))), &Box,
			ESlateDrawEffect::None, FLinearColor(Color.R, Color.G, Color.B, StepAlpha));
	}
	return LayerId;
}

int32 AcUiSoftLight::Paint(FSlateWindowElementList& OutDrawElements, int32 LayerId, const FGeometry& Geometry,
	const FLinearColor& Color, float Outset, float Inset)
{
	if (AcPaintSoftLightBox(OutDrawElements, LayerId, Geometry, Color, Outset, Inset, false))
	{
		return LayerId;
	}
	static constexpr int32 StepCount = 14;
	return AcPaintLightSteps(OutDrawElements, LayerId, Geometry, Color, Outset, Inset, StepCount, [=](float Along)
	{
		// Closer steps near the middle: the fall-off eases out to nothing.
		return FMath::Lerp(Outset, -Inset, FMath::InterpEaseOut(0.0f, 1.0f, Along, 1.7f));
	});
}

int32 AcUiSoftLight::PaintPool(FSlateWindowElementList& OutDrawElements, int32 LayerId, const FGeometry& Geometry,
	const FLinearColor& Color, float Outset, float Inset)
{
	if (AcPaintSoftLightBox(OutDrawElements, LayerId, Geometry, Color, Outset, Inset, true))
	{
		return LayerId;
	}
	static constexpr int32 StepCount = 48;
	return AcPaintLightSteps(OutDrawElements, LayerId, Geometry, Color, Outset, Inset, StepCount, [=](float Along)
	{
		// Where a smooth step comes to Along.
		const float Eased = 0.5f - FMath::Sin(FMath::Asin(1.0f - 2.0f * Along) / 3.0f);
		return FMath::Lerp(Outset, -Inset, Eased);
	});
}

int32 AcUiSoftLight::PaintHalo(FSlateWindowElementList& OutDrawElements, int32 LayerId, const FGeometry& Geometry,
	const FLinearColor& Color, float OutsetX, float OutsetY, float InnerRatio)
{
	const float Whole = FMath::Clamp(Color.A, 0.0f, 0.98f);
	if (Whole <= 0.002f)
	{
		return LayerId;
	}
	const FVector2f Size(Geometry.GetLocalSize());
	if (Size.X + 2.0f * OutsetX <= 2.0f || Size.Y + 2.0f * OutsetY <= 2.0f)
	{
		return LayerId;
	}
	FSlateResourceHandle Handle;
	if (AcTryGetSoftLightHandle(Handle))
	{
		const FVector2f HaloTag(1000.0f + FMath::Clamp(InnerRatio, 0.0f, 0.95f), 0.0f);
		const FColor VertexColor = FLinearColor(Color.R, Color.G, Color.B, Whole).ToFColor(true);
		const FSlateRenderTransform& Transform = Geometry.GetAccumulatedRenderTransform();
		const FVector2f MinPos(-OutsetX, -OutsetY);
		const FVector2f MaxPos(Size.X + OutsetX, Size.Y + OutsetY);
		TArray<FSlateVertex> Vertices;
		Vertices.Reserve(4);
		Vertices.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(Transform, FVector2f(MinPos.X, MinPos.Y),
			FVector2f(-1.0f, -1.0f), HaloTag, VertexColor));
		Vertices.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(Transform, FVector2f(MaxPos.X, MinPos.Y),
			FVector2f(1.0f, -1.0f), HaloTag, VertexColor));
		Vertices.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(Transform, FVector2f(MaxPos.X, MaxPos.Y),
			FVector2f(1.0f, 1.0f), HaloTag, VertexColor));
		Vertices.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(Transform, FVector2f(MinPos.X, MaxPos.Y),
			FVector2f(-1.0f, 1.0f), HaloTag, VertexColor));
		static const TArray<SlateIndex> Indices = {0, 1, 2, 0, 2, 3};
		FSlateDrawElement::MakeCustomVerts(OutDrawElements, LayerId, Handle, Vertices, Indices, nullptr, 0, 0);
		return LayerId;
	}
	return PaintPool(OutDrawElements, LayerId, Geometry, Color, FMath::Max(OutsetX, OutsetY), 40.0f);
}

int32 AcUiSoftLight::PaintEdge(FSlateWindowElementList& OutDrawElements, int32 LayerId, const FGeometry& Geometry,
	const FLinearColor& Color, bool bFromTop)
{
	const float Whole = FMath::Clamp(Color.A, 0.0f, 1.0f);
	if (Whole <= 0.002f)
	{
		return LayerId;
	}
	const FVector2f Size(Geometry.GetLocalSize());
	if (Size.X <= 0.0f || Size.Y <= 0.0f)
	{
		return LayerId;
	}
	FSlateResourceHandle Handle;
	if (AcTryGetSoftLightHandle(Handle))
	{
		const float TopFromEdge = bFromTop ? 0.0f : 1.0f;
		const float BottomFromEdge = bFromTop ? 1.0f : 0.0f;
		const FVector2f EdgeTag(0.0f, -1000.0f);
		const FColor VertexColor = FLinearColor(Color.R, Color.G, Color.B, Whole).ToFColor(true);
		const FSlateRenderTransform& Transform = Geometry.GetAccumulatedRenderTransform();

		TArray<FSlateVertex> Vertices;
		Vertices.Reserve(4);
		Vertices.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(Transform, FVector2f(0.0f, 0.0f),
			FVector2f(0.0f, TopFromEdge), EdgeTag, VertexColor));
		Vertices.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(Transform, FVector2f(Size.X, 0.0f),
			FVector2f(1.0f, TopFromEdge), EdgeTag, VertexColor));
		Vertices.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(Transform, FVector2f(Size.X, Size.Y),
			FVector2f(1.0f, BottomFromEdge), EdgeTag, VertexColor));
		Vertices.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(Transform, FVector2f(0.0f, Size.Y),
			FVector2f(0.0f, BottomFromEdge), EdgeTag, VertexColor));
		static const TArray<SlateIndex> Indices = {0, 1, 2, 0, 2, 3};
		FSlateDrawElement::MakeCustomVerts(OutDrawElements, LayerId, Handle, Vertices, Indices, nullptr, 0, 0);
		return LayerId;
	}
	static constexpr int32 StopCount = 9;
	TArray<FSlateGradientStop> Stops;
	for (int32 Index = 0; Index < StopCount; ++Index)
	{
		const float Along = static_cast<float>(Index) / (StopCount - 1);
		const float FromEdge = bFromTop ? Along : 1.0f - Along;
		const float Light = FMath::SmoothStep(0.0f, 1.0f, FromEdge);
		Stops.Emplace(FVector2f(0.0f, Along * Size.Y), FLinearColor(Color.R, Color.G, Color.B, Whole * (1.0f - Light)));
	}
	FSlateDrawElement::MakeGradient(OutDrawElements, LayerId, Geometry.ToPaintGeometry(), MoveTemp(Stops),
		Orient_Horizontal, ESlateDrawEffect::None);
	return LayerId;
}

int32 AcUiSoftLight::PaintPlate(FSlateWindowElementList& OutDrawElements, int32 LayerId, const FGeometry& Geometry,
	const FPlateLight& Light, float Opacity)
{
	static constexpr float Radius = 4.0f;
	const FVector4f Corners(Radius, Radius, Radius, Radius);
	const FLinearColor Gold = AcTextStyle::Color(EAcLightRole::Accent);
	const FLinearColor Bright = AcTextStyle::Color(EAcLightRole::AccentStrong);
	const FVector2f Size(Geometry.GetLocalSize());
	const float Pressed = (1.08f + 0.20f * Light.Hover) * (1.0f - 0.36f * Light.Press);

	const float Around = (0.16f + 0.12f * Light.Glow + 0.22f * Light.Hover) * (1.0f - 0.6f * Light.Press) * Light.Around *
		Opacity;
	Paint(OutDrawElements, LayerId, Geometry, FLinearColor(Bright.R, Bright.G, Bright.B, Around), 26.0f, 0.0f);

	// The plate: lit from above, deeper at its foot.
	const FLinearColor Top = FMath::Lerp(Gold, Bright, 0.45f + 0.55f * Light.Hover);
	TArray<FSlateGradientStop> Plate;
	Plate.Emplace(FVector2f::ZeroVector, AcLightScale(Top, Pressed, Opacity));
	Plate.Emplace(FVector2f(0.0f, Size.Y * 0.5f), AcLightScale(Gold, Pressed * (0.90f + 0.14f * Light.Hover), Opacity));
	Plate.Emplace(FVector2f(0.0f, Size.Y), AcLightScale(Gold, Pressed * (0.58f + 0.14f * Light.Hover), Opacity));
	FSlateDrawElement::MakeGradient(OutDrawElements, LayerId + 1, Geometry.ToPaintGeometry(), MoveTemp(Plate),
		Orient_Horizontal, ESlateDrawEffect::None, Corners);

	// The light inside it: strongest behind the label.
	const FLinearColor Warm(1.0f, 0.92f, 0.70f, 1.0f);
	const float Inner = (0.16f + 0.08f * Light.Glow + 0.14f * Light.Hover) * (1.0f - Light.Press) * Opacity;
	TArray<FSlateGradientStop> Middle;
	Middle.Emplace(FVector2f(Size.X * 0.05f, 0.0f), AcLightScale(Warm, 1.0f, 0.0f));
	Middle.Emplace(FVector2f(Size.X * 0.32f, 0.0f), AcLightScale(Warm, 1.0f, Inner * 0.7f));
	Middle.Emplace(FVector2f(Size.X * 0.5f, 0.0f), AcLightScale(Warm, 1.0f, Inner));
	Middle.Emplace(FVector2f(Size.X * 0.68f, 0.0f), AcLightScale(Warm, 1.0f, Inner * 0.7f));
	Middle.Emplace(FVector2f(Size.X * 0.95f, 0.0f), AcLightScale(Warm, 1.0f, 0.0f));
	FSlateDrawElement::MakeGradient(OutDrawElements, LayerId + 2, Geometry.ToPaintGeometry(), MoveTemp(Middle),
		Orient_Vertical, ESlateDrawEffect::None, Corners);

	const FSlateRoundedBoxBrush Rim(FLinearColor::Transparent, Radius,
		FLinearColor(Warm.R, Warm.G, Warm.B, (0.45f + 0.35f * Light.Hover) * Opacity), 1.0f);
	FSlateDrawElement::MakeBox(OutDrawElements, LayerId + 3, Geometry.ToPaintGeometry(), &Rim, ESlateDrawEffect::None,
		FLinearColor::Transparent);
	if (Light.bFocusEdge)
	{
		// Clear of the plate: the pale edge would be lost on the gold.
		static constexpr float Gap = 5.0f;
		FLinearColor Edge = AcTextStyle::Color(EAcLightRole::Text);
		Edge.A *= Opacity;
		const FSlateRoundedBoxBrush Ring(FLinearColor::Transparent, Radius + Gap, Edge, 2.0f);
		FSlateDrawElement::MakeBox(OutDrawElements, LayerId + 3,
			Geometry.ToPaintGeometry(Size + FVector2f(2.0f * Gap, 2.0f * Gap), FSlateLayoutTransform(FVector2f(-Gap, -Gap))),
			&Ring, ESlateDrawEffect::None, FLinearColor::Transparent);
	}
	return LayerId + 3;
}

FLinearColor AcUiSoftLight::PlateInk()
{
	FLinearColor Ink = AcTextStyle::Color(EAcLightRole::PanelInset);
	Ink.A = 1.0f;
	return Ink;
}

float AcUiSoftLight::GlowAt(double Seconds, bool bStill)
{
	static constexpr double BreathSeconds = 4.8;
	return bStill ? 0.5f : 0.5f - 0.5f * static_cast<float>(FMath::Cos(UE_DOUBLE_TWO_PI * FMath::Frac(Seconds / BreathSeconds)));
}
