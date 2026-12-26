#include "AcBarberWidget.h"

#include "AcAppearanceEditor.h"
#include "AcAppearanceEditorRows.h"
#include "AcBarberDomain.h"
#include "AcPreWorldPresentationPolicy.h"
#include "AcShellGamepad.h"
#include "AcTextStyle.h"
#include "AcUiPanelRegistry.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiCheckBox.h"
#include "Kit/AcUiKitMetrics.h"
#include "Kit/AcUiKitStyle.h"
#include "Kit/AcUiStateBlock.h"
#include "Kit/AcUiTextWrap.h"
#include "Kit/AcUiWindowFrame.h"

#include "Blueprint/WidgetLayoutLibrary.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/Image.h"
#include "Components/ScrollBox.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Engine/GameViewportClient.h"
#include "Framework/Application/SlateApplication.h"
#include "Materials/MaterialInterface.h"
#include "Engine/World.h"

#define LOCTEXT_NAMESPACE "MattekarBarber"

static const FName GAcBarberWidgetPanelId(TEXT("Barber"));
/** The face's column width, and its least height, in layout units (the creator's preview is 420 on the shell). */
static constexpr float GAcBarberPreviewEdge = 280.0f;
/** The registry's sizes when its row is missing (never in practice). */
static const FVector2D GAcBarberFallbackSize(780.0, 560.0);
static const FVector2D GAcBarberFallbackMinimum(620.0, 440.0);
/** Heritage keys whose body option retail labels (re/offsets/barber.md "Body options"). */
static constexpr uint32 GAcHeritageUmbraen = 5u;
static constexpr uint32 GAcHeritageEmpyrean = 9u;
static constexpr uint32 GAcHeritagePenumbraen = 10u;
static constexpr uint32 GAcHeritageUndead = 11u;

UAcBarberWidget::UAcBarberWidget(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	HudPanelId = GAcBarberWidgetPanelId;
}

FText UAcBarberWidget::GetBodyOptionLabel(uint32 HeritageKey, int32 Option)
{
	// Retail's one check box, checked, takes the effect away (live, re/offsets/barber.md "Body options"): the Undead's
	// setup for its no-flame variant, the Umbraen's and Penumbraen's for the no-crown one (ACE SetupConst
	// *NoCrown), and the Empyrean's motion for the bound, grounded one.
	if (Option == 0 && HeritageKey == GAcHeritageEmpyrean)
	{
		return LOCTEXT("OptionNoLevitation", "No Levitation");
	}
	if (Option == 0 && HeritageKey == GAcHeritageUndead)
	{
		return LOCTEXT("OptionNoFlame", "No Flame");
	}
	if (Option == 0 && (HeritageKey == GAcHeritageUmbraen || HeritageKey == GAcHeritagePenumbraen))
	{
		return LOCTEXT("OptionNoShadowCrown", "No Shadow Crown");
	}
	return FText::Format(LOCTEXT("OptionNumbered", "Body Option {0}"), FText::AsNumber(Option + 1));
}

FVector2D UAcBarberWidget::ComputeFirstOpenSize(const FVector2D& ViewportUnits)
{
	const FAcUiPanelDescriptor* Descriptor = AcUiPanels::FindDescriptor(GAcBarberWidgetPanelId);
	const FVector2D Size = Descriptor && Descriptor->DefaultSize.X > 0.0 ? Descriptor->DefaultSize : GAcBarberFallbackSize;
	const FVector2D Minimum = Descriptor && Descriptor->MinSize.X > 0.0 ? Descriptor->MinSize : GAcBarberFallbackMinimum;
	// Never past the viewport (the frame always fits), never under the resize minimum while it fits.
	return FVector2D(
		FMath::Min(Size.X, FMath::Max(Minimum.X, ViewportUnits.X)),
		FMath::Min(Size.Y, FMath::Max(Minimum.Y, ViewportUnits.Y)));
}

UAcUiCheckBox* UAcBarberWidget::GetOptionCheckBox(int32 Option) const
{
	return OptionChecks.IsValidIndex(Option) ? OptionChecks[Option].Get() : nullptr;
}

TSharedRef<SWidget> UAcBarberWidget::RebuildWidget()
{
	if (!WidgetTree->RootWidget)
	{
		UWidgetTree& Tree = *WidgetTree;
		UCanvasPanel* Canvas = Tree.ConstructWidget<UCanvasPanel>(UCanvasPanel::StaticClass(), TEXT("BarberCanvas"));
		Canvas->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		Tree.RootWidget = Canvas;
		const FAcUiPanelDescriptor* Descriptor = AcUiPanels::FindDescriptor(GAcBarberWidgetPanelId);
		const FVector2D DefaultSize = Descriptor && Descriptor->DefaultSize.X > 0.0
			? Descriptor->DefaultSize : GAcBarberFallbackSize;
		const FVector2D MinSize = Descriptor && Descriptor->MinSize.X > 0.0 ? Descriptor->MinSize : GAcBarberFallbackMinimum;
		Frame = Tree.ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("BarberFrame"));
		Frame->SetWidthOverride(static_cast<float>(DefaultSize.X));
		Frame->SetHeightOverride(static_cast<float>(DefaultSize.Y));
		if (UCanvasPanelSlot* FrameSlot = Canvas->AddChildToCanvas(Frame))
		{
			// Centred on screen (the user's call: the focal point of the interaction) until the player moves it.
			FrameSlot->SetAnchors(FAnchors(0.5f, 0.5f));
			FrameSlot->SetAlignment(FVector2D(0.5, 0.5));
			FrameSlot->SetAutoSize(true);
		}
		SetHudLayoutRoot(Frame);
		SetHudResizableRoot(Frame, MinSize);
		WindowChrome = Tree.ConstructWidget<UAcUiWindowFrame>(UAcUiWindowFrame::StaticClass(), TEXT("BarberWindowFrame"));
		WindowChrome->SetTitle(LOCTEXT("WindowTitle", "Barber"));
		Frame->AddChild(WindowChrome);

		UVerticalBox* Root = Tree.ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("BarberRoot"));
		WindowChrome->AddChild(Root);
		StateBlock = Tree.ConstructWidget<UAcUiStateBlock>(UAcUiStateBlock::StaticClass(), TEXT("BarberState"));
		StateBlock->SetState(EAcUiStateKind::Loading, LOCTEXT("LoadingTitle", "Waiting for the barber..."),
			FText::GetEmpty());
		StateBlock->SetVisibility(ESlateVisibility::Collapsed);
		if (UVerticalBoxSlot* StateSlot = Root->AddChildToVerticalBox(StateBlock))
		{
			StateSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
		}

		// The face and hair rows (the creator's, in its order) beside the face in 3D and the body options.
		Body = Tree.ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), TEXT("BarberBody"));
		if (UVerticalBoxSlot* BodySlot = Root->AddChildToVerticalBox(Body))
		{
			BodySlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
		}
		RowsScroll = Tree.ConstructWidget<UScrollBox>(UScrollBox::StaticClass(), TEXT("BarberRowsScroll"));
		if (UHorizontalBoxSlot* ScrollSlot = Body->AddChildToHorizontalBox(RowsScroll))
		{
			ScrollSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
			ScrollSlot->SetPadding(FMargin(0.0f, 0.0f, 12.0f, 0.0f));
		}
		Rows = Tree.ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("BarberRows"));
		RowsScroll->AddChild(Rows);

		// Constrain the preview column to the preview edge so a scaled preview hint wraps rather than widening the
		// column and squeezing the appearance steppers on the left.
		USizeBox* PreviewColumnBox = Tree.ConstructWidget<USizeBox>(USizeBox::StaticClass(),
			TEXT("BarberPreviewColumnWidth"));
		PreviewColumnBox->SetWidthOverride(GAcBarberPreviewEdge);
		if (UHorizontalBoxSlot* ColumnSlot = Body->AddChildToHorizontalBox(PreviewColumnBox))
		{
			ColumnSlot->SetSize(FSlateChildSize(ESlateSizeRule::Automatic));
			ColumnSlot->SetVerticalAlignment(VAlign_Fill);
		}
		UVerticalBox* PreviewColumn = Tree.ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(),
			TEXT("BarberPreviewColumn"));
		PreviewColumnBox->SetContent(PreviewColumn);
		// The face's column is as tall as the window's body (the user's call): the face keeps the square at its top
		// and the rest shows the body under it (UAcCharacterPreviewStage::SetPresentedSize), more as the window grows.
		PreviewFrame = Tree.ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("BarberPreviewFrame"));
		PreviewFrame->SetWidthOverride(GAcBarberPreviewEdge);
		PreviewFrame->SetMinDesiredHeight(GAcBarberPreviewEdge);
		// The creator's preview look: the face set straight onto the window, with no plate or box (#2911). The
		// mount paints nothing; it takes the pointer over the face's whole column for the turn, pan and zoom.
		UBorder* PreviewMount = Tree.ConstructWidget<UBorder>(UBorder::StaticClass(), TEXT("BarberPreviewMount"));
		PreviewMount->SetBrushColor(FLinearColor::Transparent);
		PreviewMount->SetPadding(FMargin(0.0f));
		PreviewMount->SetVisibility(ESlateVisibility::Visible);
		PreviewImage = Tree.ConstructWidget<UImage>(UImage::StaticClass(), TEXT("BarberPreview"));
		PreviewImage->SetVisibility(ESlateVisibility::HitTestInvisible);
		PreviewImage->SetRenderOpacity(0.0f);
		PreviewMount->SetContent(PreviewImage);
		PreviewFrame->SetContent(PreviewMount);
		if (UVerticalBoxSlot* PreviewSlot = PreviewColumn->AddChildToVerticalBox(PreviewFrame))
		{
			PreviewSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
		}
		// How to handle the face, under it rather than as a tooltip over it (the user's call: a tooltip covered the
		// model while it turned and moved).
		UTextBlock* PreviewHint = AcTextStyle::MakeText(WidgetTree, TEXT("BarberPreviewHint"),
			FText::GetEmpty(), AcTextStyle::EAcTextRole::Caption,
			AcTextStyle::EAcTextSurface::Hud);
		const auto ApplyHint = [PreviewHint]()
		{
			PreviewHint->SetText(AcShellGamepad::ForDevice(LOCTEXT("PreviewHint", "Drag to turn. Right-drag to move. Scroll to zoom."),
				LOCTEXT("PreviewHintPad", "Hold A to turn, X to move. Right stick to zoom.")));
		};
		ApplyHint();
		AcShellGamepad::FollowDevice(*PreviewHint, ApplyHint);
		PreviewHint->SetJustification(ETextJustify::Center);
		PreviewHint->SetAutoWrapText(true);
		AcUiTextWrap::SetKnownWrapWidth(*PreviewHint, GAcBarberPreviewEdge);
		AcTextStyle::RegisterTextColor(PreviewHint, AcTextStyle::EAcPaletteRole::TextMuted);
		PreviewHint->SetVisibility(ESlateVisibility::HitTestInvisible);
		if (UVerticalBoxSlot* HintSlot = PreviewColumn->AddChildToVerticalBox(PreviewHint))
		{
			HintSlot->SetPadding(FMargin(0.0f, 4.0f, 0.0f, 0.0f));
		}

		// Retail's body-option check boxes, each shown only where this character's heritage has it.
		Options = Tree.ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("BarberOptions"));
		if (UVerticalBoxSlot* OptionsSlot = PreviewColumn->AddChildToVerticalBox(Options))
		{
			OptionsSlot->SetPadding(FMargin(0.0f, 10.0f, 0.0f, 0.0f));
		}
		for (int32 Option = 0; Option < static_cast<int32>(AC_BARBER_OPTION_MAX); ++Option)
		{
			UAcUiCheckBox* Check = Tree.ConstructWidget<UAcUiCheckBox>(UAcUiCheckBox::StaticClass(),
				FName(FString::Printf(TEXT("BarberOption%d"), Option)));
			FAcUiPayload Payload;
			Payload.Key = TEXT("BarberOption");
			Payload.Aux = Option;
			Check->SetPayload(Payload);
			Check->SetLabel(GetBodyOptionLabel(0u, Option));
			Check->SetVisibility(ESlateVisibility::Collapsed);
			Check->OnPayloadCheckChanged().AddUObject(this, &UAcBarberWidget::HandleOptionChanged);
			if (UVerticalBoxSlot* CheckSlot = Options->AddChildToVerticalBox(Check))
			{
				CheckSlot->SetPadding(FMargin(0.0f, 2.0f));
			}
			OptionChecks.Add(Check);
		}

		// The footer: Cancel and Apply.
		UHorizontalBox* Actions = Tree.ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(),
			TEXT("BarberFooterActions"));
		CancelButton = Tree.ConstructWidget<UAcUiButton>(UAcUiButton::StaticClass(), TEXT("BarberCancel"));
		CancelButton->SetRole(EAcUiButtonRole::Secondary);
		CancelButton->SetLabel(LOCTEXT("Cancel", "Cancel"));
		CancelButton->OnPayloadClicked().AddUObject(this, &UAcBarberWidget::HandleCancelClicked);
		if (UHorizontalBoxSlot* CancelSlot = Actions->AddChildToHorizontalBox(CancelButton))
		{
			CancelSlot->SetVerticalAlignment(VAlign_Center);
		}
		ApplyButton = Tree.ConstructWidget<UAcUiButton>(UAcUiButton::StaticClass(), TEXT("BarberApply"));
		ApplyButton->SetRole(EAcUiButtonRole::Primary);
		ApplyButton->SetLabel(LOCTEXT("Apply", "Apply"));
		ApplyButton->OnPayloadClicked().AddUObject(this, &UAcBarberWidget::HandleApplyClicked);
		if (UHorizontalBoxSlot* ApplySlot = Actions->AddChildToHorizontalBox(ApplyButton))
		{
			ApplySlot->SetVerticalAlignment(VAlign_Center);
		}
		ApplyFooterSpacing();
		WindowChrome->SetFooterActions(Actions);

		// The creator's appearance editor, in this window's tree: its rows are this window's widgets.
		Editor = NewObject<UAcAppearanceEditor>(this, TEXT("BarberAppearanceEditor"));
		Editor->Initialize(Tree, *Rows, true);
		Editor->OnStepRequested().BindUObject(this, &UAcBarberWidget::HandleStep);
		Editor->OnChooseRequested().BindUObject(this, &UAcBarberWidget::HandleChoose);
		Editor->OnShadeRequested().BindUObject(this, &UAcBarberWidget::HandleShade);
		bShownReady = false;
		ShownRowCount = 0;
		ShownOptionMask = 0u;
	}
	TSharedRef<SWidget> Built = Super::RebuildWidget();
	ApplyScrollBarTheme();
	return Built;
}

void UAcBarberWidget::NativeConstruct()
{
	// A first open fits the viewport; a saved size applies over it (verbatim), as the Map's does.
	if (Frame)
	{
		UWorld* World = GetWorld();
		if (UGameViewportClient* Client = World ? World->GetGameViewport() : nullptr)
		{
			FVector2D Pixels{FVector2D::ZeroVector};
			Client->GetViewportSize(Pixels);
			const float Scale = UWidgetLayoutLibrary::GetViewportScale(Client);
			if (Pixels.X > 1.0 && Pixels.Y > 1.0 && Scale > 0.0f)
			{
				const FVector2D Size = ComputeFirstOpenSize(Pixels / Scale);
				Frame->SetWidthOverride(static_cast<float>(Size.X));
				Frame->SetHeightOverride(static_cast<float>(Size.Y));
			}
		}
	}
	Super::NativeConstruct();
	ApplyScrollBarTheme();
	ApplyFooterSpacing();
	if (RowsScroll)
	{
		// The rows fit at Text Scale 1.0 and overflow at 1.5: the bar's room is kept either way.
		KeepScrollBarRoom(*RowsScroll);
	}
	if (!PresentationRefreshHandle.IsValid())
	{
		PresentationRefreshHandle = AcTextStyle::OnPresentationRefresh().AddWeakLambda(this, [this]()
		{
			ApplyFooterSpacing();
			if (Editor)
			{
				Editor->RefreshChoiceRowSizing();
			}
			if (ApplyScrollBarTheme() && RowsScroll)
			{
				KeepScrollBarRoom(*RowsScroll);
			}
			RequestLayoutSettle();
		});
	}
	Refresh();
}

void UAcBarberWidget::NativeDestruct()
{
	AcTextStyle::OnPresentationRefresh().Remove(PresentationRefreshHandle);
	PresentationRefreshHandle.Reset();
	EndPreviewGesture();
	Super::NativeDestruct();
}

void UAcBarberWidget::ApplyFooterSpacing()
{
	const float BottomPad = AcUiKitStyle::FooterBottomExtra();
	if (CancelButton)
	{
		if (UHorizontalBoxSlot* CancelSlot = Cast<UHorizontalBoxSlot>(CancelButton->Slot))
		{
			CancelSlot->SetPadding(FMargin(0.0f, 0.0f, AcUiKitStyle::ButtonGap(), BottomPad));
		}
	}
	if (ApplyButton)
	{
		if (UHorizontalBoxSlot* ApplySlot = Cast<UHorizontalBoxSlot>(ApplyButton->Slot))
		{
			ApplySlot->SetPadding(FMargin(0.0f, 0.0f, 0.0f, BottomPad));
		}
	}
}

bool UAcBarberWidget::ApplyScrollBarTheme()
{
	if (!RowsScroll)
	{
		return false;
	}
	if (AcUiKitStyle::ApplyScrollBarSkin(*RowsScroll, EAcUiScrollLook::Standard))
	{
		const bool bChanged = !bScrollBarSkinned;
		bScrollBarSkinned = true;
		return bChanged;
	}
	if (!bScrollBarSkinned)
	{
		return false;
	}
	bScrollBarSkinned = false;
	const UScrollBox* Defaults = GetDefault<UScrollBox>();
	RowsScroll->SetWidgetBarStyle(Defaults->GetWidgetBarStyle());
	RowsScroll->SetScrollbarThickness(Defaults->GetScrollbarThickness());
	return true;
}

void UAcBarberWidget::Refresh()
{
	if (!Domain || !Domain->IsWindowShown())
	{
		EndPreviewGesture();
		SetVisibility(ESlateVisibility::Collapsed);
		return;
	}
	const bool bWasHidden = !IsVisible();
	// The widget owns a viewport-sized canvas: it stays out of the hit-test path outside the painted frame.
	SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	if (!Editor || !StateBlock || !Body)
	{
		return;
	}
	const bool bReady = Domain->IsReady();
	StateBlock->SetVisibility(bReady ? ESlateVisibility::Collapsed : ESlateVisibility::SelfHitTestInvisible);
	Body->SetVisibility(bReady ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
	if (bReady)
	{
		Editor->ShowAppearance(Domain->GetCatalog(), Domain->GetPresentedLook(), Domain->GetAppearance(),
			AcAppearanceEditorRows::FaceAndHairFields,
			[this](EAcPreWorldCreationField Field, int32 Direction) { return Domain->CanStep(Field, Direction); });
	}
	ApplyOptions(bReady);
	ApplyFooter(bReady);
	SetPreviewFigure(Domain->GetPreviewFigure());
	// #2475: a new opening, the look arriving or another set of rows lays the window out on its next paint.
	const int32 RowCount = Editor->GetLaidOutCount();
	if (bWasHidden || bReady != bShownReady || RowCount != ShownRowCount || Domain->GetOptionMask() != ShownOptionMask)
	{
		RequestLayoutSettle();
	}
	bShownReady = bReady;
	ShownRowCount = RowCount;
	ShownOptionMask = Domain->GetOptionMask();
}

void UAcBarberWidget::ApplyOptions(bool bReady)
{
	bool bAnyOffered = false;
	for (int32 Option = 0; Option < OptionChecks.Num(); ++Option)
	{
		UAcUiCheckBox* Check = OptionChecks[Option];
		if (!Check)
		{
			continue;
		}
		const bool bOffered = bReady && (Domain->GetOptionMask() & (1u << Option)) != 0u;
		bAnyOffered |= bOffered;
		Check->SetVisibility(bOffered ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
		if (bOffered)
		{
			Check->SetLabel(GetBodyOptionLabel(Domain->GetHeritageKey(), Option));
			Check->SetIsChecked(Domain->IsOptionOn(Option));
			Check->SetIsEnabled(!Domain->IsApplying());
		}
	}
	if (Options)
	{
		Options->SetVisibility(bAnyOffered ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
	}
}

void UAcBarberWidget::ApplyFooter(bool bReady)
{
	if (ApplyButton)
	{
		const bool bApplying = Domain->IsApplying();
		ApplyButton->SetIsEnabled(bReady && !bApplying);
		ApplyButton->SetTooltip(!bReady ? LOCTEXT("ApplyWaiting", "Your current look is still loading.")
			: bApplying ? LOCTEXT("ApplyApplying", "Your new look is being applied.") : FText::GetEmpty(), true);
	}
	if (WindowChrome)
	{
		WindowChrome->SetStatus(Domain->GetStatus(), Domain->GetStatusTone());
	}
}

void UAcBarberWidget::SetPreviewFigure(UMaterialInterface* Figure)
{
	if (!PreviewImage)
	{
		return;
	}
	PreviewImage->SetBrushResourceObject(Figure);
	// Nothing until the face stands (no white square).
	PreviewImage->SetRenderOpacity(Figure ? 1.0f : 0.0f);
}

void UAcBarberWidget::NativeTick(const FGeometry& MyGeometry, float InDeltaTime)
{
	Super::NativeTick(MyGeometry, InDeltaTime);
	// The capture's target follows the pixels the face is shown at (it is not layout: nothing here moves).
	if (Domain && PreviewImage && IsEffectivelyShown())
	{
		const FVector2D Pixels = PreviewImage->GetCachedGeometry().GetAbsoluteSize();
		if (Pixels.X > 1.0 && Pixels.Y > 1.0)
		{
			Domain->SetPreviewPresentedSize(Pixels);
		}
	}
}

void UAcBarberWidget::EndPreviewGesture()
{
	// A gesture cut short (the window closing under it) lets go of the pointer: its button's release never comes here.
	if ((bPreviewDragging || bPreviewPanning) && HasMouseCapture() && FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().ReleaseAllPointerCapture();
	}
	bPreviewDragging = false;
	bPreviewPanning = false;
}

bool UAcBarberWidget::IsOverPreview(const FVector2D& ScreenPosition) const
{
	return Domain && PreviewFrame && Body && Body->IsVisible() && IsEffectivelyShown() &&
		PreviewFrame->GetCachedGeometry().IsUnderLocation(ScreenPosition);
}

bool UAcBarberWidget::DragPreview(float LocalDeltaX)
{
	if (!Domain || !PreviewFrame)
	{
		return false;
	}
	float Width = static_cast<float>(PreviewFrame->GetCachedGeometry().GetLocalSize().X);
	if (Width <= 1.0f)
	{
		Width = PreviewFrame->GetWidthOverride();
	}
	// A drag across the face's width is a full turn, as the creator's preview turns.
	Domain->RotatePreview(-LocalDeltaX * AcPreWorldPreviewDegreesPerUnit(Width));
	return true;
}

bool UAcBarberWidget::PanPreview(const FVector2D& LocalDelta)
{
	if (!Domain || !PreviewFrame)
	{
		return false;
	}
	float Width = static_cast<float>(PreviewFrame->GetCachedGeometry().GetLocalSize().X);
	if (Width <= 1.0f)
	{
		Width = PreviewFrame->GetWidthOverride();
	}
	// The grabbed point stays under the pointer, as the creator's right drag moves its view.
	const float PerUnit = AcPreWorldPreviewPanPerUnit(Domain->GetPreviewDistance(), Width);
	Domain->PanPreview(static_cast<float>(-LocalDelta.X) * PerUnit, static_cast<float>(LocalDelta.Y) * PerUnit);
	return true;
}

bool UAcBarberWidget::WheelPreview(float Notches)
{
	if (!Domain)
	{
		return false;
	}
	Domain->ZoomPreview(Notches);
	return true;
}

FReply UAcBarberWidget::NativeOnMouseButtonDown(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	const FKey Button = InMouseEvent.GetEffectingButton();
	if ((Button == EKeys::LeftMouseButton || Button == EKeys::RightMouseButton) &&
		IsOverPreview(InMouseEvent.GetScreenSpacePosition()))
	{
		bPreviewDragging = Button == EKeys::LeftMouseButton;
		bPreviewPanning = Button == EKeys::RightMouseButton;
		LastPreviewPointer = InMouseEvent.GetScreenSpacePosition();
		return FReply::Handled().CaptureMouse(TakeWidget());
	}
	return Super::NativeOnMouseButtonDown(InGeometry, InMouseEvent);
}

FReply UAcBarberWidget::NativeOnMouseMove(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	if ((bPreviewDragging || bPreviewPanning) && PreviewFrame)
	{
		// In the preview's own layout units, so the gesture follows UI Scale and DPI.
		const FGeometry& PreviewGeometry = PreviewFrame->GetCachedGeometry();
		const FVector2D Position = InMouseEvent.GetScreenSpacePosition();
		const FVector2D Delta = PreviewGeometry.AbsoluteToLocal(Position) - PreviewGeometry.AbsoluteToLocal(LastPreviewPointer);
		if (bPreviewPanning)
		{
			PanPreview(Delta);
		}
		else
		{
			DragPreview(static_cast<float>(Delta.X));
		}
		LastPreviewPointer = Position;
		return FReply::Handled();
	}
	return Super::NativeOnMouseMove(InGeometry, InMouseEvent);
}

FReply UAcBarberWidget::NativeOnMouseButtonUp(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	const FKey Button = InMouseEvent.GetEffectingButton();
	if ((bPreviewDragging && Button == EKeys::LeftMouseButton) || (bPreviewPanning && Button == EKeys::RightMouseButton))
	{
		bPreviewDragging = false;
		bPreviewPanning = false;
		return FReply::Handled().ReleaseMouseCapture();
	}
	return Super::NativeOnMouseButtonUp(InGeometry, InMouseEvent);
}

FReply UAcBarberWidget::NativeOnMouseWheel(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	if (IsOverPreview(InMouseEvent.GetScreenSpacePosition()))
	{
		WheelPreview(InMouseEvent.GetWheelDelta());
		return FReply::Handled();
	}
	return Super::NativeOnMouseWheel(InGeometry, InMouseEvent);
}

void UAcBarberWidget::NativeOnMouseCaptureLost(const FCaptureLostEvent& CaptureLostEvent)
{
	bPreviewDragging = false;
	bPreviewPanning = false;
	Super::NativeOnMouseCaptureLost(CaptureLostEvent);
}

void UAcBarberWidget::HandleStep(EAcPreWorldCreationField Field, int32 Index, int32 Direction)
{
	(void)Index;
	if (Domain)
	{
		Domain->Step(Field, Direction);
	}
}

void UAcBarberWidget::HandleChoose(EAcPreWorldCreationField Field, int32 Value)
{
	if (Domain)
	{
		Domain->Choose(Field, Value);
	}
}

void UAcBarberWidget::HandleShade(EAcPreWorldCreationField Field, float Shade)
{
	if (Domain)
	{
		Domain->ChooseShade(Field, Shade);
	}
}

void UAcBarberWidget::HandleOptionChanged(UAcUiCheckBox& CheckBox, bool bChecked, const FAcUiPayload& Payload)
{
	if (Domain)
	{
		Domain->SetOption(Payload.Aux, bChecked);
		// The box shows what the domain holds (an edit it did not take, while Apply runs, leaves it as it was).
		CheckBox.SetIsChecked(Domain->IsOptionOn(Payload.Aux));
	}
}

void UAcBarberWidget::HandleApplyClicked(UAcUiButton& Button, const FAcUiPayload& Payload)
{
	(void)Button;
	(void)Payload;
	if (Domain)
	{
		Domain->Apply();
	}
}

void UAcBarberWidget::HandleCancelClicked(UAcUiButton& Button, const FAcUiPayload& Payload)
{
	(void)Button;
	(void)Payload;
	if (Domain)
	{
		Domain->Cancel();
	}
}

#undef LOCTEXT_NAMESPACE
