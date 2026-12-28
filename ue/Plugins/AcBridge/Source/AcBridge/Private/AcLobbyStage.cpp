#include "AcLobbyStage.h"

#include "AcCharacterFigureTurn.h"
#include "AcCharacterScreenScrim.h"
#include "AcCharacterScreenStyle.h"
#include "AcPreWorldScreenInternal.h"
#include "AcProjectLinks.h"
#include "AcTextStyle.h"
#include "AcUiBrandImage.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/Image.h"
#include "Components/Overlay.h"
#include "Components/OverlaySlot.h"
#include "Components/ScaleBox.h"
#include "Components/ScaleBoxSlot.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Styling/SlateBrush.h"

/** How dark the place is behind Play's parts, and behind another page's panel. */
static constexpr float PlayShade = 0.14f;
static constexpr float PagesShade = 0.72f;
/** The gap under the tabs, and between them and what is beside them. */
static constexpr float TabsGap = 14.0f;
static constexpr float BesideTabs = 40.0f;
/** The game's name over the place, at its widest, and its emblem; the emblem in the corner. */
static constexpr float TitleWidest = 760.0f;
static constexpr float TitleEmblemSize = 170.0f;
static constexpr float CornerEmblemSize = 46.0f;
/** How long quiet news stays before the server's line comes back. */
static constexpr float QuietStatusSeconds = 5.0f;

static UOverlaySlot* AcLobbyStageAdd(UOverlay& Layer, UWidget& Widget, EHorizontalAlignment Across, EVerticalAlignment Down)
{
	UOverlaySlot* Slot = Layer.AddChildToOverlay(&Widget);
	Slot->SetHorizontalAlignment(Across);
	Slot->SetVerticalAlignment(Down);
	return Slot;
}

static void AcLobbyStageScrim(UWidgetTree& Tree, UOverlay& Layer, const TCHAR* Name, EAcCharacterScreenEdge Edge,
	float Height, float Strength)
{
	USizeBox* Box = Tree.ConstructWidget<USizeBox>(USizeBox::StaticClass(), FName(FString(Name) + TEXT("Height")));
	Box->SetHeightOverride(Height);
	Box->SetContent(AcCharacterScreenStyle::MakeScrim(Tree, Name, Edge, Strength));
	Box->SetVisibility(ESlateVisibility::HitTestInvisible);
	AcLobbyStageAdd(Layer, *Box, HAlign_Fill, Edge == EAcCharacterScreenEdge::Top ? VAlign_Top : VAlign_Bottom);
}

/** The full-colour emblem set straight on the dark: a soft shade under it stands in for a plate. Null without its file. */
static UWidget* AcLobbyStageEmblem(UWidgetTree& Tree, const TCHAR* Name, float Size, float Shade)
{
	FSlateBrush Brush;
	if (!AcUiBrandImage::MakeEmblemBrush(AcUiBrandImage::BrandDirectory(), Size, Brush))
	{
		return nullptr;
	}
	UImage* Emblem = Tree.ConstructWidget<UImage>(UImage::StaticClass(), Name);
	Emblem->SetBrush(Brush);
	Emblem->SetVisibility(ESlateVisibility::HitTestInvisible);
	return AcCharacterScreenStyle::ShadeBehind(Tree, *Emblem, Shade, EAcCharacterScreenEdge::Halo);
}

void UAcLobbyStage::Build(UWidgetTree& InTree, UOverlay& Frame)
{
	Tree = &InTree;
	const auto MakeColumn = [&InTree](const TCHAR* Name)
	{
		return InTree.ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), Name);
	};
	const auto MakeBox = [&InTree](const TCHAR* Name, UWidget& Content)
	{
		USizeBox* Box = InTree.ConstructWidget<USizeBox>(USizeBox::StaticClass(), Name);
		Box->SetContent(&Content);
		return Box;
	};
	// Shrinks what a small view at a large text size has no room for.
	const auto MakeFit = [this, &InTree](const TCHAR* Name, UWidget& Content, EVerticalAlignment Vertical)
	{
		UScaleBox* Fit = InTree.ConstructWidget<UScaleBox>(UScaleBox::StaticClass(), Name);
		Fit->SetStretch(EStretch::ScaleToFit);
		Fit->SetStretchDirection(EStretchDirection::DownOnly);
		UScaleBoxSlot* FitSlot = CastChecked<UScaleBoxSlot>(Fit->SetContent(&Content));
		FitSlot->SetHorizontalAlignment(HAlign_Center);
		FitSlot->SetVerticalAlignment(Vertical);
		AcLobbyStageAdd(*Layer, *Fit, HAlign_Fill, VAlign_Fill);
		return Fit;
	};
	DarkStage = AcCharacterScreenStyle::MakeScrim(InTree, TEXT("LobbyDarkStage"), EAcCharacterScreenEdge::Stage, 1.0f);
	AcLobbyStageAdd(Frame, *DarkStage, HAlign_Fill, VAlign_Fill);
	Layer = InTree.ConstructWidget<UOverlay>(UOverlay::StaticClass(), TEXT("LobbyStage"));
	Layer->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	AcLobbyStageAdd(Frame, *Layer, HAlign_Fill, VAlign_Fill);

	Dim = InTree.ConstructWidget<UBorder>(UBorder::StaticClass(), TEXT("LobbyStageDim"));
	Dim->SetVisibility(ESlateVisibility::HitTestInvisible);
	AcLobbyStageAdd(*Layer, *Dim, HAlign_Fill, VAlign_Fill);
	AcLobbyStageScrim(InTree, *Layer, TEXT("LobbyTopScrim"), EAcCharacterScreenEdge::Top, 150.0f, 0.5f);
	AcLobbyStageScrim(InTree, *Layer, TEXT("LobbyBottomScrim"), EAcCharacterScreenEdge::Bottom, 450.0f, 0.88f);

	BuildCorner();
	TitleColumn = MakeColumn(TEXT("LobbyStageTitleColumn"));
	if (UWidget* Emblem = AcLobbyStageEmblem(InTree, TEXT("LobbyStageTitleEmblem"), TitleEmblemSize, 0.22f))
	{
		UVerticalBoxSlot* EmblemSlot = TitleColumn->AddChildToVerticalBox(Emblem);
		EmblemSlot->SetHorizontalAlignment(HAlign_Center);
		EmblemSlot->SetPadding(FMargin(0.0f, 0.0f, 0.0f, 10.0f));
	}
	// A place behind it may be bright just there (SetPlaceShare). Elliptical Halo eases smoothly with no box edge.
	static constexpr float TitleShade = 0.46f;
	UWidget* Shaded = AcCharacterScreenStyle::ShadeBehind(InTree, *TitleColumn, TitleShade, EAcCharacterScreenEdge::Halo);
	CastChecked<UOverlaySlot>(TitleColumn->Slot)->SetHorizontalAlignment(HAlign_Fill);
	TitleBack = CastChecked<UOverlay>(Shaded)->GetChildAt(0);
	TitleBack->SetRenderOpacity(0.0f);
	TitleWidth = MakeBox(TEXT("LobbyStageTitleWidth"), *Shaded);
	Title = MakeFit(TEXT("LobbyStageTitle"), *TitleWidth, VAlign_Center);
	Title->SetVisibility(ESlateVisibility::HitTestInvisible);

	PagesPanel = AcCharacterScreenStyle::MakePanel(InTree, TEXT("LobbyStagePages"));
	PagesBox = MakeBox(TEXT("LobbyStagePagesBox"), *PagesPanel);
	AcLobbyStageAdd(*Layer, *PagesBox, HAlign_Left, VAlign_Fill);

	ListColumn = MakeColumn(TEXT("LobbyStageListColumn"));
	UBorder* ListPanel = AcCharacterScreenStyle::MakePanel(InTree, TEXT("LobbyStageListPanel"));
	ListPanel->SetContent(ListColumn);
	ListBox = MakeBox(TEXT("LobbyStageList"), *ListPanel);
	AcLobbyStageAdd(*Layer, *ListBox, HAlign_Right, VAlign_Top);

	CentreColumn = MakeColumn(TEXT("LobbyStageCentreColumn"));
	CentreBox = MakeBox(TEXT("LobbyStageCentre"), *CentreColumn);
	CentreFit = MakeFit(TEXT("LobbyStageCentreFit"), *CentreBox, VAlign_Bottom);
	CentreFit->SetVisibility(ESlateVisibility::SelfHitTestInvisible);

	UtilityColumn = MakeColumn(TEXT("LobbyStageUtilities"));
	AcLobbyStageAdd(*Layer, *UtilityColumn, HAlign_Left, VAlign_Bottom);
	PagesStatus = AcTextStyle::MakeText(Tree, TEXT("LobbyStagePagesStatus"), FText(), AcTextStyle::EAcTextRole::Body,
		AcCharacterScreenStyle::BodySize);
	PagesStatus->SetAutoWrapText(true);
	PagesStatus->SetVisibility(ESlateVisibility::HitTestInvisible);
	AcCharacterScreenStyle::ShadeOverScene(*PagesStatus);
	AcLobbyStageAdd(*Layer, *PagesStatus, HAlign_Fill, VAlign_Bottom);

	TabsSlot = MakeColumn(TEXT("LobbyStageTabs"));
	TabsSlot->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	// Filled, its content centred in it: a centred overlay slot would move by its margins whole.
	AcLobbyStageAdd(*Layer, *TabsSlot, HAlign_Fill, VAlign_Top);

	Links = NewObject<UAcProjectLinks>(this);
	Links->Build(InTree, *Layer, TEXT("Lobby"));
	UHorizontalBox* StampRow = InTree.ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), TEXT("LobbyStageStampRow"));
	StampRow->SetVisibility(ESlateVisibility::HitTestInvisible);
	BuildStamp = AcPreWorldScreenPrivate::AddBuildStamp(InTree, *StampRow, TEXT("LobbyStageBuildStamp"));
	AcCharacterScreenStyle::ShadeOverScene(*BuildStamp);
	AcLobbyStageAdd(*Layer, *StampRow, HAlign_Right, VAlign_Bottom);
}

void UAcLobbyStage::BuildCorner()
{
	using namespace AcTextStyle;
	Corner = Tree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), TEXT("LobbyStageCorner"));
	Corner->SetVisibility(ESlateVisibility::HitTestInvisible);
	if (UWidget* Emblem = AcLobbyStageEmblem(*Tree, TEXT("LobbyStageCornerEmblem"), CornerEmblemSize, 0.16f))
	{
		UHorizontalBoxSlot* EmblemSlot = Corner->AddChildToHorizontalBox(Emblem);
		EmblemSlot->SetVerticalAlignment(VAlign_Center);
		EmblemSlot->SetPadding(FMargin(0.0f, 0.0f, 12.0f, 0.0f));
	}
	CornerWords = Tree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("LobbyStageCornerWords"));
	CornerKicker = MakeText(Tree, TEXT("LobbyStageCornerKicker"), FText::AsCultureInvariant(TEXT("PROJECT")),
		EAcTextRole::Brand, 9);
	RegisterTextColor(CornerKicker, EAcPaletteRole::Negative);
	UTextBlock* Wordmark = MakeText(Tree, TEXT("LobbyStageCornerWordmark"), FText::AsCultureInvariant(TEXT("MATTEKAR")),
		EAcTextRole::Brand, 23);
	for (UTextBlock* Text : {CornerKicker.Get(), Wordmark})
	{
		AcCharacterScreenStyle::ShadeOverScene(*Text);
		CornerWords->AddChildToVerticalBox(Text)->SetHorizontalAlignment(HAlign_Left);
	}
	Corner->AddChildToHorizontalBox(CornerWords)->SetVerticalAlignment(VAlign_Center);
	AcLobbyStageAdd(*Layer, *Corner, HAlign_Left, VAlign_Top);
	PaintCorner();
	OnPresentationRefresh().AddWeakLambda(this, [this]() { PaintCorner(); });
}

void UAcLobbyStage::PaintCorner()
{
	// Tracked as the large one's (UAcLobbyScreen::PaintCodexSurfaces); a restyle from the role takes it off.
	FSlateFontInfo Font = CornerKicker->GetFont();
	Font.LetterSpacing = 300;
	CornerKicker->SetFont(Font);
}

void UAcLobbyStage::PlaceLine(UVerticalBox& Column, UTextBlock& InServer, UWidget& InStatusBlock, UTextBlock& InStatusHeadline)
{
	ServerLine = &InServer;
	StatusBlock = &InStatusBlock;
	StatusLine = &InStatusHeadline;
	UOverlay* Place = Tree->ConstructWidget<UOverlay>(UOverlay::StaticClass(), TEXT("LobbyStageLine"));
	Place->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	InServer.SetJustification(ETextJustify::Center);
	InServer.SetVisibility(ESlateVisibility::HitTestInvisible);
	AcCharacterScreenStyle::ShadeOverScene(InServer);
	AcLobbyStageAdd(*Place, InServer, HAlign_Fill, VAlign_Center);
	AcLobbyStageAdd(*Place, InStatusBlock, HAlign_Fill, VAlign_Center);
	Column.AddChildToVerticalBox(Place)->SetPadding(FMargin(0.0f, 2.0f, 0.0f, 0.0f));
}

void UAcLobbyStage::PresentStatus(const FAcLobbyStatusMessage& InStatus, bool bInQuiet)
{
	if (InStatus != Status)
	{
		Status = InStatus;
		StatusAge = 0.0f;
		PagesStatus->SetText(Status.ToFlatText());
	}
	bStatusQuiet = bInQuiet;
}

bool UAcLobbyStage::IsOverPanels(const FVector2D& ScreenPosition, bool bStatusHasPanel) const
{
	const UWidget* StatusPanel = bStatusHasPanel && GetStatusOpacity() > 0.0f ? StatusBlock.Get() : nullptr;
	return FAcCharacterFigureTurn::IsOverAny({ListBox.Get(), PagesBox.Get(), StatusPanel}, ScreenPosition);
}

float UAcLobbyStage::GetStatusOpacity() const
{
	return StatusBlock ? StatusBlock->GetRenderOpacity() : 0.0f;
}

void UAcLobbyStage::SetGround(float Opacity)
{
	DarkStage->SetRenderOpacity(Opacity);
}

void UAcLobbyStage::SetPlaceShare(float Share)
{
	TitleBack->SetRenderOpacity(Share);
}

void UAcLobbyStage::ShowPlay(bool bPlay, bool bHasServers)
{
	if (bPlay && !bPlayShown)
	{
		PlayArrival = 0.0f;
	}
	bPlayShown = bPlay;
	const auto Show = [](UWidget& Widget, bool bShown)
	{
		const ESlateVisibility Wanted = bShown ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed;
		if (Widget.GetVisibility() != Wanted)
		{
			Widget.SetVisibility(Wanted);
		}
	};
	Show(*ListBox, bPlay && bHasServers);
	Show(*CentreBox, bPlay);
	Show(*PagesBox, !bPlay);
}

void UAcLobbyStage::Fit(const FVector2D& ViewSize)
{
	if (ViewSize.X <= 1.0)
	{
		return;
	}
	if (!bFitted)
	{
		// The first frame drawn is placed by real sizes: a width set may change a height, and that the place of another.
		bFitted = true;
		for (int32 Pass = 0; Pass < 2; ++Pass)
		{
			Layer->ForceLayoutPrepass();
			PlaceParts(ViewSize);
		}
		Layer->ForceLayoutPrepass();
	}
	PlaceParts(ViewSize);
}

void UAcLobbyStage::PlaceParts(const FVector2D& ViewSize)
{
	using namespace AcCharacterScreenStyle;
	FittedView = ViewSize;
	const FVector2D Utilities(UtilityColumn->GetDesiredSize());
	const FColumns Columns = FindColumns(ViewSize, Utilities);
	const float Edge = Columns.Edge;
	const float Centre = Columns.Centre;
	const float Width = static_cast<float>(ViewSize.X);
	const float Height = static_cast<float>(ViewSize.Y);
	const float ListLeft = Width - Edge - Columns.PanelWidth;
	FigureFraction = Centre / Width;
	const auto Place = [](UWidget& Widget, const FMargin& Padding)
	{
		CastChecked<UOverlaySlot>(Widget.Slot)->SetPadding(Padding);
	};

	// The tabs, the name, Play and the figure stand on one axis, on every page, so changing page moves none of them.
	// With no room for them there they take the whole width instead.
	const FVector2D TabsSize(TabsSlot->GetDesiredSize());
	const float TabsCentre = Columns.bLifted ? Width * 0.5f : Centre;
	const float TabsHalf = FMath::Min(static_cast<float>(TabsSize.X) * 0.5f, TabsCentre - Edge);
	const float TabsTop = Edge * 0.6f;
	const float UnderTabs = TabsTop + static_cast<float>(TabsSize.Y) + TabsGap;
	Place(*TabsSlot, FMargin(Edge, TabsTop, FMath::Max(Edge, Width - 2.0f * TabsCentre + Edge), 0.0f));
	const bool bTabsMeetList = TabsCentre + TabsHalf + BesideTabs > ListLeft;
	ListBox->SetWidthOverride(Columns.PanelWidth);
	Links->Place(Edge, *BuildStamp);
	// Clear of Mattekar's own links in the corner under it.
	const float LinksClearance = Links->FindClearance(Edge, *BuildStamp);
	Place(*ListBox, FMargin(0.0f, bTabsMeetList ? UnderTabs : Edge, Edge, LinksClearance));

	// The corner's name gives up its words, then itself, to the tabs.
	const float CornerRoom = TabsCentre - TabsHalf - BesideTabs - Edge;
	CornerWords->SetVisibility(CornerRoom >= CornerEmblemSize + 12.0f + static_cast<float>(CornerWords->GetDesiredSize().X)
		|| CornerWords->GetDesiredSize().X <= 0.0 ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Hidden);
	bCornerFits = CornerRoom >= CornerEmblemSize;
	Place(*Corner, FMargin(Edge, Edge * 0.45f, 0.0f, 0.0f));

	const float Bottom = Columns.bLifted ? Edge + static_cast<float>(Utilities.Y) + GroupGap : Edge;
	Place(*UtilityColumn, FMargin(Edge, 0.0f, 0.0f, Edge));
	Place(*BuildStamp->GetParent(), FMargin(0.0f, 0.0f, Edge, StampFootFor(Edge)));
	CentreWidth = Columns.CentreWidth;
	StatusScrollMaxHeight = FMath::Clamp(Height * 0.22f, 110.0f, 220.0f);
	CentreBox->SetWidthOverride(Columns.CentreWidth);
	const auto Around = [Centre, Width](float Wide, float Top, float Foot)
	{
		return FMargin(Centre - Wide * 0.5f, Top, Width - Centre - Wide * 0.5f, Foot);
	};
	Place(*CentreFit, Around(Columns.CentreWidth, UnderTabs, Bottom));
	const float CurrentCentreH = static_cast<float>(CentreBox->GetDesiredSize().Y);
	const float StatusExtra = StatusBlock && ServerLine && StatusBlock->GetVisibility() != ESlateVisibility::Collapsed
		? FMath::Max(0.0f, static_cast<float>(StatusBlock->GetDesiredSize().Y - ServerLine->GetDesiredSize().Y))
		: 0.0f;
	const float CurrentFoot = FMath::Min(CurrentCentreH + Bottom, Height - UnderTabs);
	const float RestingFoot = FMath::Min(FMath::Max(0.0f, CurrentCentreH - StatusExtra) + Bottom, Height - UnderTabs);
	if (bPlayShown)
	{
		// Another page keeps it, so the figure behind it stays where it is; a status message uses the gap first.
		FootCover = RestingFoot / Height;
	}

	const float TitleWide = FMath::Min(TitleWidest, 2.0f * FMath::Min(Centre, ListLeft - Centre) - Edge);
	TitleWidth->SetWidthOverride(TitleWide);
	// Let status messages use the empty gap under the tagline first; lift the logo only once that gap is used up (#9910).
	const float RestBottom = RestingFoot + GroupGap;
	const float NeededBottom = CurrentFoot + GroupGap;
	const float TitleH = static_cast<float>(TitleWidth->GetDesiredSize().Y);
	const float ShiftBottom = 2.0f * NeededBottom - FMath::Max(0.0f, Height - UnderTabs - TitleH);
	const float TitleFoot = FMath::Max(RestBottom, FMath::Min(NeededBottom, ShiftBottom));
	Place(*Title, Around(TitleWide, UnderTabs, TitleFoot));

	const float PagesWide = FMath::Min(1320.0f, Width - Edge * 2.0f);
	PagesBox->SetWidthOverride(PagesWide);
	Place(*PagesBox, FMargin(FMath::Clamp(Centre - PagesWide * 0.5f, Edge, Width - Edge - PagesWide), UnderTabs, 0.0f,
		FMath::Max(Edge + static_cast<float>(Utilities.Y) + GroupGap, LinksClearance)));
	Place(*PagesStatus, FMargin(Edge + static_cast<float>(Utilities.X) + 20.0f, 0.0f,
		Edge + static_cast<float>(Links->GetRow().GetDesiredSize().X) + 20.0f, Edge + 8.0f));
}

float UAcLobbyStage::GetHeadCover() const
{
	/** Same headroom rule as UAcCharacterSelectStage::GetHeadCover so the camera matches across screens (#9909). */
	static constexpr float HighHair = 0.08f;
	if (FittedView.Y <= 1.0)
	{
		return 0.0f;
	}
	const float Head = AcCharacterScreenStyle::HeadClear + static_cast<float>((TabsSlot->GetDesiredSize().Y +
		CastChecked<UOverlaySlot>(TabsSlot->Slot)->GetPadding().Top) / FittedView.Y);
	return FMath::Max(0.0f, Head - HighHair * FMath::Max(0.0f, 1.0f - FootCover - Head));
}

void UAcLobbyStage::Tick(float DeltaSeconds)
{
	using namespace AcCharacterScreenStyle;
	const auto Ease = [](float Alpha) { return FMath::InterpEaseOut(0.0f, 1.0f, Alpha, 2.0f); };
	const auto Follow = [DeltaSeconds](float& Value, bool bOn, float Seconds)
	{
		Value = FMath::FInterpConstantTo(Value, bOn ? 1.0f : 0.0f, DeltaSeconds, 1.0f / Seconds);
	};
	Follow(Arrival, true, InterfaceFadeSeconds);
	Follow(PlayArrival, true, InterfaceFadeSeconds);
	Follow(PageShade, !bPlayShown, InterfaceFadeSeconds);
	const bool bTitle = Look == EAcLobbyStageLook::Place && bPlayShown;
	Follow(TitleLight, bTitle, InterfaceFadeSeconds);
	if (!bPlayShown)
	{
		// Another page's panel comes at once, and would show it through.
		TitleLight = 0.0f;
	}
	Follow(CornerLight, Look.IsSet() && !bTitle && bCornerFits, InterfaceFadeSeconds);

	StatusAge += DeltaSeconds;
	const bool bStatus = !Status.IsEmpty() && !(bStatusQuiet && StatusAge > QuietStatusSeconds);
	Follow(StatusLight, bStatus, bStatus ? ChangeFadeSeconds : InterfaceFadeSeconds);
	if (StatusBlock)
	{
		// Gone, it takes no room; there, interactive buttons and scrolling remain reachable.
		StatusBlock->SetVisibility(StatusLight > 0.0f ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
		// One goes before the other comes: they stand in the same place.
		StatusBlock->SetRenderOpacity(FMath::Max(0.0f, StatusLight * 2.0f - 1.0f));
		ServerLine->SetRenderOpacity(FMath::Max(0.0f, 1.0f - StatusLight * 2.0f));
	}
	PagesStatus->SetVisibility(!bPlayShown && StatusLight > 0.0f ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
	PagesStatus->SetRenderOpacity(StatusLight);

	Layer->SetRenderOpacity(FMath::Lerp(0.4f, 1.0f, Ease(Arrival)) * GetPresence());
	ListBox->SetRenderOpacity(Ease(PlayArrival));
	CentreBox->SetRenderOpacity(Ease(PlayArrival));
	Title->SetRenderOpacity(Ease(TitleLight));
	Corner->SetRenderOpacity(Ease(CornerLight));
	Dim->SetBrushColor(FLinearColor(0.0f, 0.0f, 0.0f, FMath::Lerp(PlayShade, PagesShade, Ease(PageShade))));
}

float UAcLobbyStage::GetPresence() const
{
	return 1.0f - FMath::SmoothStep(0.0f, 1.0f, Leaving);
}

bool UAcLobbyStage::TickLeaving(float DeltaSeconds)
{
	Leaving = FMath::Min(1.0f, Leaving + DeltaSeconds / AcCharacterScreenStyle::InterfaceFadeSeconds);
	Tick(DeltaSeconds);
	return Leaving >= 1.0f;
}
