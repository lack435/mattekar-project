#pragma once

#include "Framework/Application/IInputProcessor.h"
#include "Templates/Function.h"

/**
 * #10490: Alt+Enter switches full screen on every screen. The engine takes it in the game viewport, which hears of a key
 * only after the widget with the focus: a button or a character row there took it for its own Enter.
 */
class FAcFullScreenKey final : public IInputProcessor
{
public:
	/** InSend hands the press to the game viewport; false leaves it to Slate, as when the editor has the focus. */
	explicit FAcFullScreenKey(TFunction<bool()> InSend);

	virtual void Tick(const float, FSlateApplication&, TSharedRef<ICursor>) override {}
	virtual bool HandleKeyDownEvent(FSlateApplication& Slate, const FKeyEvent& Event) override;
	virtual bool HandleKeyUpEvent(FSlateApplication& Slate, const FKeyEvent& Event) override;
	virtual const TCHAR* GetDebugName() const override { return TEXT("MattekarFullScreenKey"); }

private:
	TFunction<bool()> Send;
	/** Enter is down for full screen: its repeats and its release are nobody else's, whichever key is let go first. */
	bool bOwned = false;
};
