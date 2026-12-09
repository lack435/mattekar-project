#include "AcRetailBarberSurface.h"

#include "AcBarberDomain.h"
#include "AcHudPanel.h"
#include "AcOriginalViewUiAppearance.h"
#include "AcRetailUiDomain.h"
#include "Blueprint/WidgetLayoutLibrary.h"
#include "Blueprint/WidgetTree.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/Image.h"
#include "Components/SizeBox.h"
#include "HAL/PlatformTime.h"
#include "Input/Reply.h"
#include "InputCoreTypes.h"
#include "Materials/MaterialInterface.h"

// re/wire/ui-barber.md: these ids bind the live draft to the project's installed retail layout.
static constexpr uint32 BarberLayout = 0x21000068;
static constexpr uint32 BarberRoot = 0x10000599;
static constexpr uint32 PreviewFrame = 0x1000059A;
static constexpr uint32 Preview = 0x1000059B;
static constexpr uint32 FirstFeatureRow = 0x1000059E;
static constexpr uint32 RotateLeft = 0x100005A4;
static constexpr uint32 RotateRight = 0x100005A5;
static constexpr uint32 Apply = 0x100005A6;
static constexpr uint32 Cancel = 0x100005A7;
static constexpr uint32 FeaturePanel = 0x100005A8;
static constexpr uint32 FirstOption = 0x100005C9;
static constexpr uint32 PreviousArrow = 0x1000030A;
static constexpr uint32 NextArrow = 0x1000030B;
static constexpr uint32 ShadeDisk = 0x1000030E;
static constexpr uint32 FirstColor = 0x1000030F;
static constexpr uint32 FirstColorPointer = 0x10000318;
static constexpr uint32 ShadeSlider = 0x10000321;
static constexpr uint32 SliderThumb = 1;
static constexpr int32 ColorCount = 9;
static constexpr uint32 TintableSpot = 0x06004D46;
static constexpr uint32 TintableDisk = 0x06004D45;
static constexpr uint32 IdleSpot = 0x06005DA5;
static constexpr uint32 IdleDisk = 0x06005DA6;
static constexpr uint32 UiStringTable = 0x23000001;
static constexpr uint32 CharacterGenerationStringTable = 0x23000002;
static constexpr float RotationDegreesPerSecond = 120.0f;
static constexpr EAcPreWorldCreationField Features[] = {
	EAcPreWorldCreationField::HairStyle, EAcPreWorldCreationField::Eyes, EAcPreWorldCreationField::Nose,
	EAcPreWorldCreationField::Mouth, EAcPreWorldCreationField::SkinShade
};

static uint32 BarberOptionLabel(uint32 Heritage)
{
	switch (Heritage)
	{
	case 5:
	case 10:
		return 0x0717C7EE;
	case 9:
		return 0x0E29BFD4;
	case 11:
		return 0x0DC202B5;
	default:
		return 0;
	}
}

static void PlaceBarberChild(UWidget& Widget, const FIntRect& Box, double UnitsPerPixel)
{
	UCanvasPanelSlot* Slot = CastChecked<UCanvasPanelSlot>(Widget.Slot);
	Slot->SetPosition(FVector2D(Box.Min) * UnitsPerPixel);
	Slot->SetSize(FVector2D(Box.Size()) * UnitsPerPixel);
}

TSharedRef<SWidget> UAcRetailBarberSurface::RebuildWidget()
{
	if (!WidgetTree->RootWidget)
	{
		SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		Canvas = WidgetTree->ConstructWidget<UCanvasPanel>(UCanvasPanel::StaticClass(), TEXT("RetailBarberCanvas"));
		Canvas->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		WidgetTree->RootWidget = Canvas;
		Art = WidgetTree->ConstructWidget<UImage>(UImage::StaticClass(), TEXT("RetailBarberArt"));
		Art->SetVisibility(ESlateVisibility::HitTestInvisible);
		Canvas->AddChildToCanvas(Art)->SetAutoSize(true);
		Figure = WidgetTree->ConstructWidget<UImage>(UImage::StaticClass(), TEXT("RetailBarberFigure"));
		Figure->SetVisibility(ESlateVisibility::HitTestInvisible);
		Canvas->AddChildToCanvas(Figure);
		for (const TCHAR* Name : {TEXT("RetailBarberFeatures"), TEXT("RetailBarberPreview"), TEXT("RetailBarberButtons")})
		{
			USizeBox* Box = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), FName(Name));
			Box->SetVisibility(ESlateVisibility::Visible);
			Canvas->AddChildToCanvas(Box);
			Blockers.Add(Box);
		}
	}
	return Super::RebuildWidget();
}

void UAcRetailBarberSurface::Sync(UAcBarberDomain& Domain, UAcRetailUiDomain& Host,
	const TSharedRef<const IAcOriginalViewUiAppearance>& Appearance)
{
	Barber = &Domain;
	const bool bRefreshWindow = !Window || WindowAppearance.Pin() != Appearance;
	if (bRefreshWindow)
	{
		WindowAppearance = Appearance;
		Window = Appearance->CreateRetailWindow(BarberLayout, BarberRoot);
		if (!Window)
		{
			Hide();
			return;
		}
		Window->SetVisible(BarberRoot, true);
		const uint32 SkinRow = FirstFeatureRow + UE_ARRAY_COUNT(Features) - 1;
		Window->SetChildGhosted(SkinRow, PreviousArrow, true);
		Window->SetChildGhosted(SkinRow, NextArrow, true);
		TakeWidget();
	}
	RefreshControls(*Appearance);
	Present();
	const bool bWasHosted = Host.IsHosted(*this);
	if (bRefreshWindow || !bWasHosted)
	{
		const FVector2D Size = Window->GetBrush().ImageSize;
		// This is a session window with its own top-left position, not a saved gameplay window.
		Host.HostDialog(*this, FIntPoint(FMath::RoundToInt32(Size.X), FMath::RoundToInt32(Size.Y)), FIntPoint(20, 20));
		HostedOn = &Host;
	}
	if (!bWasHosted)
	{
		for (USizeBox* Box : Blockers)
		{
			UAcHudPanel::RegisterRetailPointerBlocker(Box);
		}
	}
}

void UAcRetailBarberSurface::Hide()
{
	ClearPointer();
	for (USizeBox* Box : Blockers)
	{
		UAcHudPanel::UnregisterRetailPointerBlocker(Box);
	}
	if (UAcRetailUiDomain* Host = HostedOn.Get())
	{
		Host->ReleaseWindow(*this);
	}
	HostedOn.Reset();
	Barber.Reset();
	Feature = EAcPreWorldCreationField::HairStyle;
	Rotating = 0;
}

void UAcRetailBarberSurface::NativeDestruct()
{
	ClearPointer();
	for (USizeBox* Box : Blockers)
	{
		UAcHudPanel::UnregisterRetailPointerBlocker(Box);
	}
	Super::NativeDestruct();
}

void UAcRetailBarberSurface::RefreshControls(const IAcOriginalViewUiAppearance& Appearance)
{
	const UAcBarberDomain& Domain = *Barber.Get();
	const bool bShow = Domain.IsReady();
	const AcPreWorldCreationProposal Look = Domain.GetPresentedLook();
	const bool bTumerok = bShow && Look.heritage_key == 6;
	const bool bOlthoi = bShow && (Look.heritage_key == 12 || Look.heritage_key == 13);
	const bool bCompact = bTumerok || bOlthoi;
	const FIntPoint Body(static_cast<int32>(Look.heritage_key), static_cast<int32>(Look.gender_key));
	if (bShow && Body != SwatchBody)
	{
		Window->SetVisible(FirstFeatureRow + 2, !bCompact);
		Window->SetVisible(FirstFeatureRow + 3, !bCompact);
		Window->MoveElementTo(FirstFeatureRow + 4, FIntPoint(0, bCompact ? 88 : 176));
		Window->SetChildGhosted(FirstFeatureRow + 1, PreviousArrow, bCompact);
		Window->SetChildGhosted(FirstFeatureRow + 1, NextArrow, bCompact);
		if (bCompact)
		{
			Window->SetTableText(FirstFeatureRow, CharacterGenerationStringTable, bTumerok ? 0x0830BE4E : 0x04B1531E);
			Window->SetTableText(FirstFeatureRow + 1, CharacterGenerationStringTable, bTumerok ? 0x0930958E : 0x05B176DE);
			Window->SetTableText(FirstFeatureRow + 4, CharacterGenerationStringTable, bTumerok ? 0x0C373BAE : 0x00B61C9E);
		}
		if (const uint32 OptionLabel = BarberOptionLabel(Look.heritage_key))
		{
			Window->SetTableText(FirstOption, UiStringTable, OptionLabel);
		}
	}
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(Features); ++Index)
	{
		Window->SetHighlighted(FirstFeatureRow + Index, Features[Index] == Feature);
	}
	Window->SetHighlighted(RotateLeft, Rotating == RotateLeft);
	Window->SetHighlighted(RotateRight, Rotating == RotateRight);
	const bool bHair = Feature == EAcPreWorldCreationField::HairStyle;
	const bool bShade = bShow && Feature != EAcPreWorldCreationField::Eyes;
	if (bShade)
	{
		Window->SetSliderPosition(ShadeSlider, bHair ? Look.hair_shade : Look.skin_shade);
	}
	Window->SetVisible(ShadeSlider, bShade);
	RefreshColors(Appearance);
	const uint32 Options = bShow ? Domain.GetOptionMask() : 0u;
	for (int32 Option = 0; Option < static_cast<int32>(AC_BARBER_OPTION_MAX); ++Option)
	{
		const uint32 Element = FirstOption + Option;
		const bool bOffered = (Options & (1u << Option)) != 0u;
		Window->SetVisible(Element, bOffered);
		if (bOffered)
		{
			Window->SetHighlighted(Element, Domain.IsOptionOn(Option));
		}
	}
	const int32 ButtonY = Options ? 298 : 274;
	Window->MoveElementTo(Apply, FIntPoint(352, ButtonY));
	Window->MoveElementTo(Cancel, FIntPoint(232, ButtonY));
}

void UAcRetailBarberSurface::RefreshColors(const IAcOriginalViewUiAppearance& Appearance)
{
	const UAcBarberDomain& Domain = *Barber.Get();
	const AcPreWorldCreationProposal Look = Domain.GetPresentedLook();
	const FIntPoint Body(static_cast<int32>(Look.heritage_key), static_cast<int32>(Look.gender_key));
	if (Domain.IsReady() && Body != SwatchBody)
	{
		SwatchBody = Body;
		HairSwatches.Reset();
		EyeSwatches.Reset();
		SkinSwatch.Reset();
		EnvironmentSetup = 0;
		uint32 Skin = 0;
		if (Appearance.FindBarberArt(Look.heritage_key, Look.gender_key, HairSwatches, EyeSwatches, Skin, EnvironmentSetup))
		{
			SkinSwatch.Add(Skin);
		}
	}
	const bool bHair = Feature == EAcPreWorldCreationField::HairStyle;
	const bool bEyes = Feature == EAcPreWorldCreationField::Eyes;
	const TArray<uint32>& Swatches = bHair ? HairSwatches : bEyes ? EyeSwatches : SkinSwatch;
	const int32 Selected = bHair ? Look.hair_color_index : bEyes ? Look.eye_color_index : 0;
	for (int32 Index = 0; Index < ColorCount; ++Index)
	{
		const bool bTint = Domain.IsReady() && Swatches.IsValidIndex(Index);
		Window->SetVisible(FirstColorPointer + Index, bTint && Selected == Index);
		Window->SetImage(FirstColor + Index, bTint ? TintableSpot : IdleSpot,
			bTint ? EAcRetailImageColor::ReplaceOpaqueBlack : EAcRetailImageColor::Original,
			bTint ? Swatches[Index] : 0u);
	}
	const bool bTintDisk = !bEyes && Domain.IsReady() && Swatches.IsValidIndex(Selected);
	Window->SetImage(ShadeDisk, bTintDisk ? TintableDisk : IdleDisk,
		bTintDisk ? EAcRetailImageColor::Multiply : EAcRetailImageColor::Original,
		bTintDisk ? Swatches[Selected] : 0u);
}

void UAcRetailBarberSurface::Present()
{
	const FSlateBrush& Brush = Window->GetBrush();
	const double Units = 1.0 / FMath::Max(UWidgetLayoutLibrary::GetViewportScale(this), UE_SMALL_NUMBER);
	Art->SetBrush(Brush);
	Art->SetDesiredSizeOverride(Brush.ImageSize * Units);
	FIntRect Box;
	if (Window->FindElementRect(Preview, Box))
	{
		PlaceBarberChild(*Figure, Box, Units);
		if (UAcBarberDomain* Domain = Barber.Get())
		{
			UMaterialInterface* Material = Domain->GetPreviewFigure();
			if (Figure->GetBrush().GetResourceObject() != Material)
			{
				Figure->SetBrushFromMaterial(Material);
			}
			Figure->SetVisibility(Material ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Hidden);
			Domain->SetPreviewPresentedSize(FVector2D(Box.Size()));
		}
	}
	if (Window->FindElementRect(FeaturePanel, Box))
	{
		PlaceBarberChild(*Blockers[0], Box, Units);
	}
	if (Window->FindElementRect(PreviewFrame, Box))
	{
		PlaceBarberChild(*Blockers[1], Box, Units);
	}
	FIntRect First;
	FIntRect Last;
	if (Window->FindElementRect(RotateLeft, First) && Window->FindElementRect(Apply, Last))
	{
		PlaceBarberChild(*Blockers[2], FIntRect(First.Min, Last.Max), Units);
	}
}

void UAcRetailBarberSurface::NativeTick(const FGeometry& Geometry, float DeltaSeconds)
{
	Super::NativeTick(Geometry, DeltaSeconds);
	if (Window && Barber.IsValid())
	{
		Window->UpdatePointer(FPlatformTime::Seconds());
		if (Rotating != 0)
		{
			Barber->RotatePreview((Rotating == RotateLeft ? -1.0f : 1.0f) * RotationDegreesPerSecond * DeltaSeconds);
		}
		Present();
	}
}

FIntPoint UAcRetailBarberSurface::WindowPixel(const FGeometry& Geometry, const FPointerEvent& Event) const
{
	const FVector2D Pixels = Geometry.AbsoluteToLocal(Event.GetScreenSpacePosition()) *
		UWidgetLayoutLibrary::GetViewportScale(this);
	return FIntPoint(FMath::FloorToInt32(Pixels.X), FMath::FloorToInt32(Pixels.Y));
}

FReply UAcRetailBarberSurface::NativeOnMouseButtonDown(const FGeometry& Geometry, const FPointerEvent& Event)
{
	if (Event.GetEffectingButton() != EKeys::LeftMouseButton || !Window || !Barber.IsValid())
	{
		return FReply::Unhandled();
	}
	const FIntPoint Pixel = WindowPixel(Geometry, Event);
	Window->MovePointer(Pixel);
	Window->PressPointer(FPlatformTime::Seconds());
	FIntRect Slider;
	FIntRect Thumb;
	bDraggingShade = Window->FindElementRect(ShadeSlider, Slider) && Slider.Contains(Pixel) &&
		Window->FindElementRect(SliderThumb, Thumb);
	if (bDraggingShade)
	{
		ShadeGrabOffset = Thumb.Contains(Pixel) ? Pixel.Y - (Thumb.Min.Y + Thumb.Height() / 2) : 0;
		if (!Thumb.Contains(Pixel))
		{
			ChangeShade(Pixel);
		}
	}
	return FReply::Handled().CaptureMouse(TakeWidget());
}

FReply UAcRetailBarberSurface::NativeOnMouseButtonUp(const FGeometry& Geometry, const FPointerEvent& Event)
{
	if (Event.GetEffectingButton() != EKeys::LeftMouseButton || !Window || !HasMouseCapture())
	{
		return FReply::Unhandled();
	}
	const FIntPoint Pixel = WindowPixel(Geometry, Event);
	Window->MovePointer(Pixel);
	const uint32 Clicked = Window->ReleasePointer();
	const bool bWasShade = bDraggingShade;
	bDraggingShade = false;
	if (Clicked != 0 && !bWasShade)
	{
		Click(Clicked, Pixel);
	}
	return FReply::Handled().ReleaseMouseCapture();
}

FReply UAcRetailBarberSurface::NativeOnMouseMove(const FGeometry& Geometry, const FPointerEvent& Event)
{
	if (Window)
	{
		const FIntPoint Pixel = WindowPixel(Geometry, Event);
		Window->MovePointer(Pixel);
		if (bDraggingShade)
		{
			ChangeShade(Pixel);
		}
	}
	return Super::NativeOnMouseMove(Geometry, Event);
}

void UAcRetailBarberSurface::NativeOnMouseLeave(const FPointerEvent& Event)
{
	if (!HasMouseCapture())
	{
		ClearPointer();
	}
	Super::NativeOnMouseLeave(Event);
}

void UAcRetailBarberSurface::NativeOnMouseCaptureLost(const FCaptureLostEvent& Event)
{
	ClearPointer();
	Super::NativeOnMouseCaptureLost(Event);
}

void UAcRetailBarberSurface::ClearPointer()
{
	if (Window)
	{
		Window->LeavePointer();
		Window->ReleasePointer();
	}
	bDraggingShade = false;
}

void UAcRetailBarberSurface::ChangeShade(const FIntPoint& Pixel)
{
	FIntRect Slider;
	FIntRect Thumb;
	UAcBarberDomain* Domain = Barber.Get();
	if (Domain && Window->FindElementRect(ShadeSlider, Slider) && Window->FindElementRect(SliderThumb, Thumb))
	{
		const int32 Travel = FMath::Max(1, Slider.Height() - Thumb.Height());
		const int32 Offset = Pixel.Y - ShadeGrabOffset - Slider.Min.Y - Thumb.Height() / 2;
		const float Shade = FMath::Clamp(static_cast<float>(Offset) / Travel, 0.0f, 1.0f);
		Domain->ChooseShade(Feature == EAcPreWorldCreationField::HairStyle ? EAcPreWorldCreationField::HairShade
			: EAcPreWorldCreationField::SkinShade, Shade);
	}
}

void UAcRetailBarberSurface::Click(uint32 ElementId, const FIntPoint& Pixel)
{
	UAcBarberDomain* Domain = Barber.Get();
	if (!Domain)
	{
		return;
	}
	if (ElementId == Cancel)
	{
		Domain->Cancel();
		return;
	}
	if (!Domain->IsReady() || Domain->IsApplying())
	{
		return;
	}
	if (ElementId == Apply)
	{
		Domain->Apply();
	}
	else if (ElementId == RotateLeft || ElementId == RotateRight)
	{
		Rotating = Rotating == ElementId ? 0 : ElementId;
	}
	else if (ElementId >= FirstOption && ElementId < FirstOption + AC_BARBER_OPTION_MAX)
	{
		const int32 Option = static_cast<int32>(ElementId - FirstOption);
		Domain->SetOption(Option, !Domain->IsOptionOn(Option));
	}
	else if (ElementId >= FirstColor && ElementId < FirstColor + ColorCount)
	{
		if (Feature == EAcPreWorldCreationField::HairStyle || Feature == EAcPreWorldCreationField::Eyes)
		{
			Domain->Choose(Feature == EAcPreWorldCreationField::Eyes ? EAcPreWorldCreationField::EyeColor
				: EAcPreWorldCreationField::HairColor, static_cast<int32>(ElementId - FirstColor));
		}
	}
	else
	{
		for (int32 Index = 0; Index < UE_ARRAY_COUNT(Features); ++Index)
		{
			FIntRect Row;
			if (Window->FindElementRect(FirstFeatureRow + Index, Row) && Row.Contains(Pixel))
			{
				Feature = Features[Index];
				if (Feature != EAcPreWorldCreationField::SkinShade &&
					(ElementId == PreviousArrow || ElementId == NextArrow || ElementId == FirstFeatureRow + Index))
				{
					Domain->Step(Feature, ElementId == PreviousArrow ? -1 : 1);
				}
				break;
			}
		}
	}
}
