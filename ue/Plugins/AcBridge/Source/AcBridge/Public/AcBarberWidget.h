#pragma once

#include "AcHudPanel.h"
#include "AcPreWorldCreationField.h"
#include "Kit/AcUiKitTypes.h"
#include "AcBarberWidget.generated.h"

class UAcAppearanceEditor;
class UAcBarberDomain;
class UAcUiButton;
class UAcUiCheckBox;
class UAcUiStateBlock;
class UAcUiWindowFrame;
class UHorizontalBox;
class UImage;
class UScrollBox;
class USizeBox;
class UMaterialInterface;
class UVerticalBox;

/**
 * #2903: the Barber window on the kit (ADR 0046), centred on screen (the user's call: the focal point of the
 * interaction). The frame's title ("Barber") and close (the window hook: retail's Cancel, at once); the character
 * creator's appearance editor (UAcAppearanceEditor) with the face and hair rows alone, in the creator's order, beside
 * the character's face in 3D (UAcCharacterPreviewStage's capture, framed as the creator's Appearance page frames it:
 * drag to turn, right drag to move, the wheel to zoom); under it a kit check box for each body option retail offers this character
 * (BarberOption0..2: "Flame", "Shadow crown", "Levitate" by heritage); the footer's Cancel and Apply (BarberCancel,
 * BarberApply). No clothing rows: retail's barber has none.
 *
 * It holds no authority: every edit, Apply and Cancel goes to the barber domain (UAcBarberDomain), which owns it,
 * shows it while the session is open and refreshes it with what the window shows.
 */
UCLASS()
class ACBRIDGE_API UAcBarberWidget final : public UAcHudPanel
{
	GENERATED_BODY()

public:
	UAcBarberWidget(const FObjectInitializer& ObjectInitializer);

	/** Send the window's edits to Domain (null detaches). */
	void SetBarberDomain(UAcBarberDomain* InDomain) { Domain = InDomain; }
	/** Show what the domain holds now, or collapse while no barber's window shows. */
	void Refresh();
	void SetPreviewFigure(UMaterialInterface* Figure);

	/** The words for Heritage's body option Option (retail's check box: the flame, the shadow crown, levitation). */
	static FText GetBodyOptionLabel(uint32 HeritageKey, int32 Option);
	/** The size the window first opens at in a viewport of ViewportUnits layout units: the registry's, kept on screen. */
	static FVector2D ComputeFirstOpenSize(const FVector2D& ViewportUnits);

	UAcUiButton* GetApplyButton() const { return ApplyButton; }
	UAcUiButton* GetCancelButton() const { return CancelButton; }
	UAcUiCheckBox* GetOptionCheckBox(int32 Option) const;
	UAcUiStateBlock* GetStateBlock() const { return StateBlock; }
	UAcAppearanceEditor* GetAppearanceEditor() const { return Editor; }
	/** Turn the face as a left drag across the preview of LocalDeltaX layout units does (tooling, tests). */
	bool DragPreview(float LocalDeltaX);
	/** Move the view as a right drag of LocalDelta layout units over the preview does: the grabbed point follows. */
	bool PanPreview(const FVector2D& LocalDelta);
	/** Zoom the face as Notches of the wheel over the preview do (positive in). */
	bool WheelPreview(float Notches);

protected:
	TSharedRef<SWidget> RebuildWidget() override;
	void NativeConstruct() override;
	void NativeDestruct() override;
	void NativeTick(const FGeometry& MyGeometry, float InDeltaTime) override;
	FReply NativeOnMouseButtonDown(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	FReply NativeOnMouseMove(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	FReply NativeOnMouseButtonUp(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	FReply NativeOnMouseWheel(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	void NativeOnMouseCaptureLost(const FCaptureLostEvent& CaptureLostEvent) override;

private:
	void HandleStep(EAcPreWorldCreationField Field, int32 Index, int32 Direction);
	void HandleChoose(EAcPreWorldCreationField Field, int32 Value);
	void HandleShade(EAcPreWorldCreationField Field, float Shade);
	void HandleOptionChanged(UAcUiCheckBox& CheckBox, bool bChecked, const FAcUiPayload& Payload);
	void HandleApplyClicked(UAcUiButton& Button, const FAcUiPayload& Payload);
	void HandleCancelClicked(UAcUiButton& Button, const FAcUiPayload& Payload);
	/** The preview shows the face and Position is over it. */
	bool IsOverPreview(const FVector2D& ScreenPosition) const;
	/** End a turn or pan in progress, letting go of the pointer it holds. */
	void EndPreviewGesture();
	void ApplyOptions(bool bReady);
	void ApplyFooter(bool bReady);

	UPROPERTY(Transient) TObjectPtr<UAcBarberDomain> Domain = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcAppearanceEditor> Editor = nullptr;
	UPROPERTY(Transient) TObjectPtr<USizeBox> Frame = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiWindowFrame> WindowChrome = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiStateBlock> StateBlock = nullptr;
	UPROPERTY(Transient) TObjectPtr<UHorizontalBox> Body = nullptr;
	UPROPERTY(Transient) TObjectPtr<UScrollBox> RowsScroll = nullptr;
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> Rows = nullptr;
	UPROPERTY(Transient) TObjectPtr<USizeBox> PreviewFrame = nullptr;
	UPROPERTY(Transient) TObjectPtr<UImage> PreviewImage = nullptr;
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> Options = nullptr;
	UPROPERTY(Transient) TArray<TObjectPtr<UAcUiCheckBox>> OptionChecks;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> CancelButton = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> ApplyButton = nullptr;

	/** What the last refresh showed: a change of either lays the window out again on its next paint. */
	bool bShownReady = false;
	int32 ShownRowCount = 0;
	uint32 ShownOptionMask = 0u;
	bool bPreviewDragging = false;
	bool bPreviewPanning = false;
	FVector2D LastPreviewPointer = FVector2D::ZeroVector;
};
