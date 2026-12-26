#pragma once

#include "AcDomain.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Templates/SharedPointer.h"
#include "AcRetailSocialDomain.generated.h"

class IAcOriginalViewRetailWindow;
class IAcOriginalViewUiAppearance;
class UAcBridgeSubsystem;
class UAcRetailDialogSurface;
class UAcRetailUiDomain;
class UAcRetailWindowSurface;
class UAcSocialDomain;
class UAcSocialModel;
struct FKeyEvent;

namespace AcCore { struct FSocialActionPrompt; }

/** The Social page of Original View's panels window, using the live Social model. */
UCLASS()
class ACBRIDGE_API UAcRetailSocialDomain final : public UAcDomain
{
	GENERATED_BODY()

public:
	void Initialize(UAcBridgeSubsystem& Owner) override;
	void Deinitialize() override;
	void TickDomain(const FAcFrameContextV2& Context, float DeltaTime) override;
	void OnBridgeLost() override;

	bool IsOpen() const { return bOpen; }
	void SetOpen(bool bInOpen);
	int32 GetActiveTab() const { return ActiveTab; }
	bool ShowTab(int32 Index);
	/** Whether the tab shows: not one of a feature the server does not support. */
	bool IsTabOffered(int32 Index) const;
	void SelectFellow(uint32 ObjectId);
	void ShowNativeQuestion(const AcCore::FSocialActionPrompt& Prompt, uint32 Generation);

private:
	friend class FAcRetailSocialImmediateReopenTest;

	enum class ENameField : uint8 { None, Fellowship, Friend, Squelch };
	enum class EQuestion : uint8 { None, Swear, Break, Kick };

	void Release();
	void BuildSocialWindow(const TSharedPtr<const IAcOriginalViewUiAppearance>& Appearance);
	UAcRetailWindowSurface* EnsureSurface();
	void HostSurface(UAcRetailUiDomain& Host, UAcRetailWindowSurface& PageSurface);
	void SyncAllegiance(const UAcSocialDomain& Social, const UAcSocialModel& Model,
		const IAcOriginalViewUiAppearance& Appearance);
	void SyncFellowship(const UAcSocialDomain& Social, const UAcSocialModel& Model,
		const IAcOriginalViewUiAppearance& Appearance);
	void SyncFriends(const UAcSocialDomain& Social, const UAcSocialModel& Model);
	void SyncSquelch(const UAcSocialModel& Model);
	void HandleSquelchButton(uint32 ElementId, UAcSocialModel& Model);
	FString& NameFor(ENameField Field);
	void HandleButton(uint32 ElementId);
	void HandleAllegianceButton(uint32 ElementId, UAcSocialDomain& Social, UAcSocialModel& Model);
	/** Whether a tab or other control of the page took the press. */
	void HandleRow(uint32 ListId, int32 Index);
	bool TryEditName(const FIntPoint& Pixel);
	bool EditNameCharacter(TCHAR Character);
	bool EditNameKey(const FKeyEvent& Event);
	void FinishNameEdit(bool bCommit);
	void ShowQuestion(EQuestion Kind, int64 Target, const FString& Name, uint32 Generation = 0);
	void SyncQuestion(const IAcOriginalViewUiAppearance& Appearance);
	void AnswerQuestion(bool bAccepted);
	void CancelQuestion();
	void ClearQuestion();

	UPROPERTY(Transient) TObjectPtr<UAcBridgeSubsystem> Subsystem = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcRetailWindowSurface> Surface = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcRetailDialogSurface> QuestionSurface = nullptr;
	TSharedPtr<IAcOriginalViewRetailWindow> Window;
	TWeakPtr<const IAcOriginalViewUiAppearance> WindowAppearance;
	TArray<int64> Rows;
	// The Squelch page's rows by name: the list carries no object ids (re/wire/ui-social.md).
	TArray<FString> SquelchRows;
	FString SelectedSquelch;
	// The squelch list the page last showed; a new one clears the selection, as retail's refresh does.
	int64 SquelchGeneration = -1;
	int64 SelectedVassal = 0;
	int64 SelectedFellow = 0;
	int64 SelectedFriend = 0;
	int32 ActiveTab = 0;
	uint32 PlayerId = 0;
	uint32 BridgeEpoch = 0;
	uint32 SelectedPlayerTarget = 0;
	FString FellowshipName;
	FString FriendName;
	FString SquelchName;
	FString NameDraft;
	FString QuestionText;
	ENameField NameField = ENameField::None;
	EQuestion Question = EQuestion::None;
	int64 QuestionTarget = 0;
	uint32 QuestionGeneration = 0;
	bool bReplaceName = false;
	bool bFriendNameEdited = false;
	bool bOpen = false;
};
