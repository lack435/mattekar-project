#include "AcGamepadCrossWidget.h"

#include "AcTextStyle.h"
#include "AcUiHudZones.h"
#include "Blueprint/WidgetLayoutLibrary.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Kit/AcUiButtonPrompt.h"
#include "Kit/AcUiItemSlot.h"
#include "Kit/AcUiSkinBorder.h"

// Each half is four tiles about an open middle: up and down one over the other, left and right halfway between them, so
// the shape is the pad's in two tiles' height. A button's picture sits on its tile's outer edge.
static constexpr float CrossTile = 48.0f;
static constexpr float CrossPitch = CrossTile + 4.0f;
static constexpr float CrossHalfWidth = 2.0f * CrossPitch + CrossTile;
static constexpr float CrossHeight = CrossPitch + CrossTile;
static constexpr float CrossHalvesGap = 40.0f;
/** Room round the tiles for the half of a button's picture outside them. */
static constexpr float CrossPictureRoom = 12.0f;
static constexpr float CrossPictureHeight = 22.0f;
/** Between the held triggers, the tab and its shoulder buttons, and the way to more spells. */
static constexpr float CrossHeadingGap = 14.0f;
static constexpr float CrossHeadingHeight = 18.0f;
/** Holds the frame still while the words under the slots change. */
static constexpr float CrossAskWidth = 490.0f;
static constexpr float CrossLitScale = 1.14f;
/** From the action bar up to the frame. */
static constexpr double CrossGapAboveBar = 6.0;

UAcGamepadCrossWidget::UAcGamepadCrossWidget(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	HudPanelId = TEXT("GamepadCross");
	SetIsFocusable(false);
}

TSharedRef<SWidget> UAcGamepadCrossWidget::RebuildWidget()
{
	if (WidgetTree->RootWidget)
	{
		return Super::RebuildWidget();
	}
	UCanvasPanel* Canvas = WidgetTree->ConstructWidget<UCanvasPanel>(UCanvasPanel::StaticClass(), TEXT("RootCanvas"));
	WidgetTree->RootWidget = Canvas;
	UBorder* Panel = AcTextStyle::MakePanel(WidgetTree, TEXT("GamepadCrossFrame"), AcTextStyle::PanelInset(),
		FMargin(10.0f, 6.0f), UAcUiSkinBorder::StaticClass());
	AcTextStyle::RegisterBrushColor(Panel, AcTextStyle::EAcPaletteRole::PanelInset, 0.82f);
	if (UAcUiSkinBorder* Skin = Cast<UAcUiSkinBorder>(Panel))
	{
		Skin->SetThinBorder(true);
	}
	Frame = Panel;
	if (UCanvasPanelSlot* FrameSlot = Canvas->AddChildToCanvas(Panel))
	{
		FrameSlot->SetAutoSize(true);
	}
	UVerticalBox* Stack = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("GamepadCrossStack"));
	Panel->SetContent(Stack);

	UHorizontalBox* Row = nullptr;
	const auto AddRow = [this, Stack, &Row](const TCHAR* Name)
	{
		Row = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), Name);
		if (UVerticalBoxSlot* RowSlot = Stack->AddChildToVerticalBox(Row))
		{
			RowSlot->SetHorizontalAlignment(HAlign_Center);
		}
	};
	const auto AddToRow = [&Row](UWidget* Widget, float Before = 3.0f)
	{
		if (UHorizontalBoxSlot* CellSlot = Row->AddChildToHorizontalBox(Widget))
		{
			CellSlot->SetVerticalAlignment(VAlign_Center);
			CellSlot->SetPadding(FMargin(Before, 0.0f, 3.0f, 0.0f));
		}
	};
	const auto AddPrompt = [this, &AddToRow](const TCHAR* Name, float Before = 3.0f)
	{
		UAcUiButtonPrompt* Prompt = WidgetTree->ConstructWidget<UAcUiButtonPrompt>(UAcUiButtonPrompt::StaticClass(), Name);
		Prompt->SetPictureHeight(CrossHeadingHeight);
		AddToRow(Prompt, Before);
		return Prompt;
	};
	const auto AddWords = [this, &AddToRow](const TCHAR* Name, const FText& Words, int32 Size = 12)
	{
		UTextBlock* Block = AcTextStyle::MakeText(WidgetTree, Name, Words, AcTextStyle::EAcTextRole::Caption,
			AcTextStyle::EAcTextSurface::Hud, Size);
		Block->SetAutoWrapText(false);
		AddToRow(Block);
		return Block;
	};
	AddRow(TEXT("GamepadCrossAskHeading"));
	AskTitle = AddWords(TEXT("GamepadCrossAskTitle"), FText::GetEmpty(), 15);
	AddRow(TEXT("GamepadCrossHeading"));
	LeftTrigger = AddPrompt(TEXT("GamepadCrossLeftTrigger"));
	RightTrigger = AddPrompt(TEXT("GamepadCrossRightTrigger"));
	PreviousTab = AddPrompt(TEXT("GamepadCrossPreviousTab"), CrossHeadingGap);
	Title = AddWords(TEXT("GamepadCrossTitle"), FText::GetEmpty());
	NextTab = AddPrompt(TEXT("GamepadCrossNextTab"));
	MoreTrigger = AddPrompt(TEXT("GamepadCrossMoreTrigger"), CrossHeadingGap);
	More = AddWords(TEXT("GamepadCrossMore"), NSLOCTEXT("MattekarGamepadCross", "More", "More"));

	USizeBox* Body = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("GamepadCrossBody"));
	Body->SetWidthOverride(2.0f * CrossHalfWidth + CrossHalvesGap + 2.0f * CrossPictureRoom);
	Body->SetHeightOverride(CrossHeight + 2.0f * CrossPictureRoom);
	if (UVerticalBoxSlot* BodySlot = Stack->AddChildToVerticalBox(Body))
	{
		BodySlot->SetHorizontalAlignment(HAlign_Center);
	}
	UCanvasPanel* Places = WidgetTree->ConstructWidget<UCanvasPanel>(UCanvasPanel::StaticClass(), TEXT("GamepadCrossSlots"));
	Body->AddChild(Places);

	// Clockwise from the left, as FAcGamepadCrosses numbers them; the picture's center is on the tile's outer edge.
	static const FVector2D TileAt[] = {{0.0, CrossPitch * 0.5}, {CrossPitch, 0.0}, {2.0 * CrossPitch, CrossPitch * 0.5},
		{CrossPitch, CrossPitch}};
	static const FVector2D PictureAt[] = {{0.0, 0.5}, {0.5, 0.0}, {1.0, 0.5}, {0.5, 1.0}};
	for (int32 Index = 0; Index < FAcGamepadCrosses::SlotCount; ++Index)
	{
		const int32 Side = Index % 4;
		const FVector2D At = TileAt[Side] +
			FVector2D(CrossPictureRoom + (Index < 4 ? 0.0 : CrossHalfWidth + CrossHalvesGap), CrossPictureRoom);
		UAcUiItemSlot* Tile = WidgetTree->ConstructWidget<UAcUiItemSlot>(UAcUiItemSlot::StaticClass(),
			*FString::Printf(TEXT("GamepadCrossSlot%d"), Index));
		Tile->SetTileSize(static_cast<int32>(CrossTile));
		if (UCanvasPanelSlot* TileSlot = Places->AddChildToCanvas(Tile))
		{
			TileSlot->SetAutoSize(true);
			TileSlot->SetPosition(At);
		}
		Tiles.Add(Tile);
		UAcUiButtonPrompt* Button = WidgetTree->ConstructWidget<UAcUiButtonPrompt>(UAcUiButtonPrompt::StaticClass(),
			*FString::Printf(TEXT("GamepadCrossButton%d"), Index));
		Button->SetPictureHeight(CrossPictureHeight);
		Button->SetKeys(FAcGamepadCrosses::ButtonKey(Index), FText::GetEmpty());
		if (UCanvasPanelSlot* ButtonSlot = Places->AddChildToCanvas(Button))
		{
			ButtonSlot->SetAutoSize(true);
			ButtonSlot->SetAlignment(FVector2D(0.5, 0.5));
			ButtonSlot->SetPosition(At + PictureAt[Side] * CrossTile);
			ButtonSlot->SetZOrder(2);
		}
		Buttons.Add(Button);
	}
	AskWidth = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("GamepadCrossAskWidth"));
	AskWidth->SetWidthOverride(CrossAskWidth);
	Stack->AddChildToVerticalBox(AskWidth);
	AddRow(TEXT("GamepadCrossAskFoot"));
	AskHold = AddPrompt(TEXT("GamepadCrossAskHold"));
	AskNote = AddWords(TEXT("GamepadCrossAskNote"), FText::GetEmpty(), 13);
	AskCancel = AddPrompt(TEXT("GamepadCrossAskCancel"), CrossHeadingGap);
	AskCancelWord = AddWords(TEXT("GamepadCrossAskCancelWord"), NSLOCTEXT("MattekarGamepadCross", "Cancel", "Cancel"), 13);
	ShowAsk(nullptr, FKey());
	PlaceOnScreen(nullptr);
	return Super::RebuildWidget();
}

static void SetShown(UWidget& Widget, bool bShown)
{
	Widget.SetVisibility(bShown ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
}

static void SetPrompt(UAcUiButtonPrompt* Prompt, bool bShown, const FKey& Key)
{
	Prompt->SetKeys(bShown ? Key : FKey(), FText::GetEmpty());
	SetShown(*Prompt, bShown);
}

void UAcGamepadCrossWidget::ShowHeading(const FAcGamepadCrossHeading& Heading)
{
	if (!Title)
	{
		return;
	}
	const bool bLeft = Heading.Set != EAcGamepadCrossSet::Right;
	const bool bRight = Heading.Set != EAcGamepadCrossSet::Left;
	const bool bSpells = Heading.SpellTab != INDEX_NONE;
	SetPrompt(LeftTrigger, bLeft, Heading.LeftTrigger);
	SetPrompt(RightTrigger, bRight, Heading.RightTrigger);
	SetPrompt(PreviousTab, bSpells, FAcGamepadCrosses::ButtonKey(FAcGamepadCrosses::PreviousTab));
	SetPrompt(NextTab, bSpells, FAcGamepadCrosses::ButtonKey(FAcGamepadCrosses::NextTab));
	SetPrompt(MoreTrigger, Heading.bMoreSpells, Heading.LeftTrigger);
	More->SetVisibility(Heading.bMoreSpells ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
	Title->SetText(bSpells
		? FText::Format(NSLOCTEXT("MattekarGamepadCross", "SpellTab", "Spell Tab {0}"), FText::AsNumber(Heading.SpellTab + 1))
		: NSLOCTEXT("MattekarGamepadCross", "ItemShortcuts", "Item Shortcuts"));
}

void UAcGamepadCrossWidget::ShowAsk(const FAcGamepadCrossAsk* Ask, const FKey& HoldKey)
{
	if (!AskTitle)
	{
		return;
	}
	const bool bWaits = Ask && Ask->Note.IsEmpty() && !Ask->bHeld;
	SetShown(*AskWidth, Ask != nullptr);
	SetShown(*AskTitle, Ask != nullptr);
	SetShown(*AskNote, Ask != nullptr);
	SetPrompt(AskHold, bWaits, HoldKey);
	SetPrompt(AskCancel, bWaits, EKeys::Gamepad_FaceButton_Right);
	SetShown(*AskCancelWord, bWaits);
	if (Ask)
	{
		AskTitle->SetText(Ask->Title);
		AskNote->SetText(!Ask->Note.IsEmpty() ? Ask->Note
			: bWaits ? NSLOCTEXT("MattekarGamepadCross", "HoldAndPress", "Hold, then press the button that will cast it")
			: NSLOCTEXT("MattekarGamepadCross", "PressNow", "Press the button that will cast it"));
	}
}

void UAcGamepadCrossWidget::ShowSlot(int32 Button, bool bExists, const UAcUiItemSlot* Source, bool bLit)
{
	if (!Tiles.IsValidIndex(Button))
	{
		return;
	}
	if (Source)
	{
		Tiles[Button]->ShowItemOf(*Source);
	}
	else if (!Tiles[Button]->IsEmpty())
	{
		Tiles[Button]->ClearArt();
	}
	MarkSlot(Button, bExists, bLit);
}

void UAcGamepadCrossWidget::SetSlotArt(int32 Button, const FAcUiItemArt* Art)
{
	if (!Tiles.IsValidIndex(Button))
	{
		return;
	}
	// Whatever a bar's tile left here goes: its count, cooldown and fade.
	Tiles[Button]->ShowItemOf(*NewObject<UAcUiItemSlot>(this));
	if (Art)
	{
		Tiles[Button]->SetArt(*Art);
	}
}

void UAcGamepadCrossWidget::MarkSlot(int32 Button, bool bExists, bool bLit)
{
	if (!Tiles.IsValidIndex(Button))
	{
		return;
	}
	UAcUiItemSlot& Tile = *Tiles[Button];
	SetShown(Tile, bExists);
	SetShown(*Buttons[Button], bExists);
	Tile.SetSelected(bLit);
	Tile.SetRenderScale(FVector2D(bLit ? CrossLitScale : 1.0f));
	if (UCanvasPanelSlot* TileSlot = Cast<UCanvasPanelSlot>(Tile.Slot))
	{
		TileSlot->SetZOrder(bLit ? 1 : 0);
	}
}

void UAcGamepadCrossWidget::PlaceOnScreen(const UAcHudPanel* ActionBar)
{
	UCanvasPanelSlot* FrameSlot = Frame ? Cast<UCanvasPanelSlot>(Frame->Slot) : nullptr;
	if (!FrameSlot)
	{
		return;
	}
	// The root canvas fills the viewport; before its first paint the viewport's own size stands in.
	FVector2D View = FVector2D(Frame->GetParent()->GetCachedGeometry().GetLocalSize());
	if (View.X <= 1.0 || View.Y <= 1.0)
	{
		const float Scale = GetWorld() ? UWidgetLayoutLibrary::GetViewportScale(this) : 0.0f;
		View = Scale > 0.0f ? UWidgetLayoutLibrary::GetViewportSize(this) / Scale : AcUiHudZones::GReferenceViewport;
	}
	const FVector2D Foot = FindFoot(ActionBar, View, GetHudZoneOptions());
	FrameSlot->SetAnchors(FAnchors(0.5f, 1.0f));
	FrameSlot->SetAlignment(FVector2D(0.5, 1.0));
	FrameSlot->SetPosition(FVector2D(Foot.X, -Foot.Y));
}

FVector2D UAcGamepadCrossWidget::FindFoot(const UAcHudPanel* ActionBar, const FVector2D& View,
	const FAcUiHudZoneOptions& Options)
{
	FBox2D Bar(ForceInit);
	// A bar the player moved to the top of the screen has no room over it.
	if (ActionBar && ActionBar->IsEffectivelyShown() && ActionBar->GetFrameCanvasRect(Bar) && Bar.Min.Y > View.Y * 0.5)
	{
		return FVector2D(Bar.GetCenter().X - View.X * 0.5, View.Y - Bar.Min.Y + CrossGapAboveBar);
	}
	return AcUiHudZones::FindReservedRect(TEXT("ActionBar"), View, Bar, Options)
		? FVector2D(Bar.GetCenter().X - View.X * 0.5, View.Y - Bar.Max.Y) : FVector2D::ZeroVector;
}
