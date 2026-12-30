#include "Kit/AcUiQuietRow.h"

#include "AcTextStyle.h"
#include "Kit/AcUiPadLight.h"

#include "Brushes/SlateRoundedBoxBrush.h"
#include "Rendering/DrawElements.h"
#include "Styling/AppStyle.h"

void FAcUiQuietRow::Paint(FSlateWindowElementList& OutDrawElements, int32 LayerId, const FGeometry& Geometry,
	const FState& State, double Seconds, float Opacity) const
{
	// The first paint shows the state it is in; later ones ease to it.
	const float Step = LightSeconds > 0.0 ? static_cast<float>(FMath::Clamp(Seconds - LightSeconds, 0.0, 0.25)) : 1.0f;
	LightSeconds = Seconds;
	HoverLight = FMath::FInterpConstantTo(HoverLight, State.bHovered ? 1.0f : 0.0f, Step, 8.0f);
	ChosenLight = FMath::FInterpConstantTo(ChosenLight, State.bChosen ? 1.0f : 0.0f, Step, 6.0f);
	const float WashNow = State.bPadHere ? 0.44f : !State.bChosen ? 0.0f : !State.bPadElsewhere ? 0.30f : 0.12f;
	WashLight = FMath::FInterpConstantTo(WashLight, WashNow, Step, 2.4f);
	const FVector2f Size(Geometry.GetLocalSize());
	const float Pressed = State.bPressed ? 0.06f : 0.0f;
	const float Wash = (WashLight + 0.12f * HoverLight + Pressed) * Opacity;
	using EPaletteRole = AcTextStyle::EAcPaletteRole;
	if (Wash > 0.001f)
	{
		TArray<FSlateGradientStop> Stops;
		Stops.Emplace(FVector2f::ZeroVector, AcTextStyle::Color(EPaletteRole::Accent, Wash));
		Stops.Emplace(FVector2f(Size.X, 0.0f), AcTextStyle::Color(EPaletteRole::Accent, Wash * 0.25f));
		FSlateDrawElement::MakeGradient(OutDrawElements, LayerId, Geometry.ToPaintGeometry(), MoveTemp(Stops),
			Orient_Vertical, ESlateDrawEffect::None, FVector4f(3.0f, 3.0f, 3.0f, 3.0f));
	}
	if (ChosenLight > 0.001f)
	{
		static constexpr float EdgeWidth = 3.0f;
		const float Height = Size.Y * FMath::InterpEaseOut(0.3f, 1.0f, ChosenLight, 2.0f);
		FSlateDrawElement::MakeBox(OutDrawElements, LayerId + 1, Geometry.ToPaintGeometry(FVector2f(EdgeWidth, Height),
			FSlateLayoutTransform(FVector2f(0.0f, (Size.Y - Height) * 0.5f))), FAppStyle::GetBrush(TEXT("WhiteBrush")),
			ESlateDrawEffect::None, AcTextStyle::Color(EPaletteRole::Accent, ChosenLight * Opacity));
	}
	if (State.bFocusEdge)
	{
		static const FSlateRoundedBoxBrush Edge(FLinearColor::Transparent, 3.0f, FLinearColor::White, 1.5f);
		FSlateBrush Ring = Edge;
		Ring.OutlineSettings.Color = AcTextStyle::Color(EPaletteRole::Text, 0.9f * Opacity);
		FSlateDrawElement::MakeBox(OutDrawElements, LayerId + 1, Geometry.ToPaintGeometry(), &Ring,
			ESlateDrawEffect::None, FLinearColor::Transparent);
	}
}
