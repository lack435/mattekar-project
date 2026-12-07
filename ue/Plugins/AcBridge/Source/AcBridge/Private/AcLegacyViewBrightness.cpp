#include "AcLegacyViewSurface.h"

#include "AcLegacyViewDomain.h"
#include "AcFrameContext.h"
#include "AcOriginalViewBrightness.h"
#include "AcUiZBands.h"
#include "Containers/UnrealString.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Rendering/DrawElements.h"
#include "RenderingThread.h"
#include "Widgets/SLeafWidget.h"

namespace
{
	class FAcOriginalViewBrightnessDraw final : public ICustomSlateElement
	{
	public:
		FAcOriginalViewBrightnessDraw(const FIntRect& InViewport, float InBrightness)
			: Viewport(InViewport), Brightness(InBrightness) {}

		bool Matches(const FIntRect& Rect, float Value) const
		{
			return Viewport == Rect && Brightness == Value;
		}

		void Draw_RenderThread(FRDGBuilder& Graph, const FDrawPassInputs& Inputs) override
		{
			if (Inputs.OutputTexture && !Inputs.bOutputIsHDRDisplay && !Inputs.bWireFrame)
			{
				const FIntPoint Offset(FMath::RoundToInt32(Inputs.ElementsOffset.X),
					FMath::RoundToInt32(Inputs.ElementsOffset.Y));
				AcOriginalView::AddBrightnessPass(Graph, *Inputs.OutputTexture,
					FIntRect(Viewport.Min + Offset, Viewport.Max + Offset), Brightness);
			}
		}

	private:
		FIntRect Viewport;
		float Brightness = 0.0f;
	};
}

class SAcOriginalViewBrightness final : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SAcOriginalViewBrightness) {}
	SLATE_END_ARGS()

	void Construct(const FArguments&) {}
	~SAcOriginalViewBrightness() override { ReleaseDraw(); }

	void SetBrightness(float Value)
	{
		if (Brightness != Value)
		{
			Brightness = Value;
			Invalidate(EInvalidateWidgetReason::Paint);
		}
	}

private:
	int32 OnPaint(const FPaintArgs&, const FGeometry& Geometry, const FSlateRect&,
		FSlateWindowElementList& Elements, int32 Layer, const FWidgetStyle&, bool) const override
	{
		const FSlateRect Bounds = Geometry.GetRenderBoundingRect();
		const FIntRect Rect(FMath::RoundToInt32(Bounds.Left), FMath::RoundToInt32(Bounds.Top),
			FMath::RoundToInt32(Bounds.Right), FMath::RoundToInt32(Bounds.Bottom));
		if (!Draw || !Draw->Matches(Rect, Brightness))
		{
			ReleaseDraw();
			Draw = MakeShared<FAcOriginalViewBrightnessDraw>(Rect, Brightness);
		}
		FSlateDrawElement::MakeCustom(Elements, Layer, Draw);
		return Layer + 1;
	}

	void ReleaseDraw() const
	{
		if (Draw)
		{
			// Slate keeps a weak element reference and a raw pointer in submitted batches.
			ENQUEUE_RENDER_COMMAND(AcReleaseOriginalViewBrightness)(
				[Retired = MoveTemp(Draw)](FRHICommandListImmediate&) mutable { Retired.Reset(); });
		}
	}

	FVector2D ComputeDesiredSize(float) const override { return FVector2D::ZeroVector; }
	mutable TSharedPtr<FAcOriginalViewBrightnessDraw> Draw;
	float Brightness = 0.0f;
};

void UAcLegacyViewSurface::UpdateBrightness(UGameViewportClient* Viewport)
{
	if (!Viewport || BrightnessViewport.Get() != Viewport)
	{
		if (UGameViewportClient* Previous = BrightnessViewport.Get(); Previous && BrightnessLayer)
		{
			Previous->RemoveViewportWidgetContent(BrightnessLayer.ToSharedRef());
		}
		BrightnessLayer.Reset();
		BrightnessViewport = Viewport;
	}
	if (!Viewport)
	{
		return;
	}
	if (BrightnessPreferences.Poll(Owner ? Owner->Subsystem.Get() : nullptr))
	{
		float Value = 0.0f;
		const FString Setting = BrightnessPreferences.Read(TEXT("Render.ScreenBrightness"));
		ScreenBrightness = LexTryParseString(Value, *Setting) && FMath::IsFinite(Value) ? Value : 0.0f;
	}
	if (!BrightnessLayer)
	{
		SAssignNew(BrightnessLayer, SAcOriginalViewBrightness).Visibility(EVisibility::HitTestInvisible);
		Viewport->AddViewportWidgetContent(BrightnessLayer.ToSharedRef(), AcUiZBands::OriginalViewBrightness);
	}
	BrightnessLayer->SetBrightness(ScreenBrightness);
}

#if WITH_DEV_AUTOMATION_TESTS
bool UAcLegacyViewSurface::OwnsBrightnessLayer(const SWidget& Widget) const
{
	return BrightnessLayer.Get() == &Widget;
}
#endif

void UAcLegacyViewDomain::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
#if !UE_BUILD_SHIPPING
	SyncViewSwitchTiming(Ctx.bInWorld ? Ctx.World : nullptr);
#endif
	TickPresentation(Ctx, Dt);
	SyncOriginalViewBrightness(Ctx.World);
#if !UE_BUILD_SHIPPING
	SubmitViewSwitchTiming();
#endif
}

void UAcLegacyViewDomain::RequestExit(const FString& Reason, double SourcePressSeconds)
{
	RememberSessionViewChoice(false);
	SuspendPresentation(Reason, SourcePressSeconds);
}

void UAcLegacyViewDomain::SuspendPresentation(const FString& Reason, double SourcePressSeconds)
{
	SyncOriginalViewBrightness(nullptr);
	ExitPresentation(Reason, SourcePressSeconds);
}

void UAcLegacyViewDomain::SyncOriginalViewBrightness(UWorld* World)
{
	if (Surface)
	{
		const bool bApply = Mode == EAcLegacyViewMode::Original && !bUiPreviewActive && World;
		Surface->UpdateBrightness(bApply ? World->GetGameViewport() : nullptr);
	}
}
