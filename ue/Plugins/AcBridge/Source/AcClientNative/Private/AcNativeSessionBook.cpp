#include "AcNativeSessionWorker.h"

#include "AcNativeSession.h"
#include "Misc/ScopeLock.h"

bool FAcNativeSessionWorker::CopyBook(uint32& InOutRevision, FAcNativeBookSnapshot& Out) const
{
	FScopeLock Lock(&UpdateMutex);
	if (Update.Phase != EAcNativeSessionPhase::InWorld || PublishedBookRevision == InOutRevision)
	{
		return false;
	}
	Out = PublishedBook;
	InOutRevision = PublishedBookRevision;
	return true;
}

bool FAcNativeSessionWorker::RequestBook(FAcNativeBookCommand Command, uint32& OutRequest)
{
	FScopeLock Lock(&UpdateMutex);
	if (bCloseRequested.load() || Update.Phase != EAcNativeSessionPhase::InWorld ||
		!PublishedBook.bOpen || PublishedBook.BookId != Command.BookId ||
		PublishedBook.OpenGeneration != Command.OpenGeneration)
	{
		return false;
	}
	Command.Request = ++NextBookRequest;
	if (GameplayCommands.Enqueue(MoveTemp(Command)) != EAcNativeGameplayResult::Queued)
	{
		return false;
	}
	OutRequest = NextBookRequest;
	return true;
}

bool FAcNativeSessionWorker::SendBookAction(AcCore::EBookActionType Type, uint32 BookId, int32 Page,
	std::string_view Text)
{
	const uint32 Sequence = LastActionSequence.load() + 1;
	return SendGameAction(Sequence, AcCore::EncodeBookAction(Sequence, Type, BookId, Page, Text));
}

void FAcNativeSessionWorker::TickBook(double Now)
{
	Book.Tick(Now, [this](AcCore::EBookActionType Type, uint32 BookId, int32 Page, std::string_view Text)
	{
		return SendBookAction(Type, BookId, Page, Text);
	});
	FScopeLock Lock(&UpdateMutex);
	PublishBookLocked();
}

void FAcNativeSessionWorker::ApplyBookRequest(const FAcNativeBookCommand& Command)
{
	Book.Apply(Command, [this](AcCore::EBookActionType Type, uint32 BookId, int32 Page, std::string_view Text)
	{
		return SendBookAction(Type, BookId, Page, Text);
	});
	FScopeLock Lock(&UpdateMutex);
	PublishBookLocked();
}

void FAcNativeSessionWorker::PublishBookLocked()
{
	if (Update.Phase == EAcNativeSessionPhase::InWorld && PublishedBookRevision != Book.GetRevision())
	{
		PublishedBook = Book.GetSnapshot();
		PublishedBookRevision = Book.GetRevision();
	}
}

bool FAcNativeSession::CopyBook(uint32& InOutRevision, FAcNativeBookSnapshot& Out) const
{
	return Worker && Worker->CopyBook(InOutRevision, Out);
}

bool FAcNativeSession::RequestBook(FAcNativeBookCommand Command, uint32& OutRequest)
{
	return Worker && Worker->RequestBook(MoveTemp(Command), OutRequest);
}
