#pragma once

#include "Math/IntPoint.h"
#include "Templates/SharedPointer.h"
#include "UObject/Object.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "AcRetailBookPage.generated.h"

class IAcOriginalViewRetailWindow;
class IAcOriginalViewUiAppearance;
class UAcBookDomain;
class UAcRetailUiDomain;
class UAcRetailWindowSurface;
class UWorld;
struct FKeyEvent;

/** The Book page of retail's panels window. The Book domain owns its draft and all gameplay requests. */
UCLASS(NotBlueprintable)
class UAcRetailBookPage final : public UObject
{
	GENERATED_BODY()

public:
	void Sync(UWorld& World, UAcBookDomain& Domain, UAcRetailUiDomain& InHost,
		const TSharedPtr<const IAcOriginalViewUiAppearance>& InAppearance);
	void Release();

private:
	bool EnsureSurface(UWorld& World);
	void Refresh(const UAcBookDomain& Domain);
	void RefreshMenu(const UAcBookDomain& Domain);
	void SetMenuOpen(bool bOpen);
	void ChoosePage(int32 Page);
	void HandleButton(uint32 ElementId);
	void HandlePress(const FIntPoint& Pixel);
	bool BeginEdit(const FIntPoint& Pixel);
	void EndEdit();
	bool HandleCharacter(TCHAR Character);
	bool HandleEditKey(const FKeyEvent& Event);
	void ReplaceText(int32 Start, int32 Count, const FString& Insertion);
	void MoveCaret(int32 Position);

	UPROPERTY(Transient)
	TObjectPtr<UAcRetailWindowSurface> Surface = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcRetailWindowSurface> MenuSurface = nullptr;
	TWeakObjectPtr<UAcBookDomain> Book;
	TWeakObjectPtr<UAcRetailUiDomain> Host;
	TSharedPtr<const IAcOriginalViewUiAppearance> Appearance;
	TSharedPtr<IAcOriginalViewRetailWindow> Window;
	TSharedPtr<IAcOriginalViewRetailWindow> MenuWindow;
	uint32 Generation = 0;
	int32 PageIndex = INDEX_NONE;
	int32 Caret = 0;
	double LastEditSeconds = 0.0;
	bool bMenuOpen = false;
	bool bRevealMenuPage = false;
	bool bEditing = false;
};
