#pragma once

#include "Misc/Optional.h"
#include "SocketSubsystem.h"
#include "Sockets.h"

class FInternetAddr;
namespace AcCore { struct FTransportEndpoint; }

/**
 * Asks the server a login goes to whether it is a classic GDL server (Classic Dereth 1.17), which keeps its own rules.
 * The credential-free status check has its own socket and repeats until answered: every GDL server answers it, only the
 * old ones with their refusal. The lobby's own checks do not cover a launcher login or a lost answer.
 */
class FAcNativeOldGdlCheck final
{
public:
	FAcNativeOldGdlCheck(ISocketSubsystem& Sockets, const AcCore::FTransportEndpoint& Server);

	/** True for a classic GDL server, false for a later one; unset until the server answers. */
	TOptional<bool> Poll(double Now);

private:
	FUniqueSocket Socket;
	double NextSend = 0.0;
};
