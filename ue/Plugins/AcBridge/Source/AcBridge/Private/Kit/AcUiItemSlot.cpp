#include "Kit/AcUiItemSlot.h"

#include "AcAudioDomain.h"
#include "AcTextStyle.h"
#include "AcUiPresentation.h"
#include "AcUiTextCheck.h"
#include "AcUiTheme.h"
#include "Kit/AcUiKitMetrics.h"
#include "Kit/AcUiKitStyle.h"
#include "Kit/AcUiSkinSlot.h"
#include "Kit/SAcUiItemSlot.h"
#include "MattekarCursorSubsystem.h"
#include "ac_bridge_protocol.h"

#include "Blueprint/DragDropOperation.h"
#include "Blueprint/UserWidget.h"
#include "Blueprint/WidgetLayoutLibrary.h"
#include "Engine/GameInstance.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Rendering/SlateRenderer.h"
#include "Slate/SObjectWidget.h"
#include "Slate/UMGDragDropOp.h"
#include "Types/ISlateMetaData.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "MattekarKit"

/** The UI material a desaturated slot draws its art layers through (AcItemDesaturateAssetGen generates it). */
static const TCHAR* const AcItemSlotDesaturateMaterialPath = TEXT("/Game/Mattekar/UI/M_ItemDesaturate.M_ItemDesaturate");

/** The desaturate material, loaded once (null when the asset is missing: the slot fades instead). */
static UMaterialInterface* AcItemSlotDesaturateMaterial()
{
	static TWeakObjectPtr<UMaterialInterface> Master;
	static bool bTried = false;
	if (!Master.IsValid() && !bTried)
	{
		bTried = true;
		Master = LoadObject<UMaterialInterface>(nullptr, AcItemSlotDesaturateMaterialPath);
	}
	return Master.Get();
}

/** A flat colour as the desaturate material draws a texel: toward its luminance, then shaded. */
static FLinearColor AcItemSlotDesaturateColor(const FLinearColor& Color)
{
	const float Luminance = Color.R * 0.2126f + Color.G * 0.7152f + Color.B * 0.0722f;
	const FLinearColor Grey = FMath::Lerp(Color, FLinearColor(Luminance, Luminance, Luminance, Color.A),
		AcUiKitMetrics::ItemSlotDesaturation);
	const float Shade = AcUiKitMetrics::ItemSlotDesaturatedShade;
	return FLinearColor(Grey.R * Shade, Grey.G * Shade, Grey.B * Shade, Color.A);
}

/** #8221: the colour token a cantrip mark draws in, or null for none (None, Plain). */
static const TCHAR* AcUiItemSlotLootToken(EAcUiLootTier Tier)
{
	switch (Tier)
	{
	case EAcUiLootTier::Unexamined: return TEXT("color.textMuted");
	case EAcUiLootTier::Minor: return TEXT("loot.minor");
	case EAcUiLootTier::Moderate: return TEXT("loot.moderate");
	case EAcUiLootTier::Major: return TEXT("loot.major");
	case EAcUiLootTier::Epic: return TEXT("loot.epic");
	case EAcUiLootTier::Legendary: return TEXT("loot.legendary");
	default: return nullptr;
	}
}

/** Above a hovered world object's action cursor; below a drag's (ADR 0023). */
static constexpr int32 AcUiItemSlotCursorPriority = 500;

static FSlateFontInfo AcItemSlotCountFont(bool bSkinned = false)
{
	if (bSkinned)
	{
		// #8689: ACUI slot counts are 12/13 bold (9.0 pt at 1.0x), with a drop shadow instead of an outline.
		FSlateFontInfo Font = AcTextStyle::Font(AcTextStyle::EAcTextRole::Badge, AcTextStyle::EAcTextSurface::Hud);
		Font.OutlineSettings.OutlineSize = 0;
		return Font;
	}
	FSlateFontInfo Font = AcTextStyle::Font(AcTextStyle::EAcTextRole::Badge, AcTextStyle::EAcTextSurface::Hud,
		AcUiKitMetrics::ItemSlotCountSize);
	Font.OutlineSettings.OutlineSize = 1;
	return Font;
}

/** An outlined badge face of Size (the key label's, a cooldown's seconds). */
static FSlateFontInfo AcItemSlotBadgeFont(int32 Size)
{
	FSlateFontInfo Font = AcTextStyle::Font(AcTextStyle::EAcTextRole::Badge, AcTextStyle::EAcTextSurface::Hud, Size);
	Font.OutlineSettings.OutlineSize = 1;
	return Font;
}

/** #8689: ACUI slot key label (10/12 bold -> 7.5 pt at 1.0x, no outline; backed by 80% black in SAcUiItemSlot). */
static FSlateFontInfo AcItemSlotSkinKeyFont()
{
	FSlateFontInfo Font = AcTextStyle::Font(AcTextStyle::EAcTextRole::Badge, AcTextStyle::EAcTextSurface::Hud);
	// Badge's ACUI default is 9.0 pt (12 px); key labels are 10 px (7.5 pt) in proportion to Text Scale.
	constexpr float KeyToBadgeRatio = 7.5f / 9.0f;
	Font.Size = FMath::Max(6.0f, Font.Size * KeyToBadgeRatio);
	Font.OutlineSettings.OutlineSize = 0;
	return Font;
}

UAcUiItemSlot::UAcUiItemSlot(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	// Kit controls never take the keyboard: in-world it stays with the game (ADR 0046 section 6).
	InitIsFocusable(false);
	// No plate, frame or padding: the tile paints itself (a slot at rest is its art alone).
	FSlateBrush None;
	None.DrawAs = ESlateBrushDrawType::NoDrawType;
	FButtonStyle Style = GetStyle();
	Style.SetNormal(None);
	Style.SetHovered(None);
	Style.SetPressed(None);
	Style.SetDisabled(None);
	Style.SetNormalPadding(FMargin(0.0f));
	Style.SetPressedPadding(FMargin(0.0f));
	SetStyle(Style);
}

void UAcUiItemSlot::SetTileSize(int32 InTileSize)
{
	const int32 Clamped = FMath::Clamp(InTileSize, 16, 128);
	if (TileSize != Clamped)
	{
		TileSize = Clamped;
		RebuildContent();
		RefreshCountText();
		Repaint();
	}
}

void UAcUiItemSlot::SetArtInset(int32 InArtInset)
{
	const int32 Clamped = FMath::Clamp(InArtInset, 0, TileSize / 4);
	if (ArtInset != Clamped)
	{
		ArtInset = Clamped;
		Repaint();
	}
}

void UAcUiItemSlot::SetArt(const FAcUiItemArt& InArt)
{
	Art = InArt;
	const bool bWasEmpty = bEmpty;
	bEmpty = false;
	if (bWasEmpty && bHovered)
	{
		TakeCursorLease();
	}
	Repaint();
}

void UAcUiItemSlot::ShowItemOf(const UAcUiItemSlot& Source)
{
	Art = Source.Art;
	bEmpty = Source.bEmpty;
	Count = Source.Count;
	Fullness = Source.Fullness;
	FullnessTone = Source.FullnessTone;
	CooldownRatio = Source.CooldownRatio;
	CooldownText = Source.CooldownText;
	bFavorite = Source.bFavorite;
	bProtected = Source.bProtected;
	bPending = Source.bPending;
	bDimmed = Source.bDimmed;
	bLocked = Source.bLocked;
	LootTier = Source.LootTier;
	RefreshCountText();
	Repaint();
}

void UAcUiItemSlot::ClearArt()
{
	Art = FAcUiItemArt();
	bEmpty = true;
	Count = -1;
	CountText = FText::GetEmpty();
	Fullness = -1.0f;
	CooldownRatio = 0.0f;
	CooldownText = FText::GetEmpty();
	bFavorite = false;
	bProtected = false;
	bStagedMark = false;
	StagedMarkArt = nullptr;
	LootTier = EAcUiLootTier::None;
	ReleaseCursorLease();
	Repaint();
}

void UAcUiItemSlot::SetLootTier(EAcUiLootTier InTier)
{
	if (LootTier != InTier)
	{
		LootTier = InTier;
		Repaint();
	}
}

void UAcUiItemSlot::SetKeyLabel(const FText& InKeyLabel)
{
	if (!KeyLabel.EqualTo(InKeyLabel))
	{
		KeyLabel = InKeyLabel;
		Repaint();
	}
}

void UAcUiItemSlot::SetCooldown(float Ratio, float RemainingSeconds)
{
	const float Shown = Ratio > 0.0f ? FMath::Min(Ratio, 1.0f) : 0.0f;
	const int32 Seconds = Shown > 0.0f && RemainingSeconds > 0.0f ? FMath::CeilToInt(RemainingSeconds) : 0;
	const FText Text = Seconds > 0 ? FText::AsNumber(Seconds) : FText::GetEmpty();
	if (CooldownRatio != Shown || !CooldownText.EqualTo(Text))
	{
		CooldownRatio = Shown;
		CooldownText = Text;
		Repaint();
	}
}

void UAcUiItemSlot::SetCooldownEdge(EAcUiItemSlotCooldownEdge InEdge)
{
	if (CooldownEdge != InEdge)
	{
		CooldownEdge = InEdge;
		Repaint();
	}
}

void UAcUiItemSlot::SetDesaturated(bool bInDesaturated)
{
	if (bDesaturated != bInDesaturated)
	{
		bDesaturated = bInDesaturated;
		Repaint();
	}
}

void UAcUiItemSlot::SetCooldownGreyed(bool bInGreyed)
{
	if (bCooldownGreyed != bInGreyed)
	{
		bCooldownGreyed = bInGreyed;
		Repaint();
	}
}

void UAcUiItemSlot::SetCount(int32 InCount)
{
	if (Count != InCount)
	{
		Count = InCount;
		RefreshCountText();
		Repaint();
	}
}

void UAcUiItemSlot::SetMarks(bool bInFavorite, bool bInProtected)
{
	if (bFavorite != bInFavorite || bProtected != bInProtected)
	{
		bFavorite = bInFavorite;
		bProtected = bInProtected;
		Repaint();
	}
}

void UAcUiItemSlot::SetFullness(float InRatio, EAcUiTone InTone)
{
	const float Ratio = InRatio < 0.0f ? -1.0f : FMath::Clamp(InRatio, 0.0f, 1.0f);
	if (Fullness != Ratio || FullnessTone != InTone)
	{
		Fullness = Ratio;
		FullnessTone = InTone;
		Repaint();
	}
}

void UAcUiItemSlot::SetLabel(const FText& InLabel)
{
	const bool bRowChanged = Label.IsEmpty() != InLabel.IsEmpty();
	Label = InLabel;
	if (bRowChanged || !LabelBlock.IsValid())
	{
		RebuildContent();
	}
	else
	{
		LabelBlock->SetText(Label);
	}
	Repaint();
}

void UAcUiItemSlot::SetSelected(bool bInSelected)
{
	if (bSelected != bInSelected)
	{
		bSelected = bInSelected;
		Repaint();
	}
}

void UAcUiItemSlot::SetCheckMark(EAcUiItemSlotCheck InCheck)
{
	if (Check != InCheck)
	{
		Check = InCheck;
		Repaint();
	}
}

void UAcUiItemSlot::SetOpen(bool bInOpen)
{
	if (bOpen != bInOpen)
	{
		bOpen = bInOpen;
		Repaint();
	}
}

void UAcUiItemSlot::SetPending(bool bInPending)
{
	if (bPending != bInPending)
	{
		bPending = bInPending;
		Repaint();
	}
}

void UAcUiItemSlot::SetDimmed(bool bInDimmed)
{
	if (bDimmed != bInDimmed)
	{
		bDimmed = bInDimmed;
		Repaint();
	}
}

void UAcUiItemSlot::SetStagedMark(bool bInStaged, UTexture2D* InArt)
{
	UTexture2D* const MarkArt = bInStaged ? InArt : nullptr;
	if (bStagedMark != bInStaged || StagedMarkArt != MarkArt)
	{
		bStagedMark = bInStaged;
		StagedMarkArt = MarkArt;
		Repaint();
	}
}

void UAcUiItemSlot::SetLocked(bool bInLocked)
{
	if (bLocked != bInLocked)
	{
		bLocked = bInLocked;
		Repaint();
	}
}

void UAcUiItemSlot::SetEmptyArt(UTexture2D* InEmptyArt)
{
	if (EmptyArt != InEmptyArt)
	{
		EmptyArt = InEmptyArt;
		Repaint();
	}
}

void UAcUiItemSlot::SetDropFeedback(EAcUiItemSlotDrop InDrop, UTexture2D* InDropArt)
{
	// Only a verdict about the item here takes art; the rest are the kit's own marks.
	const bool bTakesArt = InDrop == EAcUiItemSlotDrop::Accept || InDrop == EAcUiItemSlotDrop::Into ||
		InDrop == EAcUiItemSlotDrop::Reject;
	UTexture2D* const VerdictArt = bTakesArt ? InDropArt : nullptr;
	if (Drop != InDrop || DropArt != VerdictArt)
	{
		Drop = InDrop;
		DropArt = VerdictArt;
		Repaint();
	}
}

void UAcUiItemSlot::SetDragProvider(FAcUiItemSlotDragProvider InProvider)
{
	DragProvider = MoveTemp(InProvider);
	SetAllowDragDrop(DragProvider.IsBound());
}

FText UAcUiItemSlot::ShortCountText(int32 InCount, TFunctionRef<bool(const FText&)> Fits)
{
	FText Best = FText::AsNumber(InCount);
	if (InCount < 1000 || Fits(Best))
	{
		return Best;
	}
	const bool bMillions = InCount >= 1000000;
	const double Units = static_cast<double>(InCount) / (bMillions ? 1000000.0 : 1000.0);
	const FText Format = bMillions ? LOCTEXT("CountMillions", "{0}M") : LOCTEXT("CountThousands", "{0}k");
	FNumberFormattingOptions Options;
	Options.SetUseGrouping(true).SetRoundingMode(ERoundingMode::ToZero).SetMinimumFractionalDigits(0);
	// One decimal below ten of the unit ("1.2k"), none from there ("25k"); then none at all.
	for (const int32 Digits : {Units < 10.0 ? 1 : 0, 0})
	{
		Options.SetMaximumFractionalDigits(Digits);
		Best = FText::Format(Format, FText::AsNumber(Units, &Options));
		if (Fits(Best))
		{
			return Best;
		}
	}
	return Best;
}

FText UAcUiItemSlot::CountTextFor(int32 InCount, int32 InTileSize)
{
	const FSlateRenderer* Renderer = FSlateApplication::IsInitialized() ? FSlateApplication::Get().GetRenderer() : nullptr;
	if (!Renderer)
	{
		return FText::AsNumber(InCount);
	}
	const TSharedRef<FSlateFontMeasure> Measure = Renderer->GetFontMeasureService();
	const FSlateFontInfo Font = AcItemSlotCountFont();
	// The tile less the count's inset from either side and its 1 px outline each side.
	const float Room = static_cast<float>(InTileSize) - 2.0f * AcUiKitMetrics::ItemSlotCornerInset - 2.0f;
	return ShortCountText(InCount, [&Measure, &Font, Room](const FText& Text)
	{
		return Measure->Measure(Text, Font).X <= Room;
	});
}

void UAcUiItemSlot::RefreshCountText()
{
	CountText = Count >= 0 ? CountTextFor(Count, TileSize) : FText::GetEmpty();
}

TSharedRef<SWidget> UAcUiItemSlot::RebuildWidget()
{
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	SButton::FArguments Args;
	Args.OnClicked(BIND_UOBJECT_DELEGATE(FOnClicked, SlateHandleClicked))
		.OnPressed(BIND_UOBJECT_DELEGATE(FSimpleDelegate, SlateHandlePressed))
		.OnReleased(BIND_UOBJECT_DELEGATE(FSimpleDelegate, SlateHandleReleased))
		.OnHovered_UObject(this, &ThisClass::HandleSlateHovered)
		.OnUnhovered_UObject(this, &ThisClass::HandleSlateUnhovered)
		.OnSlateButtonDragDetected(BIND_UOBJECT_DELEGATE(FOnDragDetected, HandleDragDetected))
		.OnSlateButtonDrop(BIND_UOBJECT_DELEGATE(FOnDrop, HandleDrop))
		.ButtonStyle(&GetStyle())
		.ClickMethod(GetClickMethod())
		.TouchMethod(GetTouchMethod())
		.PressMethod(GetPressMethod())
		.IsFocusable(GetIsFocusable())
		.AllowDragDrop(bAllowDragDrop)
		.ContentPadding(FMargin(0.0f))
		.NormalPaddingOverride(FMargin(0.0f))
		.PressedPaddingOverride(FMargin(0.0f));
	PRAGMA_ENABLE_DEPRECATION_WARNINGS
	// Built as SNew builds a widget (#2427): only a widget Slate has marked constructed invalidates itself, and under an
	// invalidation box (the Inventory's body) a slot that did not would keep painting its last state from the cache.
	TSharedRef<SAcUiItemSlot> Slate = MakeTDecl<SAcUiItemSlot>("SAcUiItemSlot", __FILE__, __LINE__,
		RequiredArgs::MakeRequiredArgs(FPointerEventHandler::CreateUObject(this, &ThisClass::HandleSlateDoubleClicked),
			FPointerEventHandler::CreateUObject(this, &ThisClass::HandleSlateRightPressed))) <<= Args;
	MyButton = Slate;
	MySlot = Slate;
	Slate->SetOwner(this);
	// Every real click comes through the built Slate button; AddUnique keeps one binding.
	OnClicked.AddUniqueDynamic(this, &UAcUiItemSlot::HandleClicked);
	OnPressed.AddUniqueDynamic(this, &UAcUiItemSlot::HandlePressed);
	OnReleased.AddUniqueDynamic(this, &UAcUiItemSlot::HandleReleased);
	// The kit control carries its own interface cue, however late its panel adds it (#2424).
	UAcAudioDomain::BindInterfaceControlInWorld(*this);
	if (!IsTemplate() && !IsDesignTime() && !PresentationRefreshHandle.IsValid())
	{
		// Text Scale, High Contrast and a theme reload repaint the slot (AcTextStyle).
		PresentationRefreshHandle = AcTextStyle::OnPresentationRefresh().AddWeakLambda(this, [this]()
		{
			RebuildContent();
			RefreshCountText();
			Repaint();
		});
	}
	RebuildContent();
	RefreshCountText();
	Repaint();
	return Slate;
}

void UAcUiItemSlot::RebuildContent()
{
	if (!MySlot.IsValid())
	{
		return;
	}
	const float Tile = static_cast<float>(TileSize);
	TSharedRef<SBox> TileBox = SNew(SBox).WidthOverride(Tile).HeightOverride(Tile);
	LabelBlock.Reset();
	if (Label.IsEmpty())
	{
		MySlot->SetContent(TileBox);
		return;
	}
	// A row: the tile, then its label in body text, shortened on purpose where it runs long.
	LabelBlock = SNew(STextBlock)
		.Text(Label)
		.Font(AcTextStyle::Font(AcTextStyle::EAcTextRole::Body, AcTextStyle::EAcTextSurface::Hud))
		.ColorAndOpacity(FSlateColor(AcTextStyle::PaletteColor(AcTextStyle::EAcPaletteRole::Text,
			AcUiPresentation::IsHighContrast())))
		.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
		.Clipping(EWidgetClipping::ClipToBounds);
	LabelBlock->AddMetadata(MakeShared<FTagMetaData>(FName(AcUiTextCheck::ElidingTextTag)));
	MySlot->SetContent(
		SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth()[TileBox]
		+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
			.Padding(FMargin(AcUiKitMetrics::ItemSlotLabelGap, 0.0f, 0.0f, 0.0f))
		[
			LabelBlock.ToSharedRef()
		]);
}

void UAcUiItemSlot::Repaint()
{
	if (!MySlot.IsValid())
	{
		return;
	}
	const bool bHighContrast = AcUiPresentation::IsHighContrast();
	AcUiKitStyle::FItemSlotState State;
	State.bEmpty = bEmpty;
	State.bHovered = bHovered && GetIsEnabled();
	State.bSelected = bSelected;
	State.bOpen = bOpen;
	State.bPending = bPending;
	// Desaturated art draws through the kit's material; without it, the art fades as a dimmed item's. A greyed
	// cooldown draws its band through the same material (without it, the scrim shows).
	const bool bGreyBand = bCooldownGreyed && !bDesaturated && !bEmpty && CooldownRatio > 0.0f;
	UMaterialInterface* const DesaturateMaterial = (bDesaturated || bGreyBand) && !bEmpty ? AcItemSlotDesaturateMaterial() : nullptr;
	State.bDimmed = bDimmed || (bDesaturated && !bEmpty && !DesaturateMaterial);
	State.bLocked = bLocked;
	State.Check = Check;
	State.Drop = Drop;
	State.bDropArt = DropArt != nullptr;
	FAcUiItemSlotSlatePaint Paint;
	Paint.TileSize = static_cast<float>(TileSize);
	Paint.ArtInset = static_cast<float>(ArtInset);
	Paint.bEmpty = bEmpty;
	Paint.bRow = !Label.IsEmpty();
	// #8689: a grid tile under an interface skin stands on the skin's slot piece, whose pictures carry the hover, the
	// selection (and an open container's highlight) and a landing drop; the kit's wash and rings for those step aside
	// (a locked or refused one stays). For Accept, slot_drop replaces retail's accept ring; Into keeps its drop-in
	// arrow and Reject keeps its slash over the skinned slot.
	const bool bSkinned = !Paint.bRow && AcUiSkinSlot::IsShown();
	const bool bSkinAccept = bSkinned && Drop == EAcUiItemSlotDrop::Accept;
	if (bSkinned)
	{
		const bool bLands = Drop == EAcUiItemSlotDrop::Accept || Drop == EAcUiItemSlotDrop::Into;
		Paint.SkinSlot = AcUiSkinSlot::FamilyFor(bEmpty, EmptyArt != nullptr);
		Paint.bSkinHovered = State.bHovered && !bEmpty && !bPending;
		Paint.bSkinSelected = bSelected || bOpen;
		Paint.bSkinDrop = bLands;
		State.bHovered = false;
		State.bSelected = false;
		State.bOpen = false;
		if (bLands)
		{
			State.Drop = EAcUiItemSlotDrop::None;
		}
		if (bSkinAccept)
		{
			State.bDropArt = false;
		}
	}
	Paint.Colors = AcUiKitStyle::ResolveItemSlotPaint(State, bHighContrast);
	if (bSkinned && Drop == EAcUiItemSlotDrop::Into && !DropArt)
	{
		// #8689: without retail verdict art, keep the kit's drop-in chevron over slot_drop so an Into drop stays
		// distinct from Accept (RingWidth stays zero so the kit's ring does not draw over slot_drop).
		Paint.Colors.bIntoArrow = true;
		if (Paint.Colors.RingWidth <= 0.0f)
		{
			Paint.Colors.Ring = AcUiTheme::Get().Get(TEXT("color.selectionEdge"), bHighContrast);
		}
	}
	Paint.CheckSize = AcUiKitMetrics::ItemSlotCheckSize(TileSize);
	Paint.MarkSize = AcUiKitMetrics::ItemSlotMarkSize(TileSize);
	Paint.MarkDisc.DrawAs = ESlateBrushDrawType::RoundedBox;
	Paint.MarkDisc.OutlineSettings.RoundingType = ESlateBrushRoundingType::HalfHeightRadius;
	Paint.EmptyArt.DrawAs = ESlateBrushDrawType::NoDrawType;
	Paint.DropArt.DrawAs = ESlateBrushDrawType::NoDrawType;
	Paint.KeyLabel = KeyLabel;
	Paint.KeyLabelFont = bSkinned ? AcItemSlotSkinKeyFont() : AcItemSlotBadgeFont(AcUiKitMetrics::ItemSlotKeyLabelSize);
	if (DropArt && !bSkinAccept)
	{
		Paint.DropArt.SetResourceObject(DropArt);
		Paint.DropArt.ImageSize = FVector2D(TileSize, TileSize);
		Paint.DropArt.DrawAs = ESlateBrushDrawType::Image;
	}
	if (const TCHAR* const LootToken = bEmpty ? nullptr : AcUiItemSlotLootToken(LootTier))
	{
		Paint.bLootUnexamined = LootTier == EAcUiLootTier::Unexamined;
		Paint.bLootGlow = !Paint.bLootUnexamined;
		Paint.LootColor = AcUiTheme::Get().Get(LootToken, bHighContrast);
	}
	Paint.bStagedMark = bStagedMark && !bEmpty;
	Paint.StagedMarkArt.DrawAs = ESlateBrushDrawType::NoDrawType;
	if (Paint.bStagedMark && StagedMarkArt)
	{
		Paint.StagedMarkArt.SetResourceObject(StagedMarkArt);
		Paint.StagedMarkArt.ImageSize = FVector2D(TileSize, TileSize);
		Paint.StagedMarkArt.DrawAs = ESlateBrushDrawType::Image;
	}
	if (bEmpty && EmptyArt)
	{
		Paint.EmptyArt.SetResourceObject(EmptyArt);
		Paint.EmptyArt.ImageSize = FVector2D(TileSize, TileSize);
		Paint.EmptyArt.DrawAs = ESlateBrushDrawType::Image;
	}
	if (!bEmpty)
	{
		UObject* const Layers[] = {Art.Backdrop.Get(), Art.EffectMaterial
			? static_cast<UObject*>(Art.EffectMaterial.Get()) : static_cast<UObject*>(Art.Effect.Get()),
			Art.Underlay.Get(), Art.Base.Get(), Art.Overlay.Get()};
		static_assert(UE_ARRAY_COUNT(Layers) == UE_ARRAY_COUNT(Paint.Layers), "one brush per art layer");
		// Desaturated: the art itself in greys. A greyed band: the art in colour, and in greys for the band.
		FSlateBrush* const GreyBrushes = bGreyBand && DesaturateMaterial ? Paint.GreyLayers : Paint.Layers;
		for (int32 Index = 0; Index < UE_ARRAY_COUNT(Layers); ++Index)
		{
			UObject* const Colour = Layers[Index];
			if (GreyBrushes != Paint.Layers)
			{
				FSlateBrush& ColourBrush = Paint.Layers[Index];
				ColourBrush.DrawAs = Colour ? ESlateBrushDrawType::Image : ESlateBrushDrawType::NoDrawType;
				if (Colour)
				{
					ColourBrush.SetResourceObject(Colour);
					ColourBrush.ImageSize = FVector2D(TileSize, TileSize);
				}
			}
			FSlateBrush& Brush = GreyBrushes[Index];
			UObject* Layer = Colour;
			if (UTexture2D* Texture = DesaturateMaterial ? Cast<UTexture2D>(Layer) : nullptr)
			{
				// One instance per layer, kept across repaints: the layer's texture in greys.
				DesaturatedLayers.SetNum(UE_ARRAY_COUNT(Layers));
				TObjectPtr<UMaterialInstanceDynamic>& Instance = DesaturatedLayers[Index];
				if (!Instance || Instance->Parent != DesaturateMaterial)
				{
					Instance = UMaterialInstanceDynamic::Create(DesaturateMaterial, this);
					if (Instance)
					{
						Instance->SetScalarParameterValue(TEXT("Desaturation"), AcUiKitMetrics::ItemSlotDesaturation);
						Instance->SetScalarParameterValue(TEXT("Shade"), AcUiKitMetrics::ItemSlotDesaturatedShade);
					}
				}
				if (Instance)
				{
					Instance->SetTextureParameterValue(TEXT("Art"), Texture);
					Layer = Instance;
				}
			}
			else if (UMaterialInstance* Effect = DesaturateMaterial ? Cast<UMaterialInstance>(Layer) : nullptr)
			{
				// A material layer (an effect rim): a copy of it in greys, through its own Desaturation and Shade.
				DesaturatedLayers.SetNum(UE_ARRAY_COUNT(Layers));
				TObjectPtr<UMaterialInstanceDynamic>& Instance = DesaturatedLayers[Index];
				if (!Instance || Instance->Parent != Effect->Parent)
				{
					Instance = UMaterialInstanceDynamic::Create(Effect->Parent, this);
				}
				if (Instance)
				{
					Instance->CopyParameterOverrides(Effect);
					Instance->SetScalarParameterValue(TEXT("Desaturation"), AcUiKitMetrics::ItemSlotDesaturation);
					Instance->SetScalarParameterValue(TEXT("Shade"), AcUiKitMetrics::ItemSlotDesaturatedShade);
					Layer = Instance;
				}
			}
			if (Layer)
			{
				Brush.SetResourceObject(Layer);
				Brush.ImageSize = FVector2D(TileSize, TileSize);
				Brush.DrawAs = ESlateBrushDrawType::Image;
			}
			else
			{
				Brush.DrawAs = ESlateBrushDrawType::NoDrawType;
			}
		}
		Paint.bMissingBase = Art.bMissingBase && !Art.bLoadingBase;
		Paint.bLoadingBase = Art.bMissingBase && Art.bLoadingBase;
		Paint.BackdropColor = bDesaturated && DesaturateMaterial ? AcItemSlotDesaturateColor(Art.BackdropColor) : Art.BackdropColor;
		Paint.EffectScale = Art.EffectScale;
		Paint.CooldownRatio = CooldownRatio;
		Paint.bCooldownFromTop = CooldownEdge == EAcUiItemSlotCooldownEdge::Top;
		Paint.bCooldownGreyed = bGreyBand && DesaturateMaterial;
		Paint.GreyBackdropColor = Paint.bCooldownGreyed ? AcItemSlotDesaturateColor(Art.BackdropColor) : FLinearColor::Transparent;
		Paint.CooldownText = CooldownText;
		Paint.CooldownFont = AcItemSlotBadgeFont(AcUiKitMetrics::ItemSlotCooldownSize);
		Paint.CooldownFont.OutlineSettings.OutlineColor = Paint.Colors.Keyline;
		Paint.CountText = CountText;
		Paint.Count = Count;
		Paint.CountFont = AcItemSlotCountFont(bSkinned);
		Paint.CountFont.OutlineSettings.OutlineColor = Paint.Colors.Keyline;
		Paint.MissingFont = AcTextStyle::Font(AcTextStyle::EAcTextRole::Body, AcTextStyle::EAcTextSurface::Hud,
			FMath::Max(12, TileSize / 2));
		Paint.bFavorite = bFavorite;
		Paint.bProtected = bProtected;
		Paint.Fullness = Fullness;
		Paint.FullnessFill = AcUiKitStyle::ToneColor(FullnessTone, bHighContrast);
		Paint.FullnessTrack = AcUiTheme::Get().Get(TEXT("control.trackFill"), bHighContrast);
	}
	if (LabelBlock.IsValid())
	{
		LabelBlock->SetColorAndOpacity(FSlateColor(AcTextStyle::PaletteColor(AcTextStyle::EAcPaletteRole::Text,
			bHighContrast)));
	}
	const TSharedPtr<SWidget> Target = RepaintThrough.IsValid() ? RepaintThrough->GetCachedWidget() : nullptr;
	MySlot->SetPaint(Paint, Target.Get());
}

void UAcUiItemSlot::TakeCursorLease()
{
	ReleaseCursorLease();
	UWorld* World = GetWorld();
	UGameInstance* GameInstance = World ? World->GetGameInstance() : nullptr;
	UMattekarCursorSubsystem* CursorSystem = GameInstance ? GameInstance->GetSubsystem<UMattekarCursorSubsystem>() : nullptr;
	if (!CursorSystem)
	{
		return;
	}
	if (CursorLeaseOwner.IsNone())
	{
		static uint64 NextLeaseId = 0u;
		check(IsInGameThread());
		CursorLeaseOwner = FName(*FString::Printf(TEXT("cursor.item_slot.%llu"), ++NextLeaseId));
	}
	CursorLeaseSubsystem = CursorSystem;
	CursorSystem->SetRoleLease(CursorLeaseOwner, AC_CURSOR_ROLE_ACTION, AcUiItemSlotCursorPriority);
	CursorSystem->SetVisibilityLease(CursorLeaseOwner, true, AcUiItemSlotCursorPriority);
}

void UAcUiItemSlot::ReleaseCursorLease()
{
	if (UMattekarCursorSubsystem* CursorSystem = CursorLeaseSubsystem.Get())
	{
		CursorSystem->ClearVisibilityLease(CursorLeaseOwner);
		CursorSystem->ClearRoleLease(CursorLeaseOwner);
	}
	CursorLeaseSubsystem.Reset();
}

void UAcUiItemSlot::HandleClicked()
{
	if (bEmpty)
	{
		return;
	}
	// A copy: a handler may rebind the slot (a pooled slot given another item mid-click).
	const FAcUiPayload Clicked = Payload;
	SlotClicked.Broadcast(*this, Clicked);
}

void UAcUiItemSlot::HandleSlateHovered()
{
	SlateHandleHovered();
	bHovered = true;
	if (!bEmpty)
	{
		TakeCursorLease();
	}
	Repaint();
	const FAcUiPayload Hovered = Payload;
	SlotHovered.Broadcast(*this, Hovered);
}

void UAcUiItemSlot::HandlePressed()
{
	bPressed = true;
	// SButton repaints itself on a press or release; with a repaint target (SetRepaintThrough) the target repaints in
	// the same frame, which takes the slot's own repaint with it.
	if (RepaintThrough.IsValid())
	{
		Repaint();
	}
}

void UAcUiItemSlot::HandleReleased()
{
	bPressed = false;
	if (!bHovered)
	{
		ReleaseCursorLease();
	}
	if (RepaintThrough.IsValid())
	{
		Repaint();
	}
}

void UAcUiItemSlot::HandleSlateUnhovered()
{
	SlateHandleUnhovered();
	bHovered = false;
	// A held slot keeps its cursor until release. A quick drag can leave the slot before the drag
	// starts, and the drag's lease takes over when it begins (SButton releases on the capture loss that
	// follows OnDragDetected), so there is no frame with neither lease (#1953).
	if (!bPressed)
	{
		ReleaseCursorLease();
	}
	Repaint();
	const FAcUiPayload Unhovered = Payload;
	SlotUnhovered.Broadcast(*this, Unhovered);
}

FReply UAcUiItemSlot::HandleSlateDoubleClicked(const FGeometry& Geometry, const FPointerEvent& Event)
{
	(void)Geometry;
	(void)Event;
	if (bEmpty || !SlotDoubleClicked.IsBound())
	{
		return FReply::Unhandled();
	}
	const FAcUiPayload Clicked = Payload;
	SlotDoubleClicked.Broadcast(*this, Clicked);
	return FReply::Handled();
}

FReply UAcUiItemSlot::HandleSlateRightPressed(const FGeometry& Geometry, const FPointerEvent& Event)
{
	(void)Geometry;
	if (bEmpty || !SlotRightPressed.IsBound())
	{
		return FReply::Unhandled();
	}
	const FAcUiPayload Pressed = Payload;
	SlotRightPressed.Broadcast(*this, Pressed, Event.GetScreenSpacePosition());
	return FReply::Handled();
}

FReply UAcUiItemSlot::HandleDragDetected(const FGeometry& Geometry, const FPointerEvent& Event)
{
	if (bEmpty || !DragProvider.IsBound())
	{
		return FReply::Unhandled();
	}
	// The drag belongs to the user widget the slot is built in (its cancellation reaches it).
	UUserWidget* Source = GetTypedOuter<UUserWidget>();
	const TSharedPtr<SObjectWidget> SourceWidget = Source
		? StaticCastSharedPtr<SObjectWidget>(Source->GetCachedWidget()) : nullptr;
	if (!SourceWidget.IsValid())
	{
		return FReply::Unhandled();
	}
	UDragDropOperation* Operation = DragProvider.Execute(*this, Event);
	if (!Operation)
	{
		return FReply::Unhandled();
	}
	const TSharedRef<FUMGDragDropOp> DragDrop = FUMGDragDropOp::New(Operation, Event.GetPointerIndex(),
		Event.GetScreenSpacePosition(), Geometry.GetAbsolutePosition(), UWidgetLayoutLibrary::GetViewportScale(Source),
		SourceWidget);
	return FReply::Handled().BeginDragDrop(DragDrop);
}

FReply UAcUiItemSlot::HandleDrop(const FGeometry& Geometry, const FDragDropEvent& Event)
{
	(void)Geometry;
	const TSharedPtr<FUMGDragDropOp> DragDrop = Event.GetOperationAs<FUMGDragDropOp>();
	return DeliverDrop(DragDrop.IsValid() ? DragDrop->GetOperation() : nullptr, Event.GetScreenSpacePosition())
		? FReply::Handled() : FReply::Unhandled();
}

bool UAcUiItemSlot::DeliverDrop(UDragDropOperation* Operation, const FVector2D& ScreenPosition)
{
	return DropHandler.IsBound() && DropHandler.Execute(*this, Operation, ScreenPosition);
}

void UAcUiItemSlot::SynchronizeProperties()
{
	Super::SynchronizeProperties();
	// A designer edit to the tile, the inset or the label reaches a built slot here.
	RebuildContent();
	RefreshCountText();
	Repaint();
}

void UAcUiItemSlot::ReleaseSlateResources(bool bReleaseChildren)
{
	ReleaseCursorLease();
	bHovered = false;
	bPressed = false;
	Super::ReleaseSlateResources(bReleaseChildren);
	MySlot.Reset();
	LabelBlock.Reset();
}

void UAcUiItemSlot::BeginDestroy()
{
	ReleaseCursorLease();
	Super::BeginDestroy();
}

#if WITH_EDITOR
const FText UAcUiItemSlot::GetPaletteCategory()
{
	return LOCTEXT("MattekarPaletteCategory", "Mattekar");
}
#endif

#undef LOCTEXT_NAMESPACE
