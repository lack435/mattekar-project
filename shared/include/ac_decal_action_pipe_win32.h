#pragma once

#include "ac_decal_action_channel.h"

#include <windows.h>

namespace AcDecal
{
	// The native action and command endpoints each serve one message per connection.
	// The transport thread polls this pipe, with at most one outstanding operation.
	class FActionPipeWin32 final
	{
	public:
		FActionPipeWin32() = default;
		FActionPipeWin32(const FActionPipeWin32&) = delete;
		FActionPipeWin32& operator=(const FActionPipeWin32&) = delete;
		~FActionPipeWin32() { Close(); }

		bool Open(const wchar_t* Name)
		{
			Close();
			Operation.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
			if (!Operation.hEvent)
			{
				return false;
			}
			Pipe = CreateNamedPipeW(Name, PIPE_ACCESS_DUPLEX | FILE_FLAG_FIRST_PIPE_INSTANCE | FILE_FLAG_OVERLAPPED,
				PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
				1, sizeof(FReply), MaxRequestBytes, 0, nullptr);
			if (IsOpen() && Listen())
			{
				return true;
			}
			Close();
			return false;
		}

		void Close()
		{
			if (IsOpen())
			{
				if (Pending != EPending::None)
				{
					CancelIoEx(Pipe, &Operation);
					DWORD Ignored = 0;
					GetOverlappedResult(Pipe, &Operation, &Ignored, TRUE);
				}
				CloseHandle(Pipe);
				Pipe = INVALID_HANDLE_VALUE;
			}
			if (Operation.hEvent)
			{
				CloseHandle(Operation.hEvent);
				Operation = {};
			}
			Pending = EPending::None;
			bConnected = false;
		}

		bool IsOpen() const { return Pipe != INVALID_HANDLE_VALUE; }

		uint32_t GetClientProcessId() const
		{
			ULONG ClientProcess = 0;
			if (bConnected && GetNamedPipeClientProcessId(Pipe, &ClientProcess))
			{
				return static_cast<uint32_t>(ClientProcess);
			}
			return 0;
		}

		void Reconnect()
		{
			if (!IsOpen() || Pending == EPending::Cancel)
			{
				return;
			}
			if (Pending != EPending::None)
			{
				CancelIoEx(Pipe, &Operation);
				Pending = EPending::Cancel;
			}
			DisconnectNamedPipe(Pipe);
			bConnected = false;
			PollConnection();
		}

		// The message buffer stays alive until the next read or close.
		const uint8_t* Read(uint64_t Now, DWORD& OutRead)
		{
			if (!IsOpen() || (!bConnected && !PollConnection()))
			{
				return nullptr;
			}
			if (Pending == EPending::None)
			{
				ReadStartedAt = Now;
				ResetOperation();
				if (ReadFile(Pipe, Message, sizeof(Message), &OutRead, &Operation))
				{
					return Message;
				}
				if (GetLastError() != ERROR_IO_PENDING)
				{
					Reconnect();
					return nullptr;
				}
				Pending = EPending::Read;
			}
			if (Pending == EPending::Read && PollOperation(OutRead))
			{
				return Message;
			}
			if (Pending == EPending::None || Now - ReadStartedAt > ActionTimeoutMilliseconds)
			{
				Reconnect();
			}
			return nullptr;
		}

		bool Write(const FReply& Reply)
		{
			ReplyBuffer = Reply;
			ResetOperation();
			DWORD Written = 0;
			if (WriteFile(Pipe, &ReplyBuffer, sizeof(ReplyBuffer), &Written, &Operation))
			{
				return Written == sizeof(ReplyBuffer);
			}
			if (GetLastError() == ERROR_IO_PENDING)
			{
				Pending = EPending::Write;
				return true;
			}
			return false;
		}

		// Once a reply is queued, keep the instance connected until the client reads it and closes.
		bool IsClientAlive(DWORD* OutAvailable = nullptr)
		{
			if (Pending == EPending::Write)
			{
				DWORD Written = 0;
				const bool bCompleted = PollOperation(Written);
				if (Pending == EPending::None && (!bCompleted || Written != sizeof(ReplyBuffer)))
				{
					return false;
				}
			}
			return bConnected && PeekNamedPipe(Pipe, nullptr, 0, nullptr, OutAvailable, nullptr);
		}

	private:
		enum class EPending : uint8_t { None, Connect, Read, Write, Cancel };

		void ResetOperation()
		{
			const HANDLE Event = Operation.hEvent;
			Operation = {};
			Operation.hEvent = Event;
			ResetEvent(Event);
		}

		bool PollOperation(DWORD& OutTransferred)
		{
			if (!HasOverlappedIoCompleted(&Operation))
			{
				return false;
			}
			Pending = EPending::None;
			return GetOverlappedResult(Pipe, &Operation, &OutTransferred, FALSE) != FALSE;
		}

		bool Listen()
		{
			ResetOperation();
			if (ConnectNamedPipe(Pipe, &Operation))
			{
				bConnected = true;
				return true;
			}
			const DWORD Error = GetLastError();
			if (Error == ERROR_PIPE_CONNECTED)
			{
				bConnected = true;
				return true;
			}
			if (Error == ERROR_IO_PENDING)
			{
				Pending = EPending::Connect;
				return true;
			}
			// A client can open and close between creating the instance and starting the listen.
			DisconnectNamedPipe(Pipe);
			return Error == ERROR_NO_DATA;
		}

		bool PollConnection()
		{
			if (Pending != EPending::None)
			{
				const bool bConnecting = Pending == EPending::Connect;
				DWORD Ignored = 0;
				const bool bCompleted = PollOperation(Ignored);
				if (Pending != EPending::None)
				{
					return false;
				}
				if (bConnecting && bCompleted)
				{
					bConnected = true;
					return true;
				}
				if (bConnecting)
				{
					DisconnectNamedPipe(Pipe);
				}
			}
			Listen();
			return bConnected;
		}

		HANDLE Pipe = INVALID_HANDLE_VALUE;
		OVERLAPPED Operation{};
		EPending Pending = EPending::None;
		bool bConnected = false;
		uint64_t ReadStartedAt = 0;
		uint8_t Message[MaxRequestBytes]{};
		FReply ReplyBuffer{};
	};
}
