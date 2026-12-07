#include "AcRetailCreationScreen.h"

#include "AcCharacterPreviewStage.h"
#include "AcCore/AcUiDialog.h"
#include "AcOriginalViewUiAppearance.h"
#include "AcPreWorldArt.h"
#include "AcPreWorldDomain.h"
#include "AcRetailWindowSurface.h"
#include "Blueprint/WidgetTree.h"
#include "Blueprint/WidgetLayoutLibrary.h"
#include "Components/Border.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/Image.h"
#include "Components/Overlay.h"
#include "Components/OverlaySlot.h"
#include "Components/ScaleBox.h"
#include "Components/SizeBox.h"
#include "Engine/GameInstance.h"
#include "Input/Reply.h"
#include "InputCoreTypes.h"
#include "Materials/MaterialInterface.h"

static constexpr uint32 CreationLayout = 0x21000038;
static constexpr uint32 CreationRoot = 0x100003CC;
static constexpr uint32 CreationSelector = 0x100003D0;
static constexpr uint32 CreationBack = 0x100003C6;
static constexpr uint32 CreationNext = 0x100003C7;
static constexpr uint32 CreationFinish = 0x100003C8;
static constexpr uint32 CreationHelp = 0x100003C9;
static constexpr uint32 CreationExit = 0x100003CA;
static constexpr uint32 CreationRandom = 0x100003CB;
static constexpr uint32 CreationName = 0x10000402;

bool UAcRetailCreationScreen::Prepare(UAcPreWorldDomain& InDomain)
{
	Window = IAcOriginalViewUiAppearance::GetRetail()->CreateRetailWindow(CreationLayout, CreationRoot);
	if (!Window)
	{
		return false;
	}
	Domain = &InDomain;
	Art = GetGameInstance() ? GetGameInstance()->GetSubsystem<UAcPreWorldArtSubsystem>() : nullptr;
	SetIsFocusable(true);
	TakeWidget();
	Surface->TakeWidget();
	Surface->Bind(Window);
	const TWeakObjectPtr<UAcRetailCreationScreen> Weak(this);
	Surface->OnButtonClicked = [Weak](uint32 Id)
	{
		if (UAcRetailCreationScreen* Screen = Weak.Get()) { Screen->Activate(Id); }
	};
	Surface->OnEditPressed = [Weak](const FIntPoint& Pixel)
	{
		UAcRetailCreationScreen* Screen = Weak.Get();
		return Screen && Screen->Press(Pixel);
	};
	Surface->OnEditCharacter = [Weak](TCHAR Character)
	{
		UAcRetailCreationScreen* Screen = Weak.Get();
		return Screen && Screen->TypeName(Character);
	};
	Surface->OnEditKey = [Weak](const FKeyEvent& Event)
	{
		UAcRetailCreationScreen* Screen = Weak.Get();
		return Screen && Screen->EditNameKey(Event);
	};
	Surface->OnEditFocusLost = [Weak]()
	{
		if (UAcRetailCreationScreen* Screen = Weak.Get()) { Screen->bEditingName = false; }
	};
	Surface->OnHold = [Weak](const FIntPoint& Pixel)
	{
		UAcRetailCreationScreen* Screen = Weak.Get();
		return Screen && Screen->BeginHold(Pixel);
	};
	Surface->OnHeldMove = [Weak](const FIntPoint& Pixel)
	{
		if (UAcRetailCreationScreen* Screen = Weak.Get()) { Screen->MoveHeld(Pixel); }
	};
	Surface->OnHeldEnded = [Weak](bool)
	{
		if (UAcRetailCreationScreen* Screen = Weak.Get()) { Screen->DraggedAttribute = INDEX_NONE; }
	};
	Surface->OnSlotEditPressed = [Weak](uint32 List, int32 Index, const FIntPoint& Pixel)
	{
		if (UAcRetailCreationScreen* Screen = Weak.Get()) { Screen->ClickRow(List, Index, Pixel); }
		return false;
	};
	Domain->GetModel()->OnPreWorldChanged.AddUniqueDynamic(this, &UAcRetailCreationScreen::HandleModelChanged);
	SetPage(Domain->NativeCreationPage);
	return true;
}

TSharedRef<SWidget> UAcRetailCreationScreen::RebuildWidget()
{
	if (!WidgetTree->RootWidget)
	{
		UBorder* Backdrop = WidgetTree->ConstructWidget<UBorder>();
		Backdrop->SetPadding(FMargin(0));
		Backdrop->SetBrushColor(FLinearColor::Black);
		WidgetTree->RootWidget = Backdrop;
		UScaleBox* Fit = WidgetTree->ConstructWidget<UScaleBox>();
		Fit->SetStretch(EStretch::ScaleToFit);
		Backdrop->SetContent(Fit);
		LayoutBounds = WidgetTree->ConstructWidget<USizeBox>();
		const float Scale = FMath::Max(UWidgetLayoutLibrary::GetViewportScale(this), UE_SMALL_NUMBER);
		LayoutBounds->SetWidthOverride(800.0f / Scale);
		LayoutBounds->SetHeightOverride(600.0f / Scale);
		Fit->SetContent(LayoutBounds);
		Content = WidgetTree->ConstructWidget<UOverlay>();
		LayoutBounds->SetContent(Content);
		Surface = WidgetTree->ConstructWidget<UAcRetailWindowSurface>();
		UOverlaySlot* SurfaceSlot = Content->AddChildToOverlay(Surface);
		SurfaceSlot->SetHorizontalAlignment(HAlign_Fill);
		SurfaceSlot->SetVerticalAlignment(VAlign_Fill);
		FigureCanvas = WidgetTree->ConstructWidget<UCanvasPanel>();
		FigureCanvas->SetVisibility(ESlateVisibility::HitTestInvisible);
		UOverlaySlot* CanvasSlot = Content->AddChildToOverlay(FigureCanvas);
		CanvasSlot->SetHorizontalAlignment(HAlign_Fill);
		CanvasSlot->SetVerticalAlignment(VAlign_Fill);
		Figure = WidgetTree->ConstructWidget<UImage>();
		Figure->SetClipping(EWidgetClipping::ClipToBoundsAlways);
		UCanvasPanelSlot* FigureSlot = FigureCanvas->AddChildToCanvas(Figure);
		FigureSlot->SetAnchors(FAnchors(0.0f));
		FigureSlot->SetAlignment(FVector2D::ZeroVector);
		FigureSlot->SetAutoSize(false);
	}
	return Super::RebuildWidget();
}

bool UAcRetailCreationScreen::CanEdit() const
{
	return Domain && Domain->CanEditCreationNow();
}

FString UAcRetailCreationScreen::Name() const
{
	return Domain->NativeCreationName.IsSet() ? Domain->NativeCreationName.GetValue() :
		FString(UTF8_TO_TCHAR(Domain->GetModel()->GetCreationState().Echo.requested_name));
}

void UAcRetailCreationScreen::PresentCreation()
{
	const uint64 ArtGeneration = Art ? Art->GetGeneration() : 0;
	if (!bPresentationDirty && PresentedArtGeneration == ArtGeneration) { return; }
	bPresentationDirty = false;
	PresentedArtGeneration = ArtGeneration;
	const int32 Page = Domain->NativeCreationPage;
	Window->SetState(CreationSelector, 0x10000025u + Page);
	for (int32 Index = 0; Index < 6; ++Index)
	{
		// The master embeds every page. Its selector switches the inherited state;
		// the host also applies page visibility to each inherited page instance.
		Window->SetVisible(0x100003D1u + Index, Index == Page);
		const uint32 Heritage = Domain->GetPresentedCreation().heritage_key;
		const bool bOlthoi = Heritage == 12 || Heritage == 13;
		Window->SetVisible(0x100003EFu + Index, !bOlthoi || Index == 0 || Index == 3 || Index == 5);
		Window->SetState(0x100003EFu + Index, Index == Page ? 6u : 1u);
		Window->SetGhosted(0x100003EFu + Index, !CanEdit());
	}
	Window->SetVisible(CreationNext, Page != 5);
	Window->SetVisible(CreationFinish, Page == 5);
	Window->SetGhosted(CreationNext, !CanEdit());
	Window->SetGhosted(CreationFinish, !CanEdit());
	Window->SetGhosted(CreationRandom, !CanEdit());
	Window->SetGhosted(CreationExit, !CanEdit());
	Window->SetGhosted(CreationBack, !CanEdit());
	// Help stays enabled with its tooltip and opens nothing, as stock on an install without its help browser.
	Window->SetGhosted(CreationHelp, !CanEdit());
	if (Domain->GetModel()->HasCreationState())
	{
		switch (Page)
		{
		case 0: PresentHeritage(); break;
		case 1: PresentProfession(); break;
		case 2: PresentSkills(); break;
		case 3: PresentAppearance(); break;
		case 4: PresentTown(); break;
		case 5: PresentSummary(); break;
		}
	}
	UpdateFigure();
	Surface->Present();
	if (DialogSurface) { DialogSurface->Present(); }
	const FString Notice = Domain->GetModel()->GetOperationStatus() == EAcPreWorldOperationStatus::Rejected
		? Domain->GetModel()->GetStatusMessage() : FString();
	if (!DialogSurface && !Notice.IsEmpty() && Notice != LastNotice)
	{
		LastNotice = Notice;
		ShowQuestion(EQuestion::Message, Notice);
	}
	else if (Notice.IsEmpty()) { LastNotice.Reset(); }
}

void UAcRetailCreationScreen::SetPage(int32 Page)
{
	bPresentationDirty = true;
	Surface->EndKeyboardEdit();
	bEditingName = false;
	SetKeyboardFocus();
	Domain->NativeCreationPage = FMath::Clamp(Page, 0, 5);
	Domain->SetPreviewFraming(Domain->NativeCreationPage == 3 && !bClothes
		? EAcCharacterPreviewFraming::Face : EAcCharacterPreviewFraming::Fill,
		Domain->GetPresentedCreation().heritage_key);
	PresentCreation();
}

FReply UAcRetailCreationScreen::NativeOnPreviewKeyDown(const FGeometry& Geometry, const FKeyEvent& Event)
{
	if (!DialogSurface && (Event.GetKey() != EKeys::G || !bEditingName) &&
		Domain->HandleNativeRosterViewKey(Event))
	{
		return FReply::Handled();
	}
	if (DialogSurface && Event.GetKey() == EKeys::Escape)
	{
		CloseQuestion();
		return FReply::Handled();
	}
	return Super::NativeOnPreviewKeyDown(Geometry, Event);
}

bool UAcRetailCreationScreen::Press(const FIntPoint& Pixel)
{
	LastPress = Pixel;
	FIntRect Rect;
	if (!DialogSurface && CanEdit() && Domain->NativeCreationPage == 5 &&
		Window->FindElementRect(CreationName, Rect) && Rect.Contains(Pixel))
	{
		bEditingName = true;
		Surface->BeginKeyboardEdit();
		bPresentationDirty = true;
		PresentSummary();
		Surface->Present();
		return true;
	}
	Surface->EndKeyboardEdit();
	bEditingName = false;
	SetKeyboardFocus();
	return false;
}

bool UAcRetailCreationScreen::TypeName(TCHAR Character)
{
	if (!bEditingName || !CanEdit()) { return false; }
	if (Character >= TEXT(' '))
	{
		bPresentationDirty = true;
		FString Text = bSelectNameAll ? FString() : Name();
		Text.AppendChar(Character);
		if (FTCHARToUTF8(*Text).Length() <= 32) { Domain->NativeCreationName = Text; }
		bSelectNameAll = false;
		PresentCreation();
	}
	return true;
}

bool UAcRetailCreationScreen::EditNameKey(const FKeyEvent& Event)
{
	if (!bEditingName) { return false; }
	if (Event.GetKey() == EKeys::A && Event.IsControlDown())
	{
		bSelectNameAll = true;
		return true;
	}
	if (Event.GetKey() == EKeys::BackSpace && CanEdit())
	{
		bPresentationDirty = true;
		Domain->NativeCreationName = bSelectNameAll ? FString() : Name().LeftChop(1);
		bSelectNameAll = false;
		PresentCreation();
		return true;
	}
	if (Event.GetKey() == EKeys::Enter) { Finish(); return true; }
	if (Event.GetKey() == EKeys::Escape)
	{
		Surface->EndKeyboardEdit();
		bEditingName = false;
		bPresentationDirty = true;
		SetKeyboardFocus();
		PresentCreation();
		return true;
	}
	return false;
}

void UAcRetailCreationScreen::SetPreviewFigure(UMaterialInterface* Material)
{
	Figure->SetBrushResourceObject(Material);
}

void UAcRetailCreationScreen::UpdateFigure()
{
	FIntRect Rect;
	const int32 Page = Domain->NativeCreationPage;
	const uint32 Id = Page == 3 ? 0x100003BBu : 0x10000406u;
	const bool bShown = (Page == 3 || Page == 5) && Window->FindElementRect(Id, Rect);
	Figure->SetVisibility(bShown ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
	if (bShown)
	{
		// RetailWindowSurface presents its DAT pixels as pixels even when the viewport's
		// UI scale differs. This sibling canvas uses layout units, so convert the same way.
		const float Scale = UWidgetLayoutLibrary::GetViewportScale(this);
		const float PixelToLayout = Scale > 0.0f ? 1.0f / Scale : 1.0f;
		UCanvasPanelSlot* FigureSlot = CastChecked<UCanvasPanelSlot>(Figure->Slot);
		FigureSlot->SetPosition(FVector2D(Rect.Min) * PixelToLayout);
		FigureSlot->SetSize(FVector2D(Rect.Size()) * PixelToLayout);
		if (Domain->PreviewStage)
		{
			Domain->PreviewStage->SetPresentedSize(Rect.Width(), Rect.Height());
		}
	}
}

void UAcRetailCreationScreen::NativeTick(const FGeometry& Geometry, float DeltaSeconds)
{
	Super::NativeTick(Geometry, DeltaSeconds);
	const float Scale = FMath::Max(UWidgetLayoutLibrary::GetViewportScale(this), UE_SMALL_NUMBER);
	if (LayoutBounds && !FMath::IsNearlyEqual(Scale, PresentedViewportScale))
	{
		// The raster and its pointer surface share the complete 800 x 600 master,
		// independently of which page or dialog contributes a desired size.
		PresentedViewportScale = Scale;
		LayoutBounds->SetWidthOverride(800.0f / Scale);
		LayoutBounds->SetHeightOverride(600.0f / Scale);
		bPresentationDirty = true;
		PresentCreation();
	}
	if (Domain && RotationDirection)
	{
		Domain->RotatePreview(RotationDirection * 120.0f * DeltaSeconds);
	}
}

void UAcRetailCreationScreen::HandleModelChanged()
{
	bPresentationDirty = true;
	if (Domain && Domain->GetModel()->GetMode() == EAcPreWorldPresentationMode::Creating)
	{
		PresentCreation();
	}
}

void UAcRetailCreationScreen::NativeDestruct()
{
	if (Domain && Domain->GetModel())
	{
		Domain->GetModel()->OnPreWorldChanged.RemoveDynamic(this, &UAcRetailCreationScreen::HandleModelChanged);
	}
	Super::NativeDestruct();
}
