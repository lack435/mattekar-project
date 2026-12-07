# Native command endpoint (#6564)

A local pipe through which a tool on the same machine submits a typed line to the
logged-in native character, as the chat box does. It needs neither Decal nor the
plugin host. The release rehearsal sends its admin teleports through it.

## Lifetime and name

Every native session opens it next to its login, whether or not Decal is installed:
`\\.\pipe\Mattekar.Commands.v25.<pid>.<session-id>`. The `<pid>.<session-id>` part
is new for each login. After the character enters the world, the game log prints:

```
Native command endpoint <pid>.<session-id> for player 0x<id>
```

The session closes the pipe when it ends. A return to character selection keeps it,
and the next entry logs the same endpoint for the new character.

The pipe rejects remote clients (`PIPE_REJECT_REMOTE_CLIENTS`) and has one instance:
one request at a time. A client that finds it busy retries until its own deadline.

## Requests

The pipe speaks the [Decal action request](native-decal-actions.md) message format
(`shared/include/ac_decal_action_channel.h`, `AcDecal::FRequest` and `AcDecal::FReply`,
`ActionVersion` 24). The pipe name carries the same version, and both change together.

| Field | Value |
|---|---|
| `Version` | `ActionVersion` (24) |
| `RequestId` | Nonzero, chosen by the client; the reply echoes it |
| `PlayerId` | The id from the log line above |
| `Action` | 10 (`RunCommand`) |
| `First`, `Second`, `Third`, `ConfirmationRecord`, `Quantity`, `AutoStack` | 0 |
| `DeadlineMilliseconds` | `GetTickCount64()` deadline, at most 17 s ahead |

The line follows the request in the same message, as UTF-16LE, with 1 to 256
characters. The session handles it as a typed line in the chat box: an `@` line
goes to the server as a talk command, and a local `/` command runs locally. Unlike
Decal's `RunCommand`, the line is never offered to Decal plugins: no plugin host
reads this pipe.

## Replies

One `FReply` per request: `Version`, the `RequestId` and `PlayerId` echoed, a result
and a zero detail.

| Result | When |
|---|---|
| `Succeeded` (1) | The line was queued as a typed line |
| `InvalidArgument` (2) | A nonzero argument word, or a line that is blank or not text the chat box accepts |
| `StaleSession` (3) | No character is in the world, the id is not the logged-in character, or a logoff is pending |
| `Busy` (5) | The session's command queue is full |
| `Unsupported` (6) | Any action other than `RunCommand`, or a line the session cannot run |
| `Unavailable` (8) | The session could not take the line |

A malformed message gets no reply: the session drops the connection, as the Decal
endpoint does. That covers a wrong version, a zero request id, a deadline that has
passed or is more than 17 s ahead, or text that is missing, too long or an odd
number of bytes.
