#include "AcRetailBookPage.h"

#include "AcBookDomain.h"
#include "AcOriginalViewUiAppearance.h"
#include "AcRetailUiDomain.h"
#include "AcRetailWindowSurface.h"
#include "Engine/World.h"
#include "HAL/PlatformApplicationMisc.h"
#include "HAL/PlatformTime.h"
#include "Input/Events.h"
#include "InputCoreTypes.h"
#include "Misc/Char.h"

// The Book and its page menu (re/wire/ui-book.md).
namespace AcBookRetail
{
	static constexpr uint32 Layout = 0x21000019u;
	static constexpr uint32 Root = 0x1000010Du;
	static constexpr uint32 Close = 0x1000010Eu;
	static constexpr uint32 Title = 0x1000010Fu;
	static constexpr uint32 Text = 0x10000111u;
	static constexpr uint32 Previous = 0x10000114u;
	static constexpr uint32 Next = 0x10000115u;
	static constexpr uint32 Menu = 0x10000470u;
	static constexpr uint32 MenuLayout = 0x21000043u;
	static constexpr uint32 SelectedAuthor = 0x10000473u;
	static constexpr uint32 Arrow = 0x10000474u;
	static constexpr uint32 Popup = 0x10000475u;
	static constexpr uint32 PageList = 0x10000476u;
	static constexpr uint32 RowAuthor = 0x10000478u;
	static constexpr uint32 RowNumber = 0x10000479u;
	static constexpr uint32 SelectedNumber = 0x1000047Bu;
	static constexpr uint32 Normal = 1u;
	static constexpr uint32 Open = 6u;
	static constexpr uint32 Disabled = 0xDu;
	static constexpr int32 MenuWidth = 292;
	static constexpr int32 RowHeight = 18;
	static constexpr int32 VisibleRows = 5;
}

static FString BookPageNumber(int32 Index)
{
	return Index >= 0 ? FString::Printf(TEXT("Page %d"), Index + 1) : FString();
}

static FString BookPageAuthor(const FAcBookPageState* Page)
{
	if (!Page)
	{
		return TEXT("(blank)");
	}
	return Page->Author.IsEmpty() ? FString() : FString(TEXT("- ")) + Page->Author;
}

void UAcRetailBookPage::Sync(UWorld& World, UAcBookDomain& Domain, UAcRetailUiDomain& InHost,
	const TSharedPtr<const IAcOriginalViewUiAppearance>& InAppearance)
{
	if (Appearance != InAppearance)
	{
		Release();
		Appearance = InAppearance;
	}
	Book = &Domain;
	Host = &InHost;
	if (!EnsureSurface(World))
	{
		return;
	}
	if (Generation != Domain.GetBookGeneration() || PageIndex != Domain.GetCurrentPage())
	{
		EndEdit();
		SetMenuOpen(false);
		Generation = Domain.GetBookGeneration();
		PageIndex = Domain.GetCurrentPage();
	}
	if (bEditing && (!Domain.IsPageEditable() || Domain.IsBusy()))
	{
		EndEdit();
	}
	Caret = FMath::Min(Caret, Domain.GetDraft().Len());
	Refresh(Domain);
	const TWeakObjectPtr<UAcBookDomain> WeakBook(&Domain);
	FAcRetailPanelPageActions Actions;
	Actions.Close = [WeakBook]()
	{
		if (UAcBookDomain* CurrentBook = WeakBook.Get())
		{
			CurrentBook->Close();
		}
	};
	Actions.bRemembersPage = true;
	InHost.HostPanelPage(*Surface, Window, MoveTemp(Actions));
}

bool UAcRetailBookPage::EnsureSurface(UWorld& World)
{
	if (Surface)
	{
		return true;
	}
	using namespace AcBookRetail;
	if (!Appearance)
	{
		return false;
	}
	Window = Appearance->CreateRetailWindow(Layout, Root);
	if (!Window)
	{
		return false;
	}
	Surface = CreateWidget<UAcRetailWindowSurface>(&World, UAcRetailWindowSurface::StaticClass());
	if (!Surface)
	{
		Window.Reset();
		return false;
	}
	Window->SetVisible(Root, true);
	Surface->Bind(Window);
	const TWeakObjectPtr<UAcRetailBookPage> Weak(this);
	Surface->OnButtonClicked = [Weak](uint32 ElementId)
	{
		if (UAcRetailBookPage* Page = Weak.Get())
		{
			Page->HandleButton(ElementId);
		}
	};
	Surface->OnPressed = [Weak](const FIntPoint& Pixel)
	{
		// The book's pages are its own text: a press there stays with the book.
		if (UAcRetailBookPage* Page = Weak.Get())
		{
			Page->HandlePress(Pixel);
		}
		return true;
	};
	Surface->OnEditPressed = [Weak](const FIntPoint& Pixel)
	{
		UAcRetailBookPage* Page = Weak.Get();
		return Page && Page->BeginEdit(Pixel);
	};
	Surface->OnEditCharacter = [Weak](TCHAR Character)
	{
		UAcRetailBookPage* Page = Weak.Get();
		return Page && Page->HandleCharacter(Character);
	};
	Surface->OnEditKey = [Weak](const FKeyEvent& Event)
	{
		UAcRetailBookPage* Page = Weak.Get();
		return Page && Page->HandleEditKey(Event);
	};
	Surface->OnEditFocusLost = [Weak]()
	{
		if (UAcRetailBookPage* Page = Weak.Get())
		{
			Page->EndEdit();
		}
	};
	return true;
}

void UAcRetailBookPage::Release()
{
	EndEdit();
	SetMenuOpen(false);
	if (Surface)
	{
		if (UAcRetailUiDomain* CurrentHost = Host.Get())
		{
			CurrentHost->ReleasePanelPage(*Surface);
		}
		Surface->Bind(nullptr);
	}
	Surface = nullptr;
	MenuSurface = nullptr;
	Window.Reset();
	MenuWindow.Reset();
	Appearance.Reset();
	Book.Reset();
	Host.Reset();
	Generation = 0u;
	PageIndex = INDEX_NONE;
}

void UAcRetailBookPage::Refresh(const UAcBookDomain& Domain)
{
	using namespace AcBookRetail;
	Window->SetText(Title, Domain.GetTitle());
	Window->SetWrappedText(Text, Domain.IsPageRequestPending() ? FString() : Domain.GetDraft());
	Window->SetState(Previous, PageIndex > 0 ? Normal : Disabled);
	Window->SetState(Next, PageIndex + 1 < Domain.GetMenuPageCount() ? Normal : Disabled);
	Window->SetText(SelectedNumber, BookPageNumber(PageIndex));
	Window->SetText(SelectedAuthor, PageIndex >= 0 ? BookPageAuthor(Domain.FindCurrentPage()) : FString());
	const bool bShowCaret = bEditing && FMath::Fmod(FPlatformTime::Seconds() - LastEditSeconds, 1.0) < 0.5;
	Window->SetTextCaret(Text, bShowCaret ? TOptional<int32>(Caret) : TOptional<int32>());
	RefreshMenu(Domain);
	Surface->Present();
}

void UAcRetailBookPage::RefreshMenu(const UAcBookDomain& Domain)
{
	using namespace AcBookRetail;
	FIntRect Box;
	const int32 Count = Domain.GetMenuPageCount();
	if (!bMenuOpen || Count == 0 || !Window->FindElementRect(Menu, Box))
	{
		return;
	}
	if (!MenuWindow)
	{
		MenuWindow = Appearance->CreateRetailWindow(MenuLayout, Popup);
	}
	if (!MenuSurface && MenuWindow && Surface->GetWorld())
	{
		MenuSurface = CreateWidget<UAcRetailWindowSurface>(Surface->GetWorld(), UAcRetailWindowSurface::StaticClass());
		if (MenuSurface)
		{
			const TWeakObjectPtr<UAcRetailBookPage> Weak(this);
			MenuSurface->OnSlotPressed = [Weak](uint32 ListId, int32 Index)
			{
				if (UAcRetailBookPage* Page = Weak.Get(); Page && ListId == AcBookRetail::PageList)
				{
					Page->ChoosePage(Index);
				}
			};
			MenuSurface->Bind(MenuWindow);
		}
	}
	if (!MenuSurface)
	{
		return;
	}
	TArray<FAcRetailListRow> Rows;
	Rows.Reserve(Count);
	for (int32 Index = 0; Index < Count; ++Index)
	{
		FAcRetailListRow& Row = Rows.AddDefaulted_GetRef();
		Row.TemplateKey = RowAuthor;
		Row.State = Index == PageIndex ? Open : Normal;
		Row.Fields.Add({RowAuthor, BookPageAuthor(Domain.FindPage(Index))});
		Row.Fields.Add({RowNumber, BookPageNumber(Index)});
	}
	MenuWindow->ResizeRoot(FIntPoint(MenuWidth, FMath::Min(Count, VisibleRows) * RowHeight));
	MenuWindow->SetLayoutList(PageList, MenuLayout, Rows, PageIndex);
	if (bRevealMenuPage && PageIndex >= 0)
	{
		MenuWindow->RevealItemListRow(PageList, PageIndex);
	}
	bRevealMenuPage = false;
	Surface->SetPopup(MenuSurface, FIntPoint(Box.Min.X, Box.Max.Y - 1));
}

void UAcRetailBookPage::SetMenuOpen(bool bOpen)
{
	bRevealMenuPage = bOpen && !bMenuOpen;
	bMenuOpen = bOpen;
	if (Window)
	{
		Window->SetState(AcBookRetail::Arrow, bOpen ? AcBookRetail::Open : AcBookRetail::Normal);
	}
	if (!bOpen && Surface)
	{
		Surface->SetPopup(nullptr, FIntPoint::ZeroValue);
	}
}

void UAcRetailBookPage::ChoosePage(int32 Page)
{
	SetMenuOpen(false);
	if (UAcBookDomain* Domain = Book.Get())
	{
		Domain->SelectPage(Page);
	}
}

void UAcRetailBookPage::HandleButton(uint32 ElementId)
{
	using namespace AcBookRetail;
	if (UAcBookDomain* Domain = Book.Get())
	{
		if (ElementId == Arrow || ElementId == Menu)
		{
			EndEdit();
			SetMenuOpen(!bMenuOpen);
		}
		else if (ElementId == Close)
		{
			Domain->Close();
		}
		else if (ElementId == Previous)
		{
			ChoosePage(PageIndex - 1);
		}
		else if (ElementId == Next)
		{
			ChoosePage(PageIndex + 1);
		}
	}
}

void UAcRetailBookPage::HandlePress(const FIntPoint& Pixel)
{
	FIntRect Box;
	const bool bMenu = Window->FindElementRect(AcBookRetail::Menu, Box) && Box.Contains(Pixel);
	EndEdit();
	SetMenuOpen(bMenu && !bMenuOpen);
}

bool UAcRetailBookPage::BeginEdit(const FIntPoint& Pixel)
{
	UAcBookDomain* Domain = Book.Get();
	FIntRect Box;
	if (!Domain || !Domain->IsPageEditable() || Domain->IsBusy() ||
		!Window->FindElementRect(AcBookRetail::Text, Box) || !Box.Contains(Pixel))
	{
		return false;
	}
	SetMenuOpen(false);
	bEditing = true;
	MoveCaret(Window->FindWrappedTextCaretAt(AcBookRetail::Text, Pixel).Get(Domain->GetDraft().Len()));
	Surface->BeginKeyboardEdit();
	return true;
}

void UAcRetailBookPage::EndEdit()
{
	if (!bEditing)
	{
		return;
	}
	bEditing = false;
	Window->SetTextCaret(AcBookRetail::Text, {});
	Surface->EndKeyboardEdit();
}

bool UAcRetailBookPage::HandleCharacter(TCHAR Character)
{
	if (!bEditing)
	{
		return false;
	}
	if (Character == TEXT('\n') || !FChar::IsControl(Character))
	{
		FString Insertion;
		Insertion.AppendChar(Character);
		ReplaceText(Caret, 0, Insertion);
	}
	return true;
}

static int32 BookLineStart(const FString& Text, int32 Position)
{
	while (Position > 0 && Text[Position - 1] != TEXT('\n'))
	{
		--Position;
	}
	return Position;
}

static int32 BookLineEnd(const FString& Text, int32 Position)
{
	while (Position < Text.Len() && Text[Position] != TEXT('\n'))
	{
		++Position;
	}
	return Position;
}

bool UAcRetailBookPage::HandleEditKey(const FKeyEvent& Event)
{
	const UAcBookDomain* Domain = Book.Get();
	if (!Domain || !bEditing)
	{
		return false;
	}
	const FString& Text = Domain->GetDraft();
	const int32 Length = Text.Len();
	const FKey Key = Event.GetKey();
	if (Key == EKeys::Escape)
	{
		EndEdit();
	}
	else if (Event.IsControlDown() && Key == EKeys::V)
	{
		FString Paste;
		FPlatformApplicationMisc::ClipboardPaste(Paste);
		Paste.ReplaceInline(TEXT("\r\n"), TEXT("\n"));
		Paste.ReplaceInline(TEXT("\r"), TEXT("\n"));
		ReplaceText(Caret, 0, Paste);
	}
	else if (Key == EKeys::Enter)
	{
		HandleCharacter(TEXT('\n'));
	}
	else if (Key == EKeys::BackSpace && Caret > 0)
	{
		ReplaceText(Caret - 1, 1, FString());
	}
	else if (Key == EKeys::Delete && Caret < Length)
	{
		ReplaceText(Caret, 1, FString());
	}
	else if (Key == EKeys::Left || Key == EKeys::Right)
	{
		MoveCaret(Caret + (Key == EKeys::Left ? -1 : 1));
	}
	else if (Key == EKeys::Home || Key == EKeys::End)
	{
		const bool bHome = Key == EKeys::Home;
		MoveCaret(Event.IsControlDown() ? (bHome ? 0 : Length)
			: (bHome ? BookLineStart(Text, Caret) : BookLineEnd(Text, Caret)));
	}
	else if (Key == EKeys::Up || Key == EKeys::Down)
	{
		const int32 Start = BookLineStart(Text, Caret);
		const int32 End = BookLineEnd(Text, Caret);
		if (Key == EKeys::Up && Start > 0)
		{
			MoveCaret(FMath::Min(BookLineStart(Text, Start - 1) + Caret - Start, Start - 1));
		}
		else if (Key == EKeys::Down && End < Length)
		{
			MoveCaret(FMath::Min(End + 1 + Caret - Start, BookLineEnd(Text, End + 1)));
		}
	}
	return true;
}

void UAcRetailBookPage::ReplaceText(int32 Start, int32 Count, const FString& Insertion)
{
	if (UAcBookDomain* Domain = Book.Get(); Domain && Domain->IsPageEditable() && !Domain->IsBusy())
	{
		const FString& Text = Domain->GetDraft();
		const int32 Retained = Text.Len() - Count;
		const int32 Space = FMath::Max(0, Domain->GetPageCharacterLimit() - Retained);
		Domain->SetDraft(Text.Left(Start) + Insertion.Left(Space) + Text.Mid(Start + Count));
		MoveCaret(Start + FMath::Max(0, Domain->GetDraft().Len() - Retained));
	}
}

void UAcRetailBookPage::MoveCaret(int32 Position)
{
	if (const UAcBookDomain* Domain = Book.Get())
	{
		Caret = FMath::Clamp(Position, 0, Domain->GetDraft().Len());
		LastEditSeconds = FPlatformTime::Seconds();
	}
}
