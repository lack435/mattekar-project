#pragma once

#include "AcCharacterModel.h"
#include "AcCharacterSheetTypes.h"
#include "Templates/SharedPointer.h"
#include "AcRetailCharacterPages.generated.h"

class IAcOriginalViewRetailWindow;
class IAcOriginalViewUiAppearance;
class UAcCharacterDomain;
class UAcRetailDialogSurface;
class UAcRetailUiDomain;
class UAcRetailWindowSurface;

namespace AcCore
{
	struct FPlayerDescriptionQualities;
}

/** The Character Information and Skills pages of the retail panels window. */
UCLASS(NotBlueprintable)
class UAcRetailCharacterPages final : public UObject
{
	GENERATED_BODY()

public:
	void Initialize(UAcCharacterDomain& InOwner);
	bool IsHosting() const;
	bool IsOpen() const;
	int32 GetTab() const;
	bool Open(EAcCharacterSheetTab Tab);
	void ToggleStats();
	void Close();
	void Tick(bool bInWorld);
	void Reset();
	bool ShowTrainConfirmation(const FString& Skill, int32 Cost, int32 Remaining);
	void HideTrainConfirmation();
	bool AnswerTrainConfirmation(bool bConfirm);

private:
	struct FRowTarget
	{
		EAcCharacterAdvancementTarget Target = EAcCharacterAdvancementTarget::None;
		int32 Id = 0;
		bool operator==(const FRowTarget&) const = default;
	};
	bool EnsureSurface(bool bInformation);
	const AcCore::FPlayerDescriptionQualities* FindQualities() const;
	TSharedPtr<IAcOriginalViewRetailWindow> GetStatsWindow();
	void UpdateInformation(IAcOriginalViewRetailWindow& Window);
	void UpdateStats(IAcOriginalViewRetailWindow& Window);
	void UpdateAdvancement(IAcOriginalViewRetailWindow& Window);
	void UpdateTitles(IAcOriginalViewRetailWindow& Window);
	void HandleButton(uint32 ElementId);
	void SelectRow(uint32 ListId, int32 Index);
	void ClosePage(bool bInformation);
	void HostPage(bool bInformation);
	/** Whether the server has titles: no Titles tab otherwise. */
	bool IsTitlesOffered() const;

	UPROPERTY(Transient) TObjectPtr<UAcCharacterDomain> Owner = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcRetailWindowSurface> InformationSurface = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcRetailWindowSurface> StatsSurface = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcRetailDialogSurface> TrainDialog = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcRetailUiDomain> Host = nullptr;
	TSharedPtr<const IAcOriginalViewUiAppearance> Appearance;
	TSharedPtr<IAcOriginalViewRetailWindow> InformationWindow;
	TMap<EAcCharacterSheetTab, TSharedPtr<IAcOriginalViewRetailWindow>> StatsWindows;
	EAcCharacterSheetTab StatsTab = EAcCharacterSheetTab::Attributes;
	TArray<FRowTarget> StatRows;
	TArray<int32> TitleRows;
	FRowTarget SelectedStat;
	int32 SelectedTitle = INDEX_NONE;
	TArray<FString> InformationLines;
	bool bInformationOpen = false;
	bool bStatsOpen = false;
};
