#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "AcGamepadCursor.h"
#include "Framework/Application/IInputProcessor.h"
#include "Input/Events.h"

/** Notes the pointer events that reach Slate and lets none of them on. */
class FAcTestPointerRecorder final : public IInputProcessor
{
public:
	explicit FAcTestPointerRecorder(const FAcGamepadCursor& InCursor) : Cursor(InCursor) {}

	virtual void Tick(const float, FSlateApplication&, TSharedRef<ICursor>) override {}
	virtual bool HandleMouseButtonDownEvent(FSlateApplication&, const FPointerEvent& Event) override
	{
		return Note(TEXT("down"), Event);
	}
	virtual bool HandleMouseButtonUpEvent(FSlateApplication&, const FPointerEvent& Event) override
	{
		return Note(TEXT("up"), Event);
	}
	virtual bool HandleMouseButtonDoubleClickEvent(FSlateApplication&, const FPointerEvent& Event) override
	{
		return Note(TEXT("double"), Event);
	}
	virtual bool HandleMouseMoveEvent(FSlateApplication&, const FPointerEvent&) override { return true; }
	virtual bool HandleMouseWheelOrGestureEvent(FSlateApplication&, const FPointerEvent& Event, const FPointerEvent*) override
	{
		Wheel += Event.GetWheelDelta();
		WheelAt = Event.GetScreenSpacePosition();
		return true;
	}

	FString Take()
	{
		const FString Result = FString::Join(Events, TEXT(" "));
		Events.Reset();
		return Result;
	}

	float Wheel = 0.0f;
	FVector2D WheelAt{FVector2D::ZeroVector};
	bool bAllMarked = true;

private:
	bool Note(const TCHAR* What, const FPointerEvent& Event)
	{
		Events.Add(FString::Printf(TEXT("%s%s"), Event.GetEffectingButton() == EKeys::RightMouseButton ? TEXT("right-") : TEXT(""), What));
		bAllMarked &= Cursor.IsSending();
		return true;
	}

	const FAcGamepadCursor& Cursor;
	TArray<FString> Events;
};

#endif
