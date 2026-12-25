#pragma once

#include "Components/Widget.h"
#include "Containers/Ticker.h"
#include "InputCoreTypes.h"

#include "AcUiButtonPrompt.generated.h"

class SAcUiButtonPrompt;
enum class EAcInputDevice : uint8;

/**
 * #9506: the picture of the button to press, for hints and labels. It follows the device in use
 * (UAcBridgeInput::GetLastInputDevice): the pad button's picture after a pad, the keyboard's words on a key cap after
 * a mouse or a key, and always the latter while ac.Gamepad is off. A device it was given nothing for shows nothing and
 * takes no room.
 *
 * The pictures are Mattekar's own, drawn here from shapes, letters and the theme's colors for a pad with the Xbox
 * layout; no platform's artwork ships. Text Scale grows them with the words beside them. It takes no clicks.
 */
UCLASS(NotBlueprintable, HideDropdown)
class ACBRIDGE_API UAcUiButtonPrompt final : public UWidget
{
	GENERATED_BODY()

public:
	UAcUiButtonPrompt(const FObjectInitializer& ObjectInitializer);

	/**
	 * InPadKey is the pad's button, stick (Gamepad_Left2D) or stick click; InKeyboardLabel the key's short name
	 * ("Esc": FAcInputChord::ToShortDisplayString). Either may be empty.
	 */
	void SetKeys(const FKey& InPadKey, const FText& InKeyboardLabel);
	/** In layout units before Text Scale; 24 by default, which suits body text. */
	void SetPictureHeight(float InHeight);
	/** The device whose button shows; the control follows the one in use by itself while it is in a game world. */
	void ShowFor(EAcInputDevice InDevice);
	/** This device's button always, whatever is in use: for a list of one device's buttons. Before it is first shown. */
	void ShowOnly(EAcInputDevice InDevice);
	EAcInputDevice GetShownDevice() const { return Device; }
	const FKey& GetPadKey() const { return PadKey; }

	//~ UWidget
	void ReleaseSlateResources(bool bReleaseChildren) override;

protected:
	TSharedRef<SWidget> RebuildWidget() override;

private:
	bool FollowDevice(float DeltaSeconds);
	void Refresh();

	FKey PadKey;
	FText KeyboardLabel;
	float PictureHeight = 24.0f;
	EAcInputDevice Device;
	bool bFollowsDevice = true;
	TSharedPtr<SAcUiButtonPrompt> Picture;
	FTSTicker::FDelegateHandle DeviceTicker;
	FDelegateHandle PresentationRefreshHandle;
};
