// Shared pre-world widget helpers split out of AcPreWorldScreen.cpp so the screen core and the
// character-creation TU share one definition. Pure code motion -- behavior is unchanged.

#include "AcPreWorldScreenInternal.h"

#include "AcPreWorldScreen.h"

#include "AcPreWorldArt.h"
#include "AcAudioDomain.h"
#include "AcBridgeSubsystem.h"
#include "AcPreWorldDomain.h"
#include "AcPreWorldModel.h"
#include "AcPreWorldPresentationPolicy.h"
#include "AcTextStyle.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/EditableTextBox.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/Image.h"
#include "Components/Overlay.h"
#include "Components/OverlaySlot.h"
#include "Components/ScrollBox.h"
#include "Components/SafeZone.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Engine/GameInstance.h"
#include "Engine/Texture2D.h"
#include "Input/Reply.h"
#include "Kismet/GameplayStatics.h"
#include "Engine/TextureRenderTarget2D.h"
#include "MattekarSettingsSubsystem.h"
#include "Kit/AcUiButton.h"

namespace AcPreWorldScreenPrivate
{
	using EAcTextRole = AcTextStyle::EAcTextRole;

	/** Plain body text; the styled roles live in AcTextStyle. */
	UTextBlock* MakePreWorldText(
		UWidgetTree* Tree, FName Name, const FText& Text, int32 Size)
	{
		return AcTextStyle::MakeText(
			Tree, Name, Text, EAcTextRole::Body, Size);
	}

	void SetPreWorldAccessibleText(
		UWidget* Widget, const FText& Text)
	{
#if WITH_ACCESSIBILITY
		if (Widget != nullptr)
		{
			Widget->TakeWidget()->SetAccessibleBehavior(
				EAccessibleBehavior::Custom,
				TAttribute<FText>(Text));
		}
#else
		(void)Widget;
		(void)Text;
#endif
	}

	UTexture2D* LoadArtTexture(
		UAcPreWorldArtSubsystem* Art, const FAcPreWorldArtAsset& Asset)
	{
		return Art ? Art->ResolveTexture(Asset) : nullptr;
	}

	bool ApplyArtTexture(
		UImage* Image, UAcPreWorldArtSubsystem* Art,
		const FAcPreWorldArtAsset& Asset)
	{
		UTexture2D* Texture = LoadArtTexture(Art, Asset);
		if (Image == nullptr)
		{
			return false;
		}
		Image->SetBrushResourceObject(Texture);
		return Texture != nullptr;
	}

	UAcUiButton* MakeShellButton(UWidgetTree& Tree, FName Name, const FText& Label, EAcUiButtonRole Role)
	{
		UAcUiButton* Button = Tree.ConstructWidget<UAcUiButton>(UAcUiButton::StaticClass(), Name);
		Button->SetShellFocusable(true);
		Button->SetRole(Role);
		Button->SetLabel(Label);
		return Button;
	}

	UVerticalBox* MakeBrandDoubleRule(UWidgetTree& Tree, FName Name)
	{
		UVerticalBox* Rules = Tree.ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), Name);
		Rules->SetVisibility(ESlateVisibility::HitTestInvisible);
		const TCHAR* const Parts[] = {TEXT("Upper"), TEXT("Lower")};
		const float Alphas[] = {1.0f, 0.55f};
		for (int32 Index = 0; Index < 2; ++Index)
		{
			const FString Stem = Name.ToString() + Parts[Index];
			UBorder* Line = Tree.ConstructWidget<UBorder>(UBorder::StaticClass(), FName(*Stem));
			Line->SetPadding(FMargin(0.0f));
			AcTextStyle::RegisterBrushColor(Line, AcTextStyle::EAcPaletteRole::Accent, Alphas[Index]);
			USizeBox* Height = Tree.ConstructWidget<USizeBox>(USizeBox::StaticClass(), FName(*(Stem + TEXT("Height"))));
			Height->SetHeightOverride(1.0f);
			Line->SetContent(Height);
			Rules->AddChildToVerticalBox(Line)->SetPadding(FMargin(0.0f, Index == 0 ? 0.0f : 3.0f, 0.0f, 0.0f));
		}
		return Rules;
	}
}
