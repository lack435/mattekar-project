#pragma once

#include "AcDomain.h"
#include "Delegates/Delegate.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "AcRetailOptionsDomain.generated.h"

struct FKeyEvent;
struct FAcInputChord;
struct FAcRetailKeyboardDraft;
class FAcRetailOptionRows;
class FAcRetailOptionsCharacter;
class FAcRetailOptionsChat;
class FAcRetailOptionsConfig;
class IAcOriginalViewRetailWindow;
class IAcOriginalViewUiAppearance;
class UAcBridgeSubsystem;
class UAcRetailDialogSurface;
class UAcRetailUiDomain;
class UAcRetailWindowSurface;

/** What a button on the Options window's Gameplay page does in Mattekar (re/wire/ui-options.md). */
enum class EAcRetailOptionsCommand : uint8
{
	None,
	ReturnToCharacterSelect,
	QuitGame,
	OpenKeyboard,
	ApplyMouseTurningPreset,
};

/**
 * #5954: retail's Options window (the panels window's page 10, re/wire/ui-options.md) on Original View's retail UI host,
 * drawn from the player's DATs. F11 (ui.options) opens it while the host shows retail's UI, in place of Mattekar's
 * Settings. Its tabs switch pages; the Gameplay page's buttons reach Mattekar's own equivalents (FindGameplayCommand).
 * Character uses the shared player settings authority; Chat previews the player module's chat options in the native
 * session; Config edits the Mattekar settings its rows have. Registered after the domains whose pages share the panels
 * window (ADR 0010).
 */
UCLASS()
class ACBRIDGE_API UAcRetailOptionsDomain final : public UAcDomain
{
	GENERATED_BODY()

public:
	void Initialize(UAcBridgeSubsystem& Owner) override;
	void Deinitialize() override;
	void TickDomain(const FAcFrameContextV2& Context, float DeltaTime) override;
	void OnBridgeLost() override;

	bool IsOpen() const { return bOpen; }
	void SetOpen(bool bInOpen);
	/** F11 toggles the window and keeps the tab selected for this session. */
	void Toggle();
	int32 GetActiveTab() const { return ActiveTab; }
	bool ShowTab(int32 Index);
	/** Observe an unapplied Config preference using its UserPreferences.ini spelling. The clear callback
	 * drops the override after Reset, leaving the page, or a successful Apply. */
	FDelegateHandle RegisterPreferencePreview(const TCHAR* Name, TFunction<void(const FString&)> Preview,
		TFunction<void()> Clear);
	void UnregisterPreferencePreview(const TCHAR* Name, FDelegateHandle Handle);
	/** What the Gameplay page's button ElementId does; None for a button with no Mattekar equivalent (Help, the two
	 * report pages Original View does not host). */
	static EAcRetailOptionsCommand FindGameplayCommand(uint32 ElementId);
#if WITH_DEV_AUTOMATION_TESTS
	/** The Config page, made on first use, for a test that edits a row without the window. */
	FAcRetailOptionsConfig& GetConfigForTest();
#endif

private:
	void Release();
	void BuildWindow(const TSharedPtr<const IAcOriginalViewUiAppearance>& Appearance);
	UAcRetailWindowSurface* EnsureSurface();
	void HostSurface(UAcRetailUiDomain& Host, UAcRetailWindowSurface& PageSurface);
	void HandleButton(uint32 ElementId);
	FAcRetailOptionRows* FindActiveOptionRows(uint32& OutListId) const;
	bool BeginOptionPress(const FIntPoint& Pixel);
	void ClickOptionRow(uint32 ListId);
	void RunCommand(EAcRetailOptionsCommand Command);
	void ApplyMouseTurningPreset();
	void OpenKeyboard();
	void CloseKeyboard();
	void HandleKeyboardKey(const FKeyEvent& Event);
	void HandleKeyboardKeyRelease(const FKeyEvent& Event);
	bool HandleKeyboardPress(const FIntPoint& Pixel, bool bClear);
	void CaptureKeyboardChord(const FAcInputChord& Chord);
	bool ShowKeyboardPrompt(uint32 Root, const FString& Message);
	void AnswerKeyboardPrompt(bool bReplace);
	void ShowKeyboardTab(int32 Index);
	void RefreshKeyboardRows(bool bResetScroll);
	void HandleKeyboardButton(uint32 ElementId);
	/**
	 * The page Tab stops showing (another tab, or the window closes). Retail's option pages drop their unapplied edits
	 * then (PlayerOptionPage's Reset).
	 */
	void LeaveTab(int32 Tab);

	UPROPERTY(Transient)
	TObjectPtr<UAcBridgeSubsystem> Subsystem = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcRetailWindowSurface> Surface = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcRetailWindowSurface> KeyboardSurface = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcRetailDialogSurface> KeyboardPrompt = nullptr;
	TSharedPtr<FAcRetailKeyboardDraft> KeyboardDraft;
	TSharedPtr<IAcOriginalViewRetailWindow> Window;
	TSharedPtr<IAcOriginalViewRetailWindow> KeyboardWindow;
	TWeakPtr<const IAcOriginalViewUiAppearance> WindowAppearance;
	TSharedPtr<FAcRetailOptionsCharacter> Character;
	TSharedPtr<FAcRetailOptionsChat> Chat;
	TSharedPtr<FAcRetailOptionsConfig> Config;
	FIntPoint OptionPressPixel = FIntPoint::ZeroValue;
	uint32 PlayerId = 0;
	uint32 BridgeEpoch = 0;
	int32 ActiveTab = 0;
	bool bOpen = false;
};
