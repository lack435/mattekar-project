#include "Kit/AcOnScreenKeyboard.h"

#include "AcShellGamepad.h"
#include "AcTextStyle.h"
#include "AcUiPresentation.h"
#include "AcUiZBands.h"
#include "Kit/AcUiKitStyle.h"
#include "Kit/SAcGamepadHintBar.h"

#include "Blueprint/WidgetLayoutLibrary.h"
#include "Engine/GameViewportClient.h"
#include "Framework/Application/SlateApplication.h"
#include "Input/Events.h"
#include "Layout/WidgetPath.h"
#include "Styling/CoreStyle.h"
#include "Styling/SlateTypes.h"
#include "Widgets/Input/SEditableText.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "MattekarKit"

/** The pages' character rows. A blank is no key; the rows are one width. */
static constexpr int32 KeyColumns = 11;
static constexpr int32 CharacterRows = 4;
static const TCHAR* const LetterPage[CharacterRows] = {
	TEXT("1234567890-"), TEXT("qwertyuiop'"), TEXT("asdfghjkl,."), TEXT("zxcvbnm/@!?")};
static const TCHAR* const SymbolPage[CharacterRows] = {
	TEXT("1234567890-"), TEXT("!@#$%^&*()_"), TEXT("=+[]{}\\|;:~"), TEXT("'\",.<>/?`  ")};

namespace
{
	enum class EActionKey : uint8 { Shift, Symbols, Space, Delete, Done, Count };
	enum class EShift : uint8 { Off, Once, Locked };

	/** The row of action keys under the characters: where each starts and how many columns it takes. */
	struct FActionSpan
	{
		int32 First = 0;
		int32 Columns = 0;
	};
	constexpr FActionSpan ActionSpans[] = {{0, 2}, {2, 2}, {4, 3}, {7, 2}, {9, 2}};
	static_assert(UE_ARRAY_COUNT(ActionSpans) == static_cast<int32>(EActionKey::Count));

	struct FKeyboard
	{
		TWeakPtr<SWidget> Field;
		AcOnScreenKeyboard::FOptions Options;
		TWeakObjectPtr<UGameViewportClient> Viewport;
		TSharedPtr<SWidget> Panel;
		FSlateBrush PanelBrush;
		FSlateBrush KeyBrush;
		FSlateBrush HeldBrush;
		/** G, in the middle: the fewest moves on average to any letter. */
		int32 Row = 2;
		int32 Column = 4;
		EShift Shift = EShift::Off;
		bool bSymbols = false;
	};
}

static TUniquePtr<FKeyboard> GKeyboard;

static TCHAR FindCharacter(const FKeyboard& Keyboard, int32 Row, int32 Column)
{
	const TCHAR Character = (Keyboard.bSymbols ? SymbolPage : LetterPage)[Row][Column];
	return Keyboard.Shift == EShift::Off ? Character : FChar::ToUpper(Character);
}

static int32 FindAction(int32 Column)
{
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(ActionSpans); ++Index)
	{
		if (Column < ActionSpans[Index].First + ActionSpans[Index].Columns)
		{
			return Index;
		}
	}
	return UE_ARRAY_COUNT(ActionSpans) - 1;
}

static bool IsHighlighted(int32 Row, int32 Column)
{
	return GKeyboard && GKeyboard->Row == Row &&
		(Row < CharacterRows ? GKeyboard->Column == Column : FindAction(GKeyboard->Column) == Column);
}

static FText FindActionLabel(const FKeyboard& Keyboard, EActionKey Action)
{
	switch (Action)
	{
	case EActionKey::Shift:
		return Keyboard.Shift == EShift::Locked ? LOCTEXT("KeyboardCapsLock", "Caps Lock") : LOCTEXT("KeyboardShift", "Shift");
	case EActionKey::Symbols:
		return Keyboard.bSymbols ? LOCTEXT("KeyboardLetters", "Letters") : LOCTEXT("KeyboardSymbols", "Symbols");
	case EActionKey::Space:
		return LOCTEXT("KeyboardSpace", "Space");
	case EActionKey::Delete:
		return LOCTEXT("KeyboardDelete", "Delete");
	default:
		return Keyboard.Options.DoneLabel.IsEmpty() ? LOCTEXT("KeyboardDone", "Done") : Keyboard.Options.DoneLabel;
	}
}

/** One key: its label over the plate, with the shell focus edge while it is the highlighted one. */
static TSharedRef<SWidget> MakeKey(int32 Row, int32 Column, int32 Columns, TAttribute<FText> Label)
{
	static constexpr float KeyWidth = 58.0f;
	static constexpr float KeyHeight = 46.0f;
	static constexpr float KeyGap = 6.0f;
	return SNew(SBox)
		.WidthOverride(KeyWidth * Columns + KeyGap * (Columns - 1))
		.HeightOverride(KeyHeight)
		[
			SNew(SBorder)
			.BorderImage_Lambda([Row, Column]() -> const FSlateBrush*
			{
				return !GKeyboard ? FCoreStyle::Get().GetBrush("NoBrush")
					: IsHighlighted(Row, Column) ? &GKeyboard->HeldBrush : &GKeyboard->KeyBrush;
			})
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center)
			.Padding(2.0f)
			[
				SNew(STextBlock)
				.Font(AcTextStyle::Font(AcTextStyle::EAcTextRole::Body, AcTextStyle::EAcTextSurface::Shell, Row < CharacterRows ? 18 : 14))
				.ColorAndOpacity(AcTextStyle::PaletteColor(AcTextStyle::EAcPaletteRole::Text,
					AcUiPresentation::IsHighContrast()))
				.Text(MoveTemp(Label))
			]
		];
}

static TSharedRef<SWidget> MakePanel()
{
	static constexpr float KeyPadding = 3.0f;
	const TSharedRef<SVerticalBox> Rows = SNew(SVerticalBox);
	for (int32 Row = 0; Row < CharacterRows; ++Row)
	{
		const TSharedRef<SHorizontalBox> Line = SNew(SHorizontalBox);
		for (int32 Column = 0; Column < KeyColumns; ++Column)
		{
			const TSharedRef<SWidget> Key = MakeKey(Row, Column, 1, MakeAttributeLambda([Row, Column]()
			{
				return GKeyboard ? FText::FromString(FString::Chr(FindCharacter(*GKeyboard, Row, Column))) : FText::GetEmpty();
			}));
			Key->SetVisibility(MakeAttributeLambda([Row, Column]()
			{
				return GKeyboard && FindCharacter(*GKeyboard, Row, Column) != TEXT(' ') ? EVisibility::HitTestInvisible
					: EVisibility::Hidden;
			}));
			Line->AddSlot().AutoWidth().Padding(KeyPadding)[Key];
		}
		Rows->AddSlot().AutoHeight().HAlign(HAlign_Center)[Line];
	}
	const TSharedRef<SHorizontalBox> Actions = SNew(SHorizontalBox);
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(ActionSpans); ++Index)
	{
		Actions->AddSlot().AutoWidth().Padding(KeyPadding)
		[
			MakeKey(CharacterRows, Index, ActionSpans[Index].Columns, MakeAttributeLambda([Index]()
			{
				return GKeyboard ? FindActionLabel(*GKeyboard, static_cast<EActionKey>(Index)) : FText::GetEmpty();
			}))
		];
	}
	Rows->AddSlot().AutoHeight().HAlign(HAlign_Center)[Actions];
	// Two lines, or the largest text sizes would push the last ones out of view.
	const TArray<FAcGamepadHint> Typing = {
		{EKeys::Gamepad_FaceButton_Bottom, LOCTEXT("KeyboardType", "Type")},
		{EKeys::Gamepad_FaceButton_Left, LOCTEXT("KeyboardDelete", "Delete")},
		{EKeys::Gamepad_FaceButton_Top, LOCTEXT("KeyboardSpace", "Space")},
		{EKeys::Gamepad_LeftShoulder, LOCTEXT("KeyboardCursor", "Cursor"), EKeys::Gamepad_RightShoulder},
		{EKeys::Gamepad_LeftTrigger, LOCTEXT("KeyboardShift", "Shift")},
		{EKeys::Gamepad_RightTrigger, LOCTEXT("KeyboardSymbols", "Symbols")}};
	TArray<FAcGamepadHint> Buttons = {{EKeys::Gamepad_Special_Right, FindActionLabel(*GKeyboard, EActionKey::Done)}};
	if (GKeyboard->Options.OnOption)
	{
		Buttons.Add({EKeys::Gamepad_RightThumbstick, GKeyboard->Options.OptionLabel});
	}
	if (GKeyboard->Options.OnScroll)
	{
		Buttons.Add({EKeys::Gamepad_Right2D, GKeyboard->Options.ScrollLabel});
	}
	Buttons.Add({EKeys::Gamepad_FaceButton_Right, LOCTEXT("KeyboardClose", "Close")});
	Rows->AddSlot().AutoHeight().HAlign(HAlign_Center).Padding(0.0f, 8.0f, 0.0f, 0.0f)[SAcGamepadHintBar::MakeLine(Typing)];
	Rows->AddSlot().AutoHeight().HAlign(HAlign_Center).Padding(0.0f, 4.0f, 0.0f, 0.0f)[SAcGamepadHintBar::MakeLine(Buttons)];
	return SNew(SBorder)
		.BorderImage(&GKeyboard->PanelBrush)
		.Padding(FMargin(16.0f, 14.0f))
		[
			Rows
		];
}

static constexpr float EdgeGap = 36.0f;
static constexpr float FieldGap = 10.0f;

float AcOnScreenKeyboard::FindBottomGap(const FVector2D& View, const FVector2D& Panel, const FSlateRect& Field)
{
	const float Left = (View.X - Panel.X) * 0.5f;
	const bool bCovers = Field.Right > Left && Field.Left < Left + Panel.X &&
		Field.Bottom > View.Y - EdgeGap - Panel.Y && Field.Top < View.Y - EdgeGap;
	const float Gap = bCovers ? View.Y - Field.Top + FieldGap : EdgeGap;
	return FMath::Clamp(Gap, 0.0f, FMath::Max(0.0f, View.Y - Panel.Y));
}

TOptional<float> AcOnScreenKeyboard::FindLeftBeside(const FVector2D& View, const FVector2D& Panel, const FSlateRect& Kept)
{
	const float Middle = (View.X - Panel.X) * 0.5f;
	if (Kept.Right <= Middle || Kept.Left >= Middle + Panel.X || Kept.Bottom <= View.Y - EdgeGap - Panel.Y ||
		Kept.Top >= View.Y - EdgeGap)
	{
		return {};
	}
	const float Right = Kept.Right + FieldGap;
	const float Left = Kept.Left - FieldGap - Panel.X;
	const bool bRight = Right + Panel.X <= View.X;
	if (!bRight && Left < 0.0f)
	{
		return {};
	}
	return bRight && (Left < 0.0f || Right - Middle <= Middle - Left) ? Right : Left;
}

namespace
{
	/** The panel's place in the view, in the units it is laid out in: along the foot, in the middle or at a left side of its own. */
	struct FKeyboardPlace
	{
		EHorizontalAlignment Alignment = HAlign_Center;
		FMargin Padding{0.0f};
	};
}

static FKeyboardPlace FindKeyboardPlace(const SWidget& Field, SWidget& Panel, UGameViewportClient& Viewport)
{
	const TSharedPtr<SWidget> View = StaticCastSharedPtr<SWidget>(Viewport.GetGameViewportWidget());
	const float Scale = View ? View->GetTickSpaceGeometry().Scale * UWidgetLayoutLibrary::GetViewportScale(&Viewport) : 0.0f;
	if (Scale <= 0.0f)
	{
		return {};
	}
	const FSlateRect Whole = View->GetTickSpaceGeometry().GetLayoutBoundingRect();
	const auto InView = [&Whole, Scale](const FSlateRect& Part)
	{
		return FSlateRect((Part.Left - Whole.Left) / Scale, (Part.Top - Whole.Top) / Scale,
			(Part.Right - Whole.Left) / Scale, (Part.Bottom - Whole.Top) / Scale);
	};
	Panel.SlatePrepass(Scale);
	const FVector2D Size = FVector2D(Whole.GetSize()) / Scale;
	const FVector2D PanelSize(Panel.GetDesiredSize());
	const FSlateRect FieldRect = InView(Field.GetTickSpaceGeometry().GetLayoutBoundingRect());
	FKeyboardPlace Place;
	if (const TOptional<FSlateRect>& Kept = GKeyboard->Options.KeepInSight)
	{
		const FSlateRect KeptRect = InView(*Kept);
		if (const TOptional<float> Left = AcOnScreenKeyboard::FindLeftBeside(Size, PanelSize, KeptRect))
		{
			Place.Alignment = HAlign_Left;
			Place.Padding = FMargin(*Left, 0.0f, 0.0f, EdgeGap);
			return Place;
		}
		if (const float Gap = AcOnScreenKeyboard::FindBottomGap(Size, PanelSize, KeptRect); Gap >= Size.Y - KeptRect.Top || Gap <= EdgeGap)
		{
			Place.Padding.Bottom = Gap;
			return Place;
		}
	}
	Place.Padding.Bottom = AcOnScreenKeyboard::FindBottomGap(Size, PanelSize, FieldRect);
	return Place;
}

static bool IsFieldEmpty(const SWidget& Field)
{
	static const FName SingleLine(TEXT("SEditableText"));
	return Field.GetType() == SingleLine && static_cast<const SEditableText&>(Field).GetText().IsEmpty();
}

/** A name's next letter is a capital at its start and after Typed; anything else drops a single shift. */
static void ShiftAfter(FKeyboard& Keyboard, TCHAR Typed)
{
	if (Keyboard.Shift == EShift::Locked)
	{
		return;
	}
	const TSharedPtr<SWidget> Field = Keyboard.Field.Pin();
	const bool bCapital = Keyboard.Options.bCapitalizeNames &&
		(Typed == TEXT(' ') || Typed == TEXT('-') || Typed == TEXT('+') || (Field && IsFieldEmpty(*Field)));
	Keyboard.Shift = bCapital ? EShift::Once : EShift::Off;
}

void AcOnScreenKeyboard::Open(const TSharedRef<SWidget>& Field, UGameViewportClient* Viewport, FOptions Options)
{
	Close();
	GKeyboard = MakeUnique<FKeyboard>();
	GKeyboard->Field = Field;
	GKeyboard->Options = MoveTemp(Options);
	GKeyboard->Viewport = Viewport;
	ShiftAfter(*GKeyboard, TEXT('\0'));
	if (!Viewport)
	{
		return;
	}
	const bool bHighContrast = AcUiPresentation::IsHighContrast();
	GKeyboard->PanelBrush = AcUiKitStyle::MakeConfirmationPlate(AcUiKitStyle::ResolveConfirmation(bHighContrast));
	FButtonStyle Key = AcUiKitStyle::MakeButtonStyle(
		AcUiKitStyle::ResolveButton(EAcUiButtonRole::Secondary, bHighContrast), EAcUiButtonRole::Secondary);
	GKeyboard->KeyBrush = Key.Normal;
	AcUiKitStyle::ApplyShellFocusEdge(Key, bHighContrast);
	GKeyboard->HeldBrush = Key.Hovered;
	const TSharedRef<SWidget> Keys = MakePanel();
	const FKeyboardPlace Place = FindKeyboardPlace(*Field, *Keys, *Viewport);
	GKeyboard->Panel = SNew(SBox)
		.Visibility(EVisibility::HitTestInvisible)
		.HAlign(Place.Alignment)
		.VAlign(VAlign_Bottom)
		.Padding(Place.Padding)
		[
			Keys
		];
	Viewport->AddViewportWidgetContent(GKeyboard->Panel.ToSharedRef(), AcUiZBands::OnScreenKeyboard);
}

void AcOnScreenKeyboard::Close()
{
	if (!GKeyboard)
	{
		return;
	}
	if (UGameViewportClient* Viewport = GKeyboard->Viewport.Get(); Viewport && GKeyboard->Panel)
	{
		Viewport->RemoveViewportWidgetContent(GKeyboard->Panel.ToSharedRef());
	}
	GKeyboard.Reset();
}

bool AcOnScreenKeyboard::IsOpen()
{
	return GKeyboard.IsValid();
}

void AcOnScreenKeyboard::Tick(FSlateApplication& Slate)
{
	if (GKeyboard && (!GKeyboard->Field.IsValid() || Slate.GetKeyboardFocusedWidget() != GKeyboard->Field.Pin()))
	{
		Close();
	}
}

void AcOnScreenKeyboard::Scroll(float Push, float DeltaSeconds)
{
	static constexpr float ViewsPerSecond = 2.5f;
	if (GKeyboard && GKeyboard->Options.OnScroll && Push != 0.0f)
	{
		GKeyboard->Options.OnScroll(-Push * ViewsPerSecond * DeltaSeconds);
	}
}

void AcOnScreenKeyboard::PressEnter(SWidget& Field)
{
	static const FName SingleLine(TEXT("SEditableText"));
	if (Field.GetType() == SingleLine)
	{
		Field.OnKeyDown(Field.GetTickSpaceGeometry(),
			FKeyEvent(EKeys::Enter, FModifierKeysState(), FSlateApplication::Get().GetUserIndexForKeyboard(), false, 0, 0));
	}
}

FString AcOnScreenKeyboard::GetHighlighted()
{
	if (!GKeyboard)
	{
		return FString();
	}
	return GKeyboard->Row < CharacterRows ? FString::Chr(FindCharacter(*GKeyboard, GKeyboard->Row, GKeyboard->Column))
		: FindActionLabel(*GKeyboard, static_cast<EActionKey>(FindAction(GKeyboard->Column))).ToString();
}

/** As a real key would arrive, so the field's own rules run. */
static void TypeCharacter(FSlateApplication& Slate, TCHAR Character)
{
	Slate.ProcessKeyCharEvent(FCharacterEvent(Character, FModifierKeysState(), Slate.GetUserIndexForKeyboard(), false));
	if (GKeyboard)
	{
		ShiftAfter(*GKeyboard, Character);
	}
}

static void MoveCaret(FSlateApplication& Slate, const FKey& Key)
{
	// Straight to the field: the screen has its own use for the arrows, and this is not the keyboard being used.
	if (const TSharedPtr<SWidget> Field = GKeyboard->Field.Pin())
	{
		Field->OnKeyDown(Field->GetTickSpaceGeometry(),
			FKeyEvent(Key, FModifierKeysState(), Slate.GetUserIndexForKeyboard(), false, 0, 0));
	}
}

static void MoveHighlight(FKeyboard& Keyboard, int32 Across, int32 Down)
{
	static constexpr int32 RowCount = CharacterRows + 1;
	if (Down < 0 && Keyboard.Row == 0 && Keyboard.Options.OnPastTop && Keyboard.Options.OnPastTop())
	{
		return;
	}
	Keyboard.Row = (Keyboard.Row + Down + RowCount) % RowCount;
	if (Keyboard.Row == CharacterRows)
	{
		if (Across != 0)
		{
			const int32 Count = UE_ARRAY_COUNT(ActionSpans);
			const FActionSpan& Span = ActionSpans[(FindAction(Keyboard.Column) + Across + Count) % Count];
			Keyboard.Column = Span.First + Span.Columns / 2;
		}
		return;
	}
	Keyboard.Column = (Keyboard.Column + Across + KeyColumns) % KeyColumns;
	while (FindCharacter(Keyboard, Keyboard.Row, Keyboard.Column) == TEXT(' '))
	{
		Keyboard.Column = (Keyboard.Column + (Across > 0 ? 1 : -1) + KeyColumns) % KeyColumns;
	}
}

static void Finish()
{
	const TFunction<void()> Done = GKeyboard->Options.OnDone;
	AcOnScreenKeyboard::Close();
	if (Done)
	{
		Done();
	}
}

static void CycleShift(FKeyboard& Keyboard)
{
	Keyboard.Shift = Keyboard.Shift == EShift::Off ? EShift::Once
		: Keyboard.Shift == EShift::Once ? EShift::Locked : EShift::Off;
}

static void TurnPage(FKeyboard& Keyboard)
{
	Keyboard.bSymbols = !Keyboard.bSymbols;
	MoveHighlight(Keyboard, 0, 0);
}

static void PressHighlighted(FSlateApplication& Slate, bool bRepeat)
{
	static constexpr TCHAR Backspace = static_cast<TCHAR>(8);
	if (GKeyboard->Row < CharacterRows)
	{
		if (!bRepeat)
		{
			TypeCharacter(Slate, FindCharacter(*GKeyboard, GKeyboard->Row, GKeyboard->Column));
		}
		return;
	}
	const EActionKey Action = static_cast<EActionKey>(FindAction(GKeyboard->Column));
	if (Action == EActionKey::Delete)
	{
		TypeCharacter(Slate, Backspace);
	}
	else if (bRepeat)
	{
		return;
	}
	else if (Action == EActionKey::Shift)
	{
		CycleShift(*GKeyboard);
	}
	else if (Action == EActionKey::Symbols)
	{
		TurnPage(*GKeyboard);
	}
	else if (Action == EActionKey::Space)
	{
		TypeCharacter(Slate, TEXT(' '));
	}
	else
	{
		Finish();
	}
}

void AcOnScreenKeyboard::HandlePadKey(FSlateApplication& Slate, const FKeyEvent& Event)
{
	if (!GKeyboard)
	{
		return;
	}
	const FKey Key = Event.GetKey();
	const bool bRepeat = Event.IsRepeat();
	if (Key == EKeys::Gamepad_DPad_Left || Key == EKeys::Gamepad_DPad_Right)
	{
		MoveHighlight(*GKeyboard, Key == EKeys::Gamepad_DPad_Right ? 1 : -1, 0);
	}
	else if (Key == EKeys::Gamepad_DPad_Up || Key == EKeys::Gamepad_DPad_Down)
	{
		MoveHighlight(*GKeyboard, 0, Key == EKeys::Gamepad_DPad_Down ? 1 : -1);
	}
	else if (Key == EKeys::Gamepad_FaceButton_Bottom)
	{
		PressHighlighted(Slate, bRepeat);
	}
	else if (Key == EKeys::Gamepad_FaceButton_Left)
	{
		TypeCharacter(Slate, static_cast<TCHAR>(8));
	}
	else if (Key == EKeys::Gamepad_LeftShoulder || Key == EKeys::Gamepad_RightShoulder)
	{
		MoveCaret(Slate, Key == EKeys::Gamepad_LeftShoulder ? EKeys::Left : EKeys::Right);
	}
	else if (bRepeat)
	{
		return;
	}
	else if (Key == EKeys::Gamepad_FaceButton_Top)
	{
		TypeCharacter(Slate, TEXT(' '));
	}
	else if (Key == EKeys::Gamepad_LeftTrigger)
	{
		CycleShift(*GKeyboard);
	}
	else if (Key == EKeys::Gamepad_RightTrigger)
	{
		TurnPage(*GKeyboard);
	}
	else if (Key == EKeys::Gamepad_Special_Right)
	{
		Finish();
	}
	else if (Key == EKeys::Gamepad_RightThumbstick)
	{
		if (const TFunction<void()> Choose = GKeyboard->Options.OnOption)
		{
			Choose();
		}
	}
	else if (Key == EKeys::Gamepad_FaceButton_Right || Key == EKeys::Gamepad_Special_Left)
	{
		Close();
	}
}

#undef LOCTEXT_NAMESPACE
