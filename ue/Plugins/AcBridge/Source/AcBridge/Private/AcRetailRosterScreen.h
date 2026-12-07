#pragma once

#include "Blueprint/UserWidget.h"
#include "Templates/SharedPointer.h"
#include "AcRetailRosterScreen.generated.h"

class IAcOriginalViewRetailWindow;
class UAcPreWorldDomain;
class UAcRetailWindowSurface;
class UOverlay;

/** Hosts the installed retail roster and its dialogs over the native pre-world model. */
UCLASS(NotBlueprintable)
class UAcRetailRosterScreen final : public UUserWidget
{
	GENERATED_BODY()

public:
	bool Prepare(UAcPreWorldDomain& InDomain, const FString& WorldName);
	void PresentRoster(const FString* WorldName = nullptr);

protected:
	TSharedRef<SWidget> RebuildWidget() override;
	FReply NativeOnPreviewKeyDown(const FGeometry& Geometry, const FKeyEvent& Event) override;

private:
	friend class FAcRetailRosterHostTest;
	bool SelectRow(int32 Index);
	void Activate(uint32 ElementId);
	bool ShowDialog(uint32 Root, const FString& Text);
	void CloseDialog();
	void AnswerDialog(uint32 ElementId);
	bool TypeDeleteConfirmation(TCHAR Character);
	void RefreshDeleteConfirmation();

	UPROPERTY(Transient)
	TObjectPtr<UAcPreWorldDomain> Domain = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UOverlay> Content = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcRetailWindowSurface> RosterSurface = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcRetailWindowSurface> DialogSurface = nullptr;
	TSharedPtr<IAcOriginalViewRetailWindow> RosterWindow;
	TSharedPtr<IAcOriginalViewRetailWindow> DialogWindow;
	TArray<uint32> RowIds;
	uint32 DeleteId = 0;
	uint32 DeleteEpoch = 0;
	uint64 DeleteGeneration = 0;
	FString DeleteName;
	FString DeleteConfirmation;
	FString LastNotice;
};
