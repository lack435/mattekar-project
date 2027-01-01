#include "AcHudPanel.h"
#include "AcHudVisibility.h"
#include "SAcHudPanelCache.h"
#include "AcTextStyle.h"

#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcAudioDomain.h"
#include "AcUiAppraisals.h"
#include "AcUiChat.h"
#include "AcUiInventory.h"
#include "AcUiNearby.h"
#include "AcUiPanelRegistry.h"
#include "AcUiSkin.h"
#include "AcUiWindowManager.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiTextField.h"
#include "Kit/AcUiTextWrap.h"
#include "Kit/AcUiWindowFrame.h"
#include "AcEditHudDomain.h"
#include "Blueprint/WidgetTree.h"
#include "Blueprint/GameViewportSubsystem.h"
#include "Components/Border.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/ContentWidget.h"
#include "Components/Overlay.h"
#include "Components/OverlaySlot.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Components/WidgetSwitcher.h"
#include "Containers/Ticker.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Misc/ConfigCacheIni.h"
#include "Rendering/DrawElements.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Layout/SBox.h"

static TAutoConsoleVariable<int32> CVarHudLayoutUnlocked(
	TEXT("ac.HudLayoutUnlocked"), -1,
	TEXT("HUD layout diagnostic override. -1 follows Edit HUD mode (ADR 0046 P5); 0 locks; 1 unlocks."),
	ECVF_Default);

/** Edit HUD's outline around a HUD element, and its name strip or tag (layout units). */
static constexpr float GAcEditHudOutlineWidth = 1.5f;
/** An overlapping element's warning outline (P5-2). */
static constexpr float GAcEditHudOverlapOutlineWidth = 2.5f;
static constexpr float GAcEditHudNameHeight = 18.0f;
static constexpr float GAcEditHudNameMinWidth = 80.0f;
/** The name tag beside a panel's own drag handle: 30 in from the frame's left, 18 above its top. */
static constexpr float GAcEditHudTagLeft = 30.0f;
static constexpr float GAcEditHudTagTop = -18.0f;
static constexpr float GAcEditHudTagHeight = 16.0f;
static constexpr float GAcEditHudTagPadding = 5.0f;

static TArray<TWeakObjectPtr<UWidget>> GAcHudPointerBlockers;
// #5387: the controls of retail's UI on Original View's retail UI host, where Mattekar's HUD (and its blockers) is hidden.
static TArray<TWeakObjectPtr<UWidget>> GAcRetailPointerBlockers;

UAcHudPanel::UAcHudPanel(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
}

void UAcHudPanel::NativeConstruct()
{
	Super::NativeConstruct();
	// #2475: the first paint settles the layout, and so does every paint that shows the panel again.
	RequestLayoutSettle();
	OnNativeVisibilityChanged.AddUObject(this, &UAcHudPanel::HandleLayoutSettleVisibilityChanged);
	BindInterfaceAudio();
	ResolveHudLayoutRoot();
	CaptureDefaultLayout();
	ApplyHudLayoutMode(IsHudLayoutUnlocked() || IsLayoutInteractionAlwaysEnabled());
	AcTextStyle::OnPresentationRefresh().RemoveAll(this);
	AcTextStyle::OnPresentationRefresh().AddWeakLambda(this, [this]()
		{
			SyncEditHudChromeLook();
			// The kit reads the theme and the skin as it paints: paint this one in full.
			RequestLayoutSettle();
		});
	SyncEditHudChromeLook();
}

void UAcHudPanel::BindInterfaceAudio()
{
	// Once, for the controls the panel was built with (a designer's or a plain UButton or USlider
	// included). A kit control the panel adds later (rows, tabs, inventory slots, menu entries)
	// binds its own cue as it is built (UAcAudioDomain::BindInterfaceControlInWorld), so nothing
	// walks the tree per tick (#2424).
	if (UAcAudioDomain* Audio = UAcAudioDomain::FindInterfaceAudio(*this))
	{
		Audio->BindInterfaceControls(this);
	}
}

/** Widget is on screen as far as its tree says: it and every parent shown, on a switcher's shown page. */
static bool AcHudPanelIsShownInTree(const UWidget& Widget)
{
	for (const UWidget* Each = &Widget; Each != nullptr; Each = Each->GetParent())
	{
		if (!Each->IsVisible())
		{
			return false;
		}
		if (const UWidgetSwitcher* Switcher = Cast<UWidgetSwitcher>(Each->GetParent());
			Switcher != nullptr && Switcher->GetActiveWidget() != Each)
		{
			return false;
		}
	}
	return true;
}

UAcUiTextField* UAcHudPanel::FindSearchField() const
{
	if (WidgetTree == nullptr || !IsVisible())
	{
		return nullptr;
	}
	UAcUiTextField* Found = nullptr;
	WidgetTree->ForEachWidget([&Found](UWidget* Widget)
	{
		UAcUiTextField* Field = Cast<UAcUiTextField>(Widget);
		if (Found == nullptr && Field != nullptr && Field->GetRole() == EAcUiTextFieldRole::Search &&
			AcHudPanelIsShownInTree(*Field))
		{
			Found = Field;
		}
	});
	return Found;
}

bool UAcHudPanel::HasSearchField() const
{
	return FindSearchField() != nullptr;
}

bool UAcHudPanel::FocusSearchField()
{
	UAcUiTextField* Field = FindSearchField();
	if (Field == nullptr)
	{
		return false;
	}
	Field->SetKeyboardFocus();
	return Field->HasKeyboardFocus();
}

TSharedRef<SWidget> UAcHudPanel::RebuildWidget()
{
	// ADR 0046 P2 adoption seam, first: a panel that carries the kit's window frame gets its
	// title bar, close control and resize grip from the frame, so none of the fallback chrome
	// below is injected into it.
	AdoptWindowFrame();
	ResolveHudLayoutRoot();
	// A panel whose Slate widget was released and rebuilt keeps its WidgetTree, including
	// Blueprint-authored or previously injected chrome, so recover that object before
	// attempting to construct a same-named replacement.
	if (WidgetTree != nullptr && WindowFrame == nullptr)
	{
		if (HudDragHandle == nullptr)
		{
			SetHudDragHandle(WidgetTree->FindWidget(TEXT("HudDragHandle")));
		}
		if (HudDragHandleText == nullptr)
		{
			HudDragHandleBorder = Cast<UBorder>(WidgetTree->FindWidget(TEXT("HudDragHandleBorder")));
			HudDragHandleText = Cast<UTextBlock>(WidgetTree->FindWidget(TEXT("HudDragHandleText")));
		}
		if (HudElementSettingsBox == nullptr)
		{
			HudElementSettingsBox = Cast<USizeBox>(WidgetTree->FindWidget(TEXT("HudElementSettingsBox")));
			HudElementSettingsButton = Cast<UAcUiButton>(WidgetTree->FindWidget(TEXT("HudElementSettings")));
		}
		if (HudResizeHandle == nullptr)
		{
			HudResizeHandle = WidgetTree->FindWidget(TEXT("HudResizeHandle"));
			HudResizeGripPlate = Cast<UBorder>(WidgetTree->FindWidget(TEXT("HudResizeGripPlate")));
			HudResizeGripCanvas = WidgetTree->FindWidget(TEXT("HudResizeGripCanvas"));
		}

		// Every first-party panel is a full-viewport canvas with one primary content frame. Wrap
		// a fallback frame in an overlay so layout chrome participates in Slate hit testing even
		// when the content itself is display-only.
		UOverlay* LayoutOverlay = Cast<UOverlay>(WidgetTree->FindWidget(TEXT("HudLayoutOverlay")));
		// A handle the panel authored itself (a mod's Blueprint HudDragHandle) keeps its place and look; it still gets
		// the Edit HUD settings button and the move cross (#2316), though no injected resize grip, as before.
		const bool bAuthoredHandle = HudDragHandle != nullptr && HudDragHandleText == nullptr;
		if (LayoutOverlay == nullptr && bAuthoredHandle)
		{
			// A frame that is an overlay already takes the settings button itself (it has no content to wrap).
			LayoutOverlay = Cast<UOverlay>(HudLayoutRoot);
		}
		if (LayoutOverlay == nullptr && (HudDragHandle == nullptr || bAuthoredHandle))
		{
			if (UContentWidget* ContentRoot = Cast<UContentWidget>(HudLayoutRoot))
			{
				if (UWidget* ExistingContent = ContentRoot->GetContent())
				{
					ContentRoot->RemoveChild(ExistingContent);
					LayoutOverlay = WidgetTree->ConstructWidget<UOverlay>(
						UOverlay::StaticClass(), TEXT("HudLayoutOverlay"));
					ContentRoot->AddChild(LayoutOverlay);
					if (UOverlaySlot* ContentSlot = LayoutOverlay->AddChildToOverlay(ExistingContent))
					{
						ContentSlot->SetHorizontalAlignment(HAlign_Fill);
						ContentSlot->SetVerticalAlignment(VAlign_Fill);
					}
				}
			}
		}
		if (LayoutOverlay != nullptr && HudDragHandle == nullptr)
		{
			BuildEditHudNameBar(*LayoutOverlay);
		}
		else if (LayoutOverlay != nullptr && bAuthoredHandle && HudElementSettingsBox == nullptr)
		{
			BuildEditHudSettingsButton(*LayoutOverlay);
			HudDragHandle->SetCursor(EMouseCursor::CardinalCross);
		}
		if (LayoutOverlay != nullptr && HudResizableRoot != nullptr && HudResizeHandle == nullptr && !bAuthoredHandle)
		{
			BuildHudResizeGrip(*LayoutOverlay);
		}
	}
	const TSharedRef<SWidget> PanelContent = Super::RebuildWidget();
	// UWidget::SetVisibility writes directly to the Slate widget returned by RebuildWidget.
	// Keep that UMG-owned surface outside the bound gate so ordinary panel show/hide updates
	// cannot replace the ShowHUD attribute on the inner box.
	// #2475: the outer box is the settle box, which ticks after this panel's NativeTick (a subclass's included) and
	// before its content is arranged, so the layout settle pass sees what this paint shows.
	// #10450: inside the gate, the cache an idle HUD element paints from (PaintsFromCache).
	const TSharedRef<SAcHudPanelCache> Cache = SNew(SAcHudPanelCache)
		[
			PanelContent
		];
	ContentCache = Cache;
	const TSharedRef<SWidget> Gate = SNew(SBox)
		.Visibility(TAttribute<EVisibility>::Create(
			TAttribute<EVisibility>::FGetter::CreateUObject(
				this, &UAcHudPanel::GetShowHudVisibility)))
		[
			Cache
		];
	ShowHudBox = Gate;
	return MakeLayoutSettleBox(Gate);
}

void UAcHudPanel::AdoptWindowFrame()
{
	UAcUiWindowFrame* Found = nullptr;
	if (WidgetTree != nullptr)
	{
		WidgetTree->ForEachWidget([&Found](UWidget* Widget)
		{
			if (Found == nullptr)
			{
				Found = Cast<UAcUiWindowFrame>(Widget);
			}
		});
	}
	if (Found == WindowFrame)
	{
		return;
	}
	if (WindowFrame != nullptr)
	{
		WindowFrame->OnCloseRequested().RemoveAll(this);
	}
	WindowFrame = Found;
	if (WindowFrame != nullptr)
	{
		WindowFrame->OnCloseRequested().AddUObject(this, &UAcHudPanel::HandleWindowFrameCloseRequested);
		WindowFrame->SetShowResizeGrip(HudResizableRoot != nullptr);
		WindowFrame->SetIdentityPanel(GetHudPanelId());
	}
}

void UAcHudPanel::HandleWindowFrameCloseRequested()
{
	UAcUiWindowManager* WindowManager = PresentingWindowManager.Get();
	if (WindowManager == nullptr)
	{
		WindowManager = UAcUiWindowManager::Get(GetWorld());
	}
	FAcUiControlOutcome Outcome;
	const bool bClosed = WindowManager != nullptr && WindowManager->CloseWindow(*this, Outcome);
	UE_CLOG(!bClosed, LogAcUi, Warning, TEXT("Window %s: the close control could not close it%s"),
		*GetHudPanelId().ToString(), WindowManager == nullptr ? TEXT(" (no window manager)") : TEXT(""));
}

UAcUiWindowManager* UAcHudPanel::GetPresentingWindowManager() const
{
	return PresentingWindowManager.Get();
}

FAcUiHudZoneOptions UAcHudPanel::GetHudZoneOptions() const
{
	const UAcUiWindowManager* WindowManager = PresentingWindowManager.Get();
	return WindowManager != nullptr ? WindowManager->GetHudZoneOptions() : UAcUiWindowManager::FindHudZoneOptions(GetWorld());
}

void UAcHudPanel::ShowCloseBlocked(const FText& Reason)
{
	if (WindowFrame != nullptr)
	{
		WindowFrame->SetStatus(Reason, EAcUiTone::Warning);
	}
}

bool UAcHudPanel::IsLayoutInteractionAlwaysEnabled() const
{
	if (WindowFrame == nullptr)
	{
		return false;
	}
	// A framed window drags by its title bar with the HUD locked; a framed panel with no
	// descriptor is a mod window (UAcUiWindowManager treats it as tier Window).
	const FAcUiPanelDescriptor* Descriptor = AcUiPanels::FindDescriptor(GetHudPanelId());
	return Descriptor == nullptr || Descriptor->Tier == EAcUiTier::Window ||
		Descriptor->Tier == EAcUiTier::Contextual;
}

EVisibility UAcHudPanel::GetShowHudVisibility() const
{
	return bIsLookedPast ? EVisibility::Hidden : AcHudVisibility::ForWorld(GetWorld(), ComesInWithWorld());
}

bool UAcHudPanel::IsEffectivelyShown() const
{
	return AcHudVisibility::IsEffectivelyVisibleForWorld(IsVisible(), GetWorld());
}

void UAcHudPanel::NativeDestruct()
{
	if (HudLayoutRoot != nullptr)
	{
		UnregisterHudPointerBlocker(HudLayoutRoot);
	}
	if (HudDragHandle != nullptr)
	{
		UnregisterHudPointerBlocker(HudDragHandle);
	}
	if (HudElementSettingsBox != nullptr)
	{
		UnregisterHudPointerBlocker(HudElementSettingsBox);
	}
	if (HudResizeHandle != nullptr)
	{
		UnregisterHudPointerBlocker(HudResizeHandle);
	}
	CancelLayoutDrag();
	ReleaseLayoutCursorLease();
	OnNativeVisibilityChanged.RemoveAll(this);
	AcTextStyle::OnPresentationRefresh().RemoveAll(this);
	if (UAcUiModel* Model = GetUiModel())
	{
		if (UAcUiNearby* Nearby = Model->GetNearby())
		{
			Nearby->UnbindObject(this);
		}
		if (UAcUiChat* ModChat = Model->GetChat())
		{
			ModChat->UnregisterAllCommands(this);
		}
		if (UAcUiAppraisals* Appraisals = Model->GetAppraisals())
		{
			Appraisals->UnbindObject(this);
		}
		if (UAcUiInventory* ModInventory = Model->GetInventory())
		{
			ModInventory->UnbindObject(this);
		}
	}
	AcUiTextWrap::ReleaseSettleSeeds(LayoutSettleSeeds, true);
	if (WindowFrame != nullptr)
	{
		// RebuildWidget adopts it again if the panel is built again.
		WindowFrame->OnCloseRequested().RemoveAll(this);
		WindowFrame = nullptr;
	}
	PendingPlacementCascade = INDEX_NONE;
	DockSeamSlack.Reset();
	HudLayoutRoot = nullptr;
	HudDragHandle = nullptr;
	HudDragHandleBorder = nullptr;
	HudDragHandleText = nullptr;
	HudElementSettingsBox = nullptr;
	HudElementSettingsButton = nullptr;
	HudResizableRoot = nullptr;
	HudResizeHandle = nullptr;
	HudResizeGripPlate = nullptr;
	HudResizeGripCanvas = nullptr;
	HudResizeGripSize = 0.0f;
	Super::NativeDestruct();
}

void UAcHudPanel::NativeTick(const FGeometry& MyGeometry, float InDeltaTime)
{
	Super::NativeTick(MyGeometry, InDeltaTime);
	if (const TSharedPtr<SWidget> Gate = ShowHudBox.Pin())
	{
		Gate->SetRenderOpacity(ComesInWithWorld() ? AcHudVisibility::GetShare(GetWorld()) : 1.0f);
	}
	ResolveHudLayoutRoot();
	CaptureDefaultLayout();
	// Docking places a docked window first (ADR 0046 P3), for this canvas, before the panel paints.
	// Otherwise a window that opened with no placement takes its default one now that the canvas
	// has a size (ADR 0046 P2 S13), and the window manager's profile placement (ApplyLayoutEntry)
	// is re-anchored on the canvas.
	const FVector2D CanvasSize(MyGeometry.GetLocalSize());
	if (!ResolveDockedPlacement(CanvasSize))
	{
		ResolveDefaultPlacement(CanvasSize);
		ApplyHudZoneDefault(CanvasSize);
		ApplyViewportRelativeLayout(CanvasSize);
	}
	// ADR 0046 P5-3: the element's look, on its frame, once it is placed for this canvas.
	const bool bWasElementCollapsed = bElementFrameCollapsed;
	ElementCanvasSize = CanvasSize;
	ApplyElementAppearance(CanvasSize);
	if (bWasElementCollapsed && !bElementFrameCollapsed && !bDockPlaced)
	{
		// #2535: a hidden element shown again was not measured while collapsed; placed now, it paints at its saved
		// place on this paint, and its look follows the placement.
		ApplyViewportRelativeLayout(CanvasSize);
		ApplyElementAppearance(CanvasSize);
	}
	const bool bGlobalUnlocked = IsHudLayoutUnlocked();
	const bool bInteractionEnabled = bGlobalUnlocked || IsLayoutInteractionAlwaysEnabled();
	QueueHudViewportZOrder(bGlobalUnlocked);
	if (!bAppliedLayoutMode || bInteractionEnabled != bLastLayoutUnlocked || IsResizeOffered() != bLastResizeOffered)
	{
		ApplyHudLayoutMode(bInteractionEnabled);
	}
	// #2316: the name bar's words, size and side, and its settings button (Edit HUD only).
	SyncEditHudNameBar(CanvasSize);
	// Panels such as the action bar and vitals can collapse without the global layout mode
	// changing. Every visible panel must remain a pointer blocker even while layout editing
	// is locked: the game input preprocessor runs before UMG receives a press, so this is
	// what prevents an item/widget drag from being mistaken for a world camera gesture.
	if (HudLayoutRoot != nullptr)
	{
		UpdateHudPointerBlockers();
		if (!bInteractionEnabled || !IsEffectivelyShown()) CancelLayoutDrag();
	}
	// #2655: Edit HUD's move and resize cursors over the name bar and the grip.
	SyncLayoutCursorLease();
}

FName UAcHudPanel::ResolveEditHudSkinState(bool bHeld, bool bSelected, bool bHovered)
{
	if (bHeld)
	{
		return FName(TEXT("held"));
	}
	if (bSelected)
	{
		return FName(TEXT("selected"));
	}
	if (bHovered)
	{
		return FName(TEXT("hover"));
	}
	return FName(TEXT("ready"));
}

bool UAcHudPanel::IsEditHudElementSelected() const
{
	const UAcEditHudDomain* EditHud = UAcEditHudDomain::FindEditing(GetWorld());
	return EditHud != nullptr && !GetHudPanelId().IsNone() && EditHud->GetMenuElement() == GetHudPanelId();
}

int32 UAcHudPanel::NativePaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry,
	const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements,
	int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	const int32 ContentLayer = Super::NativePaint(Args, AllottedGeometry, MyCullingRect,
		OutDrawElements, LayerId, InWidgetStyle, bParentEnabled);
	if (!HudLayoutRoot || IsElementCollapsed())
	{
		return ContentLayer;
	}
	// ADR 0046 P5 and section 2: in Edit HUD mode every HUD element (never a window) shows an outline and
	// its name (section 9: the name a player reads, never its panel id). A frame with no handle of its own
	// drags by a strip across its top, which carries the name; one with a grip or a handle of its own gets
	// a name tag beside it; a framed one (Chat) is named by its own title bar.
	const bool bEditing = IsHudLayoutUnlocked() && !IsLayoutInteractionAlwaysEnabled();
	const bool bNameStrip = (IsHudLayoutUnlocked() || IsLayoutInteractionAlwaysEnabled()) &&
		HudDragHandle == nullptr && WindowFrame == nullptr;
	if (!bEditing && !bNameStrip)
	{
		return ContentLayer;
	}
	// The frame's cached geometry is in tick space, which in PIE is offset from paint space by the
	// viewport's place in the editor window: measure it against this panel's own tick-space geometry, and
	// draw in local space, which the two share.
	const FGeometry& RootGeometry = HudLayoutRoot->GetCachedGeometry();
	const FVector2D LocalPosition = GetTickSpaceGeometry().AbsoluteToLocal(RootGeometry.GetAbsolutePosition());
	// A scaled element (ADR 0046 P5-3) is outlined at the size it paints.
	const FVector2D RootSize = FVector2D(RootGeometry.GetLocalSize()) * AppliedElementScale;
	const FSlateBrush* WhiteBrush = FCoreStyle::Get().GetBrush(TEXT("WhiteBrush"));
	int32 Layer = ContentLayer;
	if (bEditing && RootSize.X > 1.0 && RootSize.Y > 1.0)
	{
		const bool bSelected = IsEditHudElementSelected();
		const bool bHandleHovered = HudDragHandle != nullptr && HudDragHandle->IsHovered();
		const bool bResizeHovered = HudResizeHandle != nullptr && HudResizeHandle->IsHovered();
		const bool bFrameHovered = HudLayoutRoot->IsHovered() || bHandleHovered || bResizeHovered;
		const FName OutlineState = ResolveEditHudSkinState(bDraggingLayout || bResizingLayout, bSelected, bFrameHovered);
		if (const AcUiSkin::FPiece* OutlinePiece = AcUiSkin::Find(TEXT("edit_hud_outline"), OutlineState))
		{
			// #8689: ACUI outline around the HUD element bounds; tint overlapping elements in warning colour.
			const FLinearColor OutlineTint = bEditHudOverlap
				? AcTextStyle::Color(AcTextStyle::EAcPaletteRole::Warning, 1.0f)
				: FLinearColor::White;
			AcUiSkin::Draw(*OutlinePiece, OutDrawElements, ++Layer, AllottedGeometry,
				FVector2f(LocalPosition), FVector2f(RootSize), ESlateDrawEffect::None, OutlineTint);
		}
		else
		{
			// ADR 0046 section 5 (P5-2, the user's Q5(a)): an element over another shown one is outlined in the
			// warning role, a little heavier; nothing is blocked, and Done stays allowed.
			const FLinearColor Outline = bEditHudOverlap ? AcTextStyle::Color(AcTextStyle::EAcPaletteRole::Warning, 1.0f)
				: AcTextStyle::Color(AcTextStyle::EAcPaletteRole::Accent, 0.9f);
			const double Width = bEditHudOverlap ? GAcEditHudOverlapOutlineWidth : GAcEditHudOutlineWidth;
			const FBox2D Edges[] = {
				FBox2D(FVector2D::ZeroVector, FVector2D(RootSize.X, Width)),
				FBox2D(FVector2D(0.0, RootSize.Y - Width), RootSize),
				FBox2D(FVector2D::ZeroVector, FVector2D(Width, RootSize.Y)),
				FBox2D(FVector2D(RootSize.X - Width, 0.0), RootSize),
			};
			++Layer;
			for (const FBox2D& Edge : Edges)
			{
				FSlateDrawElement::MakeBox(OutDrawElements, Layer,
					AllottedGeometry.ToPaintGeometry(Edge.GetSize(), FSlateLayoutTransform(LocalPosition + Edge.Min)),
					WhiteBrush, ESlateDrawEffect::None, Outline);
			}
		}
		if (HudDragHandle != nullptr && HudDragHandle->IsVisible() && HudDragHandleText != nullptr)
		{
			const FName HandleState = ResolveEditHudSkinState(bDraggingLayout, bSelected, bHandleHovered);
			if (const AcUiSkin::FPiece* HandlePiece = AcUiSkin::Find(TEXT("edit_hud_handle"), HandleState))
			{
				if (const TSharedPtr<SWidget> HandleSlate = HudDragHandle->GetCachedWidget())
				{
					const FGeometry& HandleGeometry = HandleSlate->GetPaintSpaceGeometry();
					const FVector2f HandleSize = HandleGeometry.GetLocalSize();
					const float Side = FMath::Min(HandleSize.X, HandleSize.Y);
					if (Side > 0.0f)
					{
						AcUiSkin::Draw(*HandlePiece, OutDrawElements, ++Layer, HandleGeometry,
							FVector2f::ZeroVector, FVector2f(Side, Side), ESlateDrawEffect::None, FLinearColor::White);
					}
				}
			}
		}
		if (HudResizeHandle != nullptr && HudResizeHandle->IsVisible())
		{
			const FName ResizeState = ResolveEditHudSkinState(bResizingLayout, bSelected, bResizeHovered);
			if (const AcUiSkin::FPiece* ResizePiece = AcUiSkin::Find(TEXT("edit_hud_resize"), ResizeState))
			{
				if (const TSharedPtr<SWidget> GripSlate = HudResizeHandle->GetCachedWidget())
				{
					const FGeometry& GripGeometry = GripSlate->GetPaintSpaceGeometry();
					const FVector2f GripSize = GripGeometry.GetLocalSize();
					if (GripSize.X > 0.0f && GripSize.Y > 0.0f)
					{
						AcUiSkin::Draw(*ResizePiece, OutDrawElements, ++Layer, GripGeometry,
							FVector2f::ZeroVector, GripSize, ESlateDrawEffect::None, FLinearColor::White);
					}
				}
			}
		}
	}
	// #2316: the injected name bar shows the name itself (it is the handle); a framed panel's title bar names it.
	if (!bNameStrip && (WindowFrame != nullptr || HudDragHandleText != nullptr))
	{
		return Layer;
	}
	const FSlateFontInfo Font = AcTextStyle::Font(AcTextStyle::EAcTextRole::Badge, AcTextStyle::EAcTextSurface::Hud);
	// A hidden element's placeholder says so (ADR 0046 P5-3): it shows only in Edit HUD.
	const FString Name = IsElementHidden()
		? FText::Format(NSLOCTEXT("MattekarEditHud", "HiddenElementName", "{0} (hidden)"),
			AcUiPanels::GetDisplayName(GetHudPanelId())).ToString()
		: AcUiPanels::GetDisplayName(GetHudPanelId()).ToString();
	FVector2D TagPosition = LocalPosition;
	FVector2D TagSize(FMath::Max(static_cast<double>(GAcEditHudNameMinWidth), RootSize.X), GAcEditHudNameHeight);
	if (!bNameStrip)
	{
		const double TextWidth = FSlateApplication::IsInitialized()
			? FSlateApplication::Get().GetRenderer()->GetFontMeasureService()->Measure(Name, Font).X : 0.0;
		TagPosition = LocalPosition + FVector2D(GAcEditHudTagLeft, GAcEditHudTagTop);
		TagSize = FVector2D(TextWidth + GAcEditHudTagPadding * 2.0, GAcEditHudTagHeight);
		// Kept on the viewport (the link status dot's tag, at the top-right corner, would run off it).
		const FVector2D Bounds = FVector2D(AllottedGeometry.GetLocalSize());
		TagPosition.X = FMath::Max(0.0, FMath::Min(TagPosition.X, Bounds.X - TagSize.X));
		TagPosition.Y = FMath::Max(0.0, TagPosition.Y);
	}
	FSlateDrawElement::MakeBox(OutDrawElements, Layer + 1,
		AllottedGeometry.ToPaintGeometry(TagSize, FSlateLayoutTransform(TagPosition)),
		WhiteBrush, ESlateDrawEffect::None, AcTextStyle::Color(AcTextStyle::EAcPaletteRole::Accent, 0.78f));
	FSlateDrawElement::MakeText(OutDrawElements, Layer + 2,
		AllottedGeometry.ToPaintGeometry(TagSize, FSlateLayoutTransform(TagPosition + FVector2D(GAcEditHudTagPadding, 1.0))),
		Name, Font, ESlateDrawEffect::None, AcTextStyle::Color(AcTextStyle::EAcPaletteRole::PanelInset, 1.0f));
	return Layer + 2;
}

UAcUiModel* UAcHudPanel::GetUiModel() const
{
	if (const UWorld* World = GetWorld())
	{
		if (UAcBridgeSubsystem* Sub = World->GetSubsystem<UAcBridgeSubsystem>())
		{
			return Sub->GetUiModel();
		}
	}
	return nullptr;
}

FName UAcHudPanel::GetHudPanelId() const
{
	return HudPanelId.IsNone() ? GetClass()->GetFName() : HudPanelId;
}

bool UAcHudPanel::IsHudLayoutUnlocked() const
{
	return IsHudLayoutUnlockedIn(GetWorld());
}

bool UAcHudPanel::IsHudLayoutUnlockedIn(const UWorld* World)
{
	// The diagnostic override first, else the world's Edit HUD mode (ADR 0046 P5; the user's Q3(a) on
	// #2304 retired the persisted "Lock HUD Layout" setting).
	const int32 Override = CVarHudLayoutUnlocked.GetValueOnGameThread();
	return Override >= 0 ? Override != 0 : UAcEditHudDomain::IsEditingIn(World);
}

void UAcHudPanel::ConfigureHudViewportZOrders(
	int32 InNormalZOrder, int32 InLayoutEditZOrder)
{
	NormalViewportZOrder = InNormalZOrder;
	LayoutEditViewportZOrder = InLayoutEditZOrder;
	AppliedViewportZOrder = INDEX_NONE;
	ApplyHudViewportZOrder(IsHudLayoutUnlocked());
}

void UAcHudPanel::QueueHudViewportZOrder(bool bUnlocked)
{
	const int32 DesiredZOrder = bUnlocked ? LayoutEditViewportZOrder : NormalViewportZOrder;
	if (NormalViewportZOrder == INDEX_NONE || LayoutEditViewportZOrder == INDEX_NONE ||
		AppliedViewportZOrder == DesiredZOrder || bViewportZOrderUpdatePending)
	{
		return;
	}
	bViewportZOrderUpdatePending = true;
	const TWeakObjectPtr<UAcHudPanel> WeakThis(this);
	FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
		[WeakThis](float)
		{
			if (UAcHudPanel* Panel = WeakThis.Get())
			{
				Panel->bViewportZOrderUpdatePending = false;
				if (UGameViewportSubsystem* Viewport = UGameViewportSubsystem::Get();
					Viewport != nullptr && Viewport->IsWidgetAdded(Panel))
				{
					Panel->ApplyHudViewportZOrder(Panel->IsHudLayoutUnlocked());
				}
			}
			return false;
		}));
}

void UAcHudPanel::RegisterHudPointerBlocker(UWidget* Blocker)
{
	if (Blocker != nullptr)
	{
		GAcHudPointerBlockers.AddUnique(Blocker);
	}
}

void UAcHudPanel::RegisterRetailPointerBlocker(UWidget* Blocker)
{
	if (Blocker != nullptr)
	{
		GAcRetailPointerBlockers.AddUnique(Blocker);
	}
}

void UAcHudPanel::UnregisterRetailPointerBlocker(UWidget* Blocker)
{
	GAcRetailPointerBlockers.RemoveAll([Blocker](const TWeakObjectPtr<UWidget>& Entry)
	{
		return !Entry.IsValid() || Entry.Get() == Blocker;
	});
}

/** Whether a retail UI control is under ScreenPosition in its currently attached, visible window. */
static bool IsRetailPointerBlockerAt(const UWidget& Blocker, const FVector2D& ScreenPosition)
{
	if (!Blocker.IsVisible() || !Blocker.GetCachedGeometry().IsUnderLocation(ScreenPosition))
	{
		return false;
	}
	// Hosted frames can collapse or detach between paints; their surfaces still hold the old hit rectangle.
	for (TSharedPtr<SWidget> Widget = Blocker.GetCachedWidget(); Widget; Widget = Widget->GetParentWidget())
	{
		if (!Widget->GetVisibility().IsVisible())
		{
			return false;
		}
		if (Widget->Advanced_IsWindow())
		{
			return true;
		}
	}
	return false;
}

void UAcHudPanel::UnregisterHudPointerBlocker(UWidget* Blocker)
{
	GAcHudPointerBlockers.RemoveAll([Blocker](const TWeakObjectPtr<UWidget>& Entry)
	{
		return !Entry.IsValid() || Entry.Get() == Blocker;
	});
}

bool UAcHudPanel::IsHudPointerBlockerRegistered(const UWidget* Blocker)
{
	bool bRegistered = false;
	GAcHudPointerBlockers.RemoveAllSwap([Blocker, &bRegistered](
		const TWeakObjectPtr<UWidget>& Entry)
	{
		UWidget* Candidate = Entry.Get();
		if (Candidate == nullptr) return true;
		bRegistered = bRegistered || Candidate == Blocker;
		return false;
	});
	return bRegistered;
}

const UAcHudPanel* UAcHudPanel::FindBlockerOwner(const UWidget& Blocker)
{
	if (const UAcHudPanel* Panel = Cast<UAcHudPanel>(&Blocker))
	{
		return Panel;
	}
	return Blocker.GetTypedOuter<UAcHudPanel>();
}

/** Whether one registered blocker counts at ScreenPosition. */
static bool IsHudPointerBlockerAt(const UWidget& Blocker, const FVector2D& ScreenPosition)
{
	// A closed window collapses at the panel: its inner blockers still read visible, with the
	// geometry of their last paint, until the panel ticks again, and a collapsed panel does not
	// tick. The owner's own state is what says the window is gone.
	// A docked frame also counts a unit past each seam it shares (ADR 0046 P3), so a sub-pixel gap
	// between a docked window and its host is never the world.
	const UAcHudPanel* Owner = UAcHudPanel::FindBlockerOwner(Blocker);
	return (Owner == nullptr || Owner->IsEffectivelyShown()) &&
		AcHudVisibility::IsEffectivelyVisibleForWorld(Blocker.IsVisible(), Blocker.GetWorld()) &&
		(Blocker.GetCachedGeometry().IsUnderLocation(ScreenPosition) ||
			(Owner != nullptr && Owner->IsDockSeamSlackAt(Blocker, ScreenPosition))) &&
		(Owner == nullptr || !Owner->IsWorldRoomAt(ScreenPosition));
}

void UAcHudPanel::FindPointerBlockersAt(const FVector2D& ScreenPosition, TArray<UWidget*>& OutBlockers)
{
	OutBlockers.Reset();
	GAcHudPointerBlockers.RemoveAllSwap([&](const TWeakObjectPtr<UWidget>& Entry)
	{
		UWidget* Blocker = Entry.Get();
		if (Blocker == nullptr)
		{
			return true;
		}
		if (IsHudPointerBlockerAt(*Blocker, ScreenPosition))
		{
			OutBlockers.Add(Blocker);
		}
		return false;
	});
	for (const TWeakObjectPtr<UWidget>& Entry : GAcRetailPointerBlockers)
	{
		if (UWidget* Blocker = Entry.Get(); Blocker && IsRetailPointerBlockerAt(*Blocker, ScreenPosition))
		{
			OutBlockers.Add(Blocker);
		}
	}
}

FString UAcHudPanel::DescribePointerBlockersAt(const FVector2D& ScreenPosition)
{
	TArray<UWidget*> Blockers;
	FindPointerBlockersAt(ScreenPosition, Blockers);
	TArray<FString> Names;
	for (const UWidget* Blocker : Blockers)
	{
		const UAcHudPanel* Owner = FindBlockerOwner(*Blocker);
		const FName PanelId = Owner ? Owner->GetHudPanelId() : NAME_None;
		Names.AddUnique(!PanelId.IsNone() ? PanelId.ToString()
			: Owner ? Owner->GetClass()->GetName() : Blocker->GetName());
	}
	return FString::Join(Names, TEXT(", "));
}

bool UAcHudPanel::IsPointerOverHud(const FVector2D& ScreenPosition)
{
	// On every unheld mouse move: no allocation, and no test once one blocker is found.
	bool bBlocked = false;
	GAcHudPointerBlockers.RemoveAllSwap([&](const TWeakObjectPtr<UWidget>& Entry)
	{
		const UWidget* Blocker = Entry.Get();
		if (Blocker == nullptr)
		{
			return true;
		}
		bBlocked = bBlocked || IsHudPointerBlockerAt(*Blocker, ScreenPosition);
		return false;
	});
	for (const TWeakObjectPtr<UWidget>& Entry : GAcRetailPointerBlockers)
	{
		const UWidget* Blocker = Entry.Get();
		bBlocked = bBlocked || (Blocker && IsRetailPointerBlockerAt(*Blocker, ScreenPosition));
	}
	return bBlocked;
}
