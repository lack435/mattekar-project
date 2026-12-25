#include "Kit/AcUiButtonPrompt.h"

#include "AcBridgeInput.h"
#include "AcBridgeSubsystem.h"
#include "AcGamepad.h"
#include "AcTextStyle.h"
#include "AcUiPresentation.h"
#include "Kit/SAcUiButtonPrompt.h"

#include "Engine/World.h"

UAcUiButtonPrompt::UAcUiButtonPrompt(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
	, Device(EAcInputDevice::MouseKeyboard)
{
	SetVisibilityInternal(ESlateVisibility::HitTestInvisible);
}

void UAcUiButtonPrompt::SetKeys(const FKey& InPadKey, const FText& InKeyboardLabel)
{
	PadKey = InPadKey;
	KeyboardLabel = InKeyboardLabel;
	Refresh();
}

void UAcUiButtonPrompt::SetPictureHeight(float InHeight)
{
	PictureHeight = InHeight;
	Refresh();
}

void UAcUiButtonPrompt::ShowFor(EAcInputDevice InDevice)
{
	if (Device != InDevice)
	{
		Device = InDevice;
		Refresh();
	}
}

void UAcUiButtonPrompt::ShowOnly(EAcInputDevice InDevice)
{
	bFollowsDevice = false;
	ShowFor(InDevice);
}

bool UAcUiButtonPrompt::FollowDevice(float)
{
	const UWorld* World = GetWorld();
	const UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	if (const UAcBridgeInput* Input = Bridge ? Bridge->GetInputSource() : nullptr)
	{
		ShowFor(Input->GetLastInputDevice());
	}
	return true;
}

void UAcUiButtonPrompt::Refresh()
{
	if (Picture)
	{
		const bool bPad = Device == EAcInputDevice::Gamepad;
		Picture->Show(bPad ? PadKey : FKey(), bPad ? FText::GetEmpty() : KeyboardLabel,
			PictureHeight * AcUiPresentation::GetTextScale());
	}
}

TSharedRef<SWidget> UAcUiButtonPrompt::RebuildWidget()
{
	SAssignNew(Picture, SAcUiButtonPrompt);
	if (!IsTemplate() && !IsDesignTime())
	{
		// A core ticker, not a Slate tick: while the device in use has no button here nothing is painted, or ticked.
		if (bFollowsDevice)
		{
			DeviceTicker = FTSTicker::GetCoreTicker().AddTicker(
				FTickerDelegate::CreateUObject(this, &UAcUiButtonPrompt::FollowDevice));
			FollowDevice(0.0f);
		}
		PresentationRefreshHandle = AcTextStyle::OnPresentationRefresh().AddUObject(this, &UAcUiButtonPrompt::Refresh);
	}
	Refresh();
	return Picture.ToSharedRef();
}

void UAcUiButtonPrompt::ReleaseSlateResources(bool bReleaseChildren)
{
	Super::ReleaseSlateResources(bReleaseChildren);
	FTSTicker::RemoveTicker(DeviceTicker);
	DeviceTicker.Reset();
	AcTextStyle::OnPresentationRefresh().Remove(PresentationRefreshHandle);
	PresentationRefreshHandle.Reset();
	Picture.Reset();
}
