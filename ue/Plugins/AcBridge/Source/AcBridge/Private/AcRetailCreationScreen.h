#pragma once

#include "AcPreWorldCreationField.h"
#include "Blueprint/UserWidget.h"
#include "Templates/SharedPointer.h"
#include "AcRetailCreationScreen.generated.h"

class IAcOriginalViewRetailWindow;
class UAcPreWorldDomain;
class UAcPreWorldArtSubsystem;
class UAcRetailWindowSurface;
class UCanvasPanel;
class UImage;
class UMaterialInterface;
class UOverlay;
class USizeBox;

/** Installed creator pages over the same draft and operations as the native creator. */
UCLASS(NotBlueprintable)
class UAcRetailCreationScreen final : public UUserWidget
{
	GENERATED_BODY()

public:
	bool Prepare(UAcPreWorldDomain& InDomain);
	void PresentCreation();
	void SetPreviewFigure(UMaterialInterface* Material);

protected:
	TSharedRef<SWidget> RebuildWidget() override;
	FReply NativeOnPreviewKeyDown(const FGeometry& Geometry, const FKeyEvent& Event) override;
	void NativeTick(const FGeometry& Geometry, float DeltaSeconds) override;
	void NativeDestruct() override;

private:
	friend class FAcRetailCreationHostTest;
	enum class EQuestion : uint8 { None, Exit, Randomize, UnusedAttributes, Message };
	void SetPage(int32 Page);
	void Activate(uint32 ElementId);
	void PresentHeritage();
	void PresentProfession();
	void PresentSkills();
	void PresentAppearance();
	void PresentTown();
	void PresentSummary();
	bool Press(const FIntPoint& Pixel);
	bool BeginHold(const FIntPoint& Pixel);
	void MoveHeld(const FIntPoint& Pixel);
	void ClickRow(uint32 ListId, int32 Index, const FIntPoint& Pixel);
	bool TypeName(TCHAR Character);
	bool EditNameKey(const FKeyEvent& Event);
	void Finish();
	void ShowQuestion(EQuestion Kind, const FString& Text);
	void AnswerQuestion(uint32 ElementId);
	void CloseQuestion();
	void UpdateFigure();
	bool CanEdit() const;
	FString Name() const;
	UFUNCTION() void HandleModelChanged();

	UPROPERTY(Transient) TObjectPtr<UAcPreWorldDomain> Domain = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcPreWorldArtSubsystem> Art = nullptr;
	UPROPERTY(Transient) TObjectPtr<UOverlay> Content = nullptr;
	UPROPERTY(Transient) TObjectPtr<USizeBox> LayoutBounds = nullptr;
	UPROPERTY(Transient) TObjectPtr<UCanvasPanel> FigureCanvas = nullptr;
	UPROPERTY(Transient) TObjectPtr<UImage> Figure = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcRetailWindowSurface> Surface = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcRetailWindowSurface> DialogSurface = nullptr;
	TSharedPtr<IAcOriginalViewRetailWindow> Window;
	TSharedPtr<IAcOriginalViewRetailWindow> DialogWindow;
	TArray<int32> SkillRows;
	EQuestion Question = EQuestion::None;
	EAcPreWorldCreationField AppearanceField = EAcPreWorldCreationField::HairStyle;
	int32 SelectedSkill = INDEX_NONE;
	int32 DraggedAttribute = INDEX_NONE;
	bool bClothes = false;
	bool bEditingName = false;
	bool bSelectNameAll = false;
	FString LastNotice;
	FIntPoint LastPress{0, 0};
	TArray<uint32> Swatches;
	EAcPreWorldCreationField ColorField = EAcPreWorldCreationField::HairColor;
	EAcPreWorldCreationField ShadeField = EAcPreWorldCreationField::HairShade;
	bool bHasColor = false;
	bool bHasShade = false;
	int32 RotationDirection = 0;
	bool bPresentationDirty = true;
	uint64 PresentedArtGeneration = 0;
	float PresentedViewportScale = 0.0f;
};
