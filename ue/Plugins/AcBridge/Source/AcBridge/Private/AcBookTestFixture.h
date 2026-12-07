#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "AcBookDomain.h"
#include "AcBookWidget.h"
#include "AcNotificationsDomain.h"
#include "AcUiEscape.h"
#include "AcUiWindowManager.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiKitChrome.h"
#include "Kit/AcUiStateBlock.h"
#include "Kit/AcUiWindowFrame.h"

#include "Blueprint/WidgetTree.h"

#include "AcHudLayoutTestViewport.h"

// #3987: the Book window's test fixture (AcBookTests.cpp, AcBookWritingTests.cpp), driven through its domain with no
// bridge: the session comes through the test access as the bridge would publish it, and requests go to a recorder that
// hands out publish seqs (and can be "busy", as a bridge that has not taken the last request is). The bridge's answer
// is the session's last request seq, result and refusal.

namespace AcBookTests
{
	constexpr uint32 Epoch = 7u;
	constexpr uint32 BookIid = 0x8000A1B2u;
	/** The player, as the frame context carries them: the author of their own pages. */
	constexpr uint32 PlayerIid = 0x50000016u;

	struct FSentRequest
	{
		uint32 BridgeEpoch = 0u;
		uint32 BookGeneration = 0u;
		uint32 Operation = 0u;
		int32 Page = 0;
		/** A SET_PAGE_TEXT's text. */
		FString Text;
		uint32 Seq = 0u;
	};

	inline FAcBookPageState MakePage(const TCHAR* Text, const TCHAR* Author = TEXT(""), bool bTextIncluded = true)
	{
		FAcBookPageState Page;
		Page.Text = bTextIncluded ? Text : TEXT("");
		Page.Author = Author;
		Page.AuthorId = 0xFFFFFFFFu;
		Page.bTextIncluded = bTextIncluded;
		return Page;
	}

	/** A page of the player's own, which retail lets them change. */
	inline FAcBookPageState MakeOwnPage(const TCHAR* Text, const TCHAR* Author = TEXT("Lenna"))
	{
		FAcBookPageState Page = MakePage(Text, Author);
		Page.AuthorId = PlayerIid;
		Page.bEditable = true;
		return Page;
	}

	struct FBookFixture
	{
		FHudLayoutTestViewport Viewport;
		UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
		UAcBookDomain* Domain = NewObject<UAcBookDomain>();
		UAcNotificationsDomain* Notifications = NewObject<UAcNotificationsDomain>();
		UAcBookWidget* Window = nullptr;
		TArray<FSentRequest> Sent;
		/** False: the bridge has not taken the last request, so the writer refuses a new one. */
		bool bBridgeFree = true;
		uint32 NextSeq = 30u;
		FAcBookSessionState Session;

		FBookFixture()
		{
			Window = CreateWidget<UAcBookWidget>(Viewport.World, UAcBookWidget::StaticClass());
			Domain->RegisterWindowHooks(*WindowManager);
			Domain->ConnectForTesting(Window, Notifications,
				[this](uint32 BridgeEpoch, uint32 Generation, uint32 Operation, int32 Page, const FString& Text,
					uint32& OutSeq)
				{
					if (!bBridgeFree)
					{
						return false;
					}
					OutSeq = ++NextSeq;
					Sent.Add({BridgeEpoch, Generation, Operation, Page, Text, OutSeq});
					return true;
				});
			Domain->SetPlayerForTesting(PlayerIid);
			WindowManager->Present(Window);
			Session.bValid = true;
			Session.BridgeEpoch = Epoch;
		}

		~FBookFixture()
		{
			Window->RemoveFromParent();
		}

		/** Using a book: retail's window opens it (a new generation) at its first page and shows. */
		void OpenBook(const TCHAR* Title, TArray<FAcBookPageState> Pages, int32 CurrentPage = 0)
		{
			Session.bOpen = true;
			Session.bShown = true;
			Session.BookIid = BookIid;
			++Session.BookGeneration;
			Session.Title = Title;
			Session.SourcePageCount = static_cast<uint32>(Pages.Num());
			Session.Pages = MoveTemp(Pages);
			Session.CurrentPage = CurrentPage;
			Publish();
		}

		/** A book of Count prewritten pages, each saying which it is. */
		void OpenNumberedBook(int32 Count)
		{
			TArray<FAcBookPageState> Pages;
			for (int32 Index = 0; Index < Count; ++Index)
			{
				Pages.Add(MakePage(*FString::Printf(TEXT("The words on page %d."), Index + 1)));
			}
			OpenBook(TEXT("A Traveler's Notes"), MoveTemp(Pages));
		}

		void Publish(bool bInWorld = true) { Domain->ApplyForTesting(&Session, bInWorld); }
		void Tick(float Dt = 0.0f) { Domain->ApplyForTesting(nullptr, true, Dt); }

		/** The bridge took the newest request with Result (and Refusal); a page it showed is the session's page. */
		void Answer(uint32 Result = AC_BOOK_RESULT_DONE, uint32 Refusal = AC_BOOK_REFUSAL_NONE)
		{
			const FSentRequest& Last = Sent.Last();
			Session.LastRequestSeq = Last.Seq;
			Session.LastResult = Result;
			Session.LastRefusal = Refusal;
			if (Result == AC_BOOK_RESULT_DONE && Last.Operation == AC_BOOK_OP_SHOW_PAGE)
			{
				Session.CurrentPage = Last.Page;
			}
			Publish();
		}

		uint32 LastOperation() const { return Sent.IsEmpty() ? 0u : Sent.Last().Operation; }

		template <typename WidgetType>
		WidgetType* Find(const TCHAR* Name) const
		{
			return Cast<WidgetType>(AcUiKitChrome::Resolve(*Window->WidgetTree, nullptr, Name));
		}

		void Click(const TCHAR* Name) const
		{
			if (UAcUiButton* Button = Find<UAcUiButton>(Name))
			{
				Button->OnClicked.Broadcast();
			}
		}

		FString Title() const
		{
			const UAcUiWindowFrame* Frame = Window->GetWindowFrame();
			return Frame ? Frame->GetTitle().ToString() : FString();
		}

		FString Footer() const
		{
			const UAcUiWindowFrame* Frame = Window->GetWindowFrame();
			return Frame ? Frame->GetStatus().ToString() : FString();
		}

		FString PageText() const { return Window->GetPageText().ToString(); }
		FString State() const { return Window->IsStateShown() ? Window->GetPageState()->GetTitle().ToString() : FString(); }
		bool IsShown() const { return Window->IsEffectivelyShown(); }

		/** One Escape through the window steps, as HandleEscape walks them: the label of the step that consumed it. */
		FString PressEscape() const
		{
			FAcUiEscapeInputs Inputs;
			WindowManager->DescribeEscapeWindows(Inputs.WindowsBottomFirst);
			WindowManager->DescribeEscapeFocus(Inputs);
			TArray<FAcUiEscapeStep> Steps;
			AcUiEscape::BuildEscapePlan(Inputs, Steps);
			for (const FAcUiEscapeStep& Step : Steps)
			{
				if (Step.Kind == EAcUiEscapeStepKind::OpenSystemMenu)
				{
					return AcUiEscape::DescribeStep(Step);
				}
				UObject* Consumer = nullptr;
				bool bOpenSystemMenu = false;
				if (WindowManager->RunEscapeWindowStep(Step, Consumer, &bOpenSystemMenu))
				{
					return AcUiEscape::DescribeStep(Step);
				}
			}
			return FString();
		}

		void Paint() const
		{
			for (int32 Frame = 0; Frame < 3; ++Frame)
			{
				PaintHudLayoutTestViewport(Viewport, FIntPoint(1920, 1080));
			}
		}
	};

	/** A whole publish into the test's block: a valid, open, shown book with Pages, at seq Seq. */
	inline void PublishBook(AcBookSession& Book, uint32 Seq, uint32 PageCount)
	{
		FMemory::Memzero(&Book, sizeof(AcBookSession));
		Book.schema = AC_BOOK_SCHEMA;
		Book.flags = AC_BOOK_VALID | AC_BOOK_OPEN | AC_BOOK_SHOWN;
		Book.bridge_epoch = Epoch;
		Book.book_iid = BookIid;
		Book.book_generation = 3u;
		Book.max_pages = 10u;
		Book.max_chars_per_page = 1000u;
		Book.source_page_count = PageCount;
		Book.page_count = PageCount;
		Book.current_page = 0;
		Book.last_request_seq = 12u;
		Book.last_result = AC_BOOK_RESULT_DONE;
		FCStringAnsi::Strncpy(Book.title, "A Letter", AC_BOOK_TITLE_MAX);
		for (uint32 Index = 0u; Index < PageCount; ++Index)
		{
			AcBookPage& Page = Book.pages[Index];
			Page.flags = AC_BOOK_PAGE_TEXT_INCLUDED;
			Page.author_id = 0x50000001u;
			FCStringAnsi::Strncpy(Page.author, "Aragorn of Thistledown", AC_BOOK_AUTHOR_MAX);
			FCStringAnsi::Strncpy(Page.text, "Dear friend,\nThe road is long.", AC_BOOK_PAGE_TEXT_MAX);
			Page.text_length = static_cast<uint32>(FCStringAnsi::Strlen(Page.text));
		}
		Book.seq = Seq;
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS
