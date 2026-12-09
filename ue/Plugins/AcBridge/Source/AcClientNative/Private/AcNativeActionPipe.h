#pragma once

#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "Templates/UniquePtr.h"
#include "ac_decal_action_channel.h"

namespace AcDecal
{
	class FActionPipeWin32;
}

/**
 * One local action pipe in the ac_decal_action_channel.h message format: one client and one request at a
 * time, polled without blocking. The Decal endpoint and the command endpoint each own one. Called only by
 * the transport thread.
 */
class FAcNativeActionPipe final
{
public:
	FAcNativeActionPipe();
	FAcNativeActionPipe(const FAcNativeActionPipe&) = delete;
	FAcNativeActionPipe& operator=(const FAcNativeActionPipe&) = delete;
	~FAcNativeActionPipe();

	/** Creates the pipe; local clients only. False when the name is taken or the pipe cannot be made. */
	bool Open(const FString& PipeName);
	void Close();
	bool IsOpen() const;

	bool Receive(AcDecal::FRequest& OutRequest, uint64& OutTicket);
	// The line a ChatText or RunCommand request carried; empty for any other request.
	const FString& GetRequestText() const { return RequestText; }
	void Reply(uint64 Ticket, AcDecal::EResult Result, uint32 Detail = 0);
	/** The connected client's process id, or 0 with no client. */
	uint32 GetClientProcessId() const;

private:
	void Reconnect();

#if PLATFORM_WINDOWS
	TUniquePtr<AcDecal::FActionPipeWin32> Pipe;
#endif
	AcDecal::FRequest Request{};
	FString RequestText;
	uint64 NextTicket = 0;
	uint64 RequestTicket = 0;
	bool bReplied = false;
};
