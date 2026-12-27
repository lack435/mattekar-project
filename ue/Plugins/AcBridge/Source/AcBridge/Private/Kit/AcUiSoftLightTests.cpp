#include "Kit/AcUiSoftLight.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcCharacterScreenScrim.h"
#include "AcCharacterScreenStyle.h"
#include "AcHudLayoutTestViewport.h"
#include "AcPreWorldScreenTestFixture.h"
#include "AcTextStyle.h"
#include "AcUiPresentation.h"
#include "Kit/AcUiButton.h"
#include "Util/AcConsoleVariableOverride.h"

#include "Blueprint/WidgetTree.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "MaterialShared.h"
#include "Materials/Material.h"
#include "Materials/MaterialInterface.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "RHI.h"
#include "Rendering/DrawElements.h"
#include "Widgets/SLeafWidget.h"

namespace AcUiSoftLightTests
{
	using namespace AcPreWorldScreenTests;

	class SFlatBackdrop final : public SLeafWidget
	{
	public:
		SLATE_BEGIN_ARGS(SFlatBackdrop) {}
			SLATE_ARGUMENT(FLinearColor, Color)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs)
		{
			SetCanTick(false);
			Color = InArgs._Color;
		}
		FVector2D ComputeDesiredSize(float) const override { return FVector2D::ZeroVector; }

		int32 OnPaint(const FPaintArgs&, const FGeometry& Geometry, const FSlateRect&,
			FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle&, bool) const override
		{
			FSlateDrawElement::MakeBox(OutDrawElements, LayerId, Geometry.ToPaintGeometry(),
				FCoreStyle::Get().GetBrush(TEXT("WhiteBrush")), ESlateDrawEffect::None, Color);
			return LayerId;
		}

		FLinearColor Color = FLinearColor::White;
	};

	/** Expected blended sRGB level (0..255) for quintic SmootherStep over a uniform backdrop rendered at SkySrgb. */
	static float ExpectedAroundSrgb(uint8 SkySrgb, float Whole, float u)
	{
		const float ClampedU = FMath::Clamp(u, 0.0f, 1.0f);
		const float f = ClampedU * ClampedU * ClampedU * (ClampedU * (ClampedU * 6.0f - 15.0f) + 10.0f);
		const float Alpha = 1.0f - FMath::Pow(1.0f - Whole, f);
		const float SkyLinear = FLinearColor::FromSRGBColor(FColor(SkySrgb, SkySrgb, SkySrgb, 255)).R;
		const float LinearOut = SkyLinear * (1.0f - Alpha);
		return static_cast<float>(FLinearColor(LinearOut, LinearOut, LinearOut, 1.0f).ToFColor(true).R);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiSoftLightSmoothEdgeTest, "Mattekar.UI.SoftLight.SmoothFalloff",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiSoftLightSmoothEdgeTest::RunTest(const FString&)
{
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: soft light pixel checks are skipped"));
		return true;
	}
	using namespace AcUiSoftLightTests;
	FAcConsoleVariableOverride Style;
	Style.Apply(TEXT("ac.Ui.Style"), TEXT("0"));
	const TOptional<bool> PriorContrast = AcUiPresentation::GetHighContrastOverride();
	AcUiPresentation::SetHighContrastOverride(false);
	ON_SCOPE_EXIT
	{
		AcUiPresentation::SetHighContrastOverride(PriorContrast);
		Style.Restore();
	};

	// Verify /Game/Mattekar/UI/M_UiSoftLight loads and has a complete shader map before frame 0 paints.
	AcUiSoftLight::WarmMaterial();
	UMaterialInterface* SoftMat = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Mattekar/UI/M_UiSoftLight.M_UiSoftLight"));
	if (!TestNotNull(TEXT("M_UiSoftLight asset loads"), SoftMat))
	{
		return false;
	}
	SoftMat->EnsureIsComplete();
	const FMaterialResource* Resource = SoftMat->GetMaterialResource(GMaxRHIShaderPlatform);
	if (!TestTrue(TEXT("M_UiSoftLight shader map is compiled and ready"),
		Resource && Resource->IsGameThreadShaderMapComplete()))
	{
		return false;
	}

	static constexpr float SkyLinear = 0.55f;
	static constexpr float Strength = 0.42f;
	FHudLayoutTestViewport Viewport;
	Viewport.Layer->AddSlot()[SNew(SFlatBackdrop).Color(FLinearColor(SkyLinear, SkyLinear, SkyLinear, 1.0f))];

	UWidgetTree* Tree = NewObject<UWidgetTree>(GetTransientPackage());
	UCanvasPanel* Canvas = Tree->ConstructWidget<UCanvasPanel>(UCanvasPanel::StaticClass(), TEXT("Canvas"));
	Tree->RootWidget = Canvas;

	UAcCharacterScreenScrim* Around = AcCharacterScreenStyle::MakeScrim(*Tree, TEXT("LogoAround"),
		EAcCharacterScreenEdge::Around, Strength);
	UCanvasPanelSlot* AroundSlot = Canvas->AddChildToCanvas(Around);
	AroundSlot->SetPosition(FVector2D(360.0, 320.0));
	AroundSlot->SetSize(FVector2D(760.0, 240.0));

	UAcCharacterScreenScrim* TopScrim = AcCharacterScreenStyle::MakeScrim(*Tree, TEXT("TopScrim"),
		EAcCharacterScreenEdge::Top, 0.5f);
	UCanvasPanelSlot* TopSlot = Canvas->AddChildToCanvas(TopScrim);
	TopSlot->SetPosition(FVector2D(0.0, 0.0));
	TopSlot->SetSize(FVector2D(1920.0, 150.0));

	UAcCharacterScreenScrim* Pool = AcCharacterScreenStyle::MakeScrim(*Tree, TEXT("CreatePool"),
		EAcCharacterScreenEdge::Pool, 0.55f);
	UCanvasPanelSlot* PoolSlot = Canvas->AddChildToCanvas(Pool);
	PoolSlot->SetPosition(FVector2D(1320.0, 420.0));
	PoolSlot->SetSize(FVector2D(320.0, 120.0));

	UAcCharacterScreenScrim* Halo = AcCharacterScreenStyle::MakeScrim(*Tree, TEXT("LogoHalo"),
		EAcCharacterScreenEdge::Halo, 0.46f);
	UCanvasPanelSlot* HaloSlot = Canvas->AddChildToCanvas(Halo);
	HaloSlot->SetPosition(FVector2D(1020.0, 740.0));
	HaloSlot->SetSize(FVector2D(520.0, 180.0));

	UAcUiButton* Primary = Tree->ConstructWidget<UAcUiButton>(UAcUiButton::StaticClass(), TEXT("PrimaryGlow"));
	Primary->SetRole(EAcUiButtonRole::Primary);
	Primary->SetLabel(NSLOCTEXT("MattekarTest", "SoftLightPlay", "Play"));
	Primary->SetLuminous(true, true);
	UCanvasPanelSlot* ButtonSlot = Canvas->AddChildToCanvas(Primary);
	ButtonSlot->SetPosition(FVector2D(630.0, 880.0));
	ButtonSlot->SetSize(FVector2D(220.0, 56.0));

	Viewport.Layer->AddSlot()[Canvas->TakeWidget()];

	// 1. 4K (3840x2160, UI Scale 2): verify smooth edge falloff, mean brightness, and clean boundaries.
	FFramePainter Painter4K(FIntPoint(3840, 2160));
	Painter4K.Scale = 2.0f;
	TArray<FColor> Pixels4K;
	if (!TestTrue(TEXT("4K offscreen paint succeeded"), Painter4K.Paint(Viewport, Pixels4K) && Pixels4K.Num() == 3840 * 2160))
	{
		return false;
	}
	TArray<FColor> Pixels4KRepeat;
	if (!TestTrue(TEXT("4K repeat paint succeeded"), Painter4K.Paint(Viewport, Pixels4KRepeat) && Pixels4KRepeat.Num() == 3840 * 2160))
	{
		return false;
	}
	TestTrue(TEXT("4K screen-space dither is deterministic across frames"), Pixels4K == Pixels4KRepeat);

	const int32 RowY = 880;
	const int32 StartX = 2208;
	const int32 EndX = 2352;
	auto ColumnMean = [&](int32 ColumnX)
	{
		double Acc = 0.0;
		for (int32 Dy = -2; Dy <= 2; ++Dy)
		{
			Acc += static_cast<double>(Pixels4K[(RowY + Dy) * 3840 + ColumnX].R);
		}
		return Acc / 5.0;
	};

	const FColor SkyPx = Pixels4K[RowY * 3840 + 100];
	const FColor OutsidePx = Pixels4K[RowY * 3840 + 2380];
	const FColor InsidePx = Pixels4K[RowY * 3840 + 1480];
	const float ExpectedInside = ExpectedAroundSrgb(SkyPx.R, Strength, 1.0f);

	double SumDiff = 0.0;
	int32 Count = 0;
	double MaxStep = 0.0;
	double PrevMean = ColumnMean(StartX);
	for (int32 X = StartX + 1; X <= EndX; ++X)
	{
		const float u = static_cast<float>(EndX - X) / static_cast<float>(EndX - StartX);
		const double Actual = ColumnMean(X);
		SumDiff += (Actual - ExpectedAroundSrgb(SkyPx.R, Strength, u));
		++Count;
		MaxStep = FMath::Max(MaxStep, FMath::Abs(Actual - PrevMean));
		PrevMean = Actual;
	}
	const double MeanBias = SumDiff / FMath::Max(Count, 1);

	TestEqual(TEXT("outside soft edge matches sky cleanly"), static_cast<float>(OutsidePx.R), static_cast<float>(SkyPx.R), 1.0f);
	TestEqual(TEXT("inside plateau matches expected darkness"), static_cast<float>(InsidePx.R), ExpectedInside, 1.5f);
	TestTrue(FString::Printf(TEXT("mean brightness across soft edge stays within 1.5 levels (got %.2f)"), MeanBias),
		FMath::Abs(MeanBias) <= 1.5);
	TestTrue(FString::Printf(TEXT("Around 4K edge falls smoothly with no stair steps (max step %.2f)"), MaxStep),
		MaxStep <= 2.0);

	// 2. Top scrim at 4K: smooth vertical ramp from dark edge to sky with no large jumps.
	auto TopRowMean = [&](int32 Y)
	{
		double Acc = 0.0;
		for (int32 Dx = -2; Dx <= 2; ++Dx)
		{
			Acc += static_cast<double>(Pixels4K[Y * 3840 + 600 + Dx].R);
		}
		return Acc / 5.0;
	};
	double TopMaxStep = 0.0;
	double PrevTop = TopRowMean(0);
	for (int32 Y = 1; Y < 300; ++Y)
	{
		const double Cur = TopRowMean(Y);
		TopMaxStep = FMath::Max(TopMaxStep, FMath::Abs(Cur - PrevTop));
		PrevTop = Cur;
	}
	TestTrue(FString::Printf(TEXT("Top scrim 4K falls smoothly (max step %.2f)"), TopMaxStep), TopMaxStep <= 1.5);
	TestTrue(TEXT("Top scrim reaches full sky by its bottom"), FMath::Abs(TopRowMean(299) - static_cast<double>(SkyPx.R)) <= 1.5);

	// 3. Pool at 4K: right edge (x = 3140..3520, y = 960) falls smoothly without steps.
	double PoolMaxStep = 0.0;
	auto PoolColMean = [&](int32 ColumnX)
	{
		double Acc = 0.0;
		for (int32 Dy = -2; Dy <= 2; ++Dy)
		{
			Acc += static_cast<double>(Pixels4K[(960 + Dy) * 3840 + ColumnX].R);
		}
		return Acc / 5.0;
	};
	double PrevPool = PoolColMean(3140);
	for (int32 X = 3141; X <= 3520; ++X)
	{
		const double Cur = PoolColMean(X);
		PoolMaxStep = FMath::Max(PoolMaxStep, FMath::Abs(Cur - PrevPool));
		PrevPool = Cur;
	}
	TestTrue(FString::Printf(TEXT("Pool 4K edge falls smoothly (max step %.2f)"), PoolMaxStep), PoolMaxStep <= 1.5);

	// 3b. Elliptical Halo at 4K: center (x=2560, y=1660) reaches full darkness, falls smoothly to sky with no box corner.
	auto HaloColMean = [&](int32 ColumnX)
	{
		double Acc = 0.0;
		for (int32 Dy = -2; Dy <= 2; ++Dy)
		{
			Acc += static_cast<double>(Pixels4K[(1660 + Dy) * 3840 + ColumnX].R);
		}
		return Acc / 5.0;
	};
	double HaloMaxStep = 0.0;
	double PrevHalo = HaloColMean(2560);
	for (int32 X = 2561; X <= 3400; ++X)
	{
		const double Cur = HaloColMean(X);
		HaloMaxStep = FMath::Max(HaloMaxStep, FMath::Abs(Cur - PrevHalo));
		PrevHalo = Cur;
	}
	TestTrue(FString::Printf(TEXT("Halo 4K horizontal falloff is silky smooth (max step %.2f)"), HaloMaxStep), HaloMaxStep <= 1.5);
	TestEqual(TEXT("Halo center matches expected darkness"),
		static_cast<float>(HaloColMean(2560)), ExpectedAroundSrgb(SkyPx.R, 0.46f, 1.0f), 2.0f);
	TestEqual(TEXT("Halo corner of bounding quad is clear sky (elliptical, not a box)"),
		static_cast<float>(Pixels4K[1360 * 3840 + 3320].R), static_cast<float>(SkyPx.R), 1.5f);

	// 4. Opacity fade: halving Around's opacity halves its darkening cleanly.
	Around->SetRenderOpacity(0.5f);
	TArray<FColor> PixelsFade;
	if (!TestTrue(TEXT("4K faded offscreen paint succeeded"), Painter4K.Paint(Viewport, PixelsFade) && PixelsFade.Num() == 3840 * 2160))
	{
		return false;
	}
	const FColor FadedInside = PixelsFade[RowY * 3840 + 1480];
	const float ExpectedFade = ExpectedAroundSrgb(SkyPx.R, Strength * 0.5f, 1.0f);
	TestEqual(TEXT("half opacity halves darkening smoothly"), static_cast<float>(FadedInside.R), ExpectedFade, 2.0f);
	Around->SetRenderOpacity(1.0f);

	// 5. High Contrast: luminous primary button keeps the kit's high-contrast label ink instead of PlateInk.
	const FColor PlateInk = AcUiSoftLight::PlateInk().ToFColor(true);
	const auto InkNow = [Primary]() { return Primary->GetStyle().NormalForeground.GetSpecifiedColor().ToFColor(true); };
	TestEqual(TEXT("Mattekar luminous button uses PlateInk"), InkNow(), PlateInk);
	AcUiPresentation::SetHighContrastOverride(true);
	TestNotEqual(TEXT("High Contrast leaves luminous plate off"), InkNow(), PlateInk);

	return true;
}

#endif
