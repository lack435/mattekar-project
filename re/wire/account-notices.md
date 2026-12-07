# Account notices

These are complete little-endian application messages, independent of the
current character and valid before entering the world. The packed strings
use the narrow format in [communication-events.md](communication-events.md).

| Opcode | Name | Payload after the opcode | Retail consumer (VA) |
|---|---|---|---|
| 0xF7DC | AccountBooted | packed reason | `0x563810` |
| 0xF7C1 | AccountBanned | i32 remaining ban seconds, packed reason | `0x563970` |
| 0xF651 | AwaitingSubscriptionExpiration | u32 remaining seconds | `0x55E380` |

The UI dispatcher at `0x55BCD0` passes the remaining payload to the boot and
ban consumers. For subscription expiry it reads one word and passes its
value. The core requires every field, clears the result on wrong type or
truncation, and ignores trailing bytes.

## Presentation and lifetime

Boot displays `You have been booted from Asheron's Call<reason>.`. An empty
reason uses ` for Code of Conduct Violations`. Ban seconds <= 0 means an
indefinite ban and displays `You have been banned from Asheron's
Call<reason>.`. A positive duration means a temporary ban. Retail rounds the
current local clock up to the next minute, adds the duration, and displays
the resulting local date/time plus the reason. Native keeps that calculation
and uses an explicit `YYYY-MM-DD HH:MM:SS` local date format. It omits the
retired retail support-site appeals link. Both reasons are server text, not
format strings.

Native records the final text in the session update before closing its
transport. World teardown must not clear it. The lobby shows it while
closing and after the session ends, until another login attempt replaces
the session. Later session-ended packets or generic disconnects cannot
replace the account reason. A boot/ban is already a server termination;
native sends the transport disconnect rather than waiting for character
logoff confirmation.

Subscription warnings do not close the session. Retail constructs this text:

- 0 or 1 seconds: `*** YOUR SUBSCRIPTION EXPIRES IN LESS THAN 1 SECOND. PLEASE LOG OUT. ***\n`
- 2 through 60: `*** YOUR SUBSCRIPTION EXPIRES IN LESS THAN <seconds> SECONDS. PLEASE LOG OUT. ***\n`
- Above 60: `*** WARNING: Your subscription to this game runs out in less than <ceil(seconds / 60)> minutes. ***\n`

The installed retail build passes this buffer to `0x509420`, which is a
`ret 4` no-op; this build therefore does not actually display it. Native
matches that behavior: decode the duration and allow verbose diagnostic
logging, but publish no chat line, popup or lobby status, in either native
presentation mode. It does not invent a ban, renew a subscription, or
terminate the session on a local countdown; the server controls those actions.
