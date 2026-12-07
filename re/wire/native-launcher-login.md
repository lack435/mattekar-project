# Launcher login on the native backend

## Retail argument boundary

The launcher starts the host in place of the retail client (ADR 0006). Windows
argument quoting is decoded before interpreting options; an option's following
value is data even when it resembles another option. Names are case insensitive.

| Argument | Retail launcher meaning | Native treatment |
| --- | --- | --- |
| `-a <account>` | Login account; ACE supplies the password separately | Account for the native login |
| `-v <password>` | ACE password | Transient credential, never forwarded as an argument |
| `-h <host>:<port>` | ACE server endpoint | Host and port for the native connection |
| `-h <host> -p <port> -a <account>:<password>` | GDLE launcher shape, without `-v`; split `-a` at its first colon | Decode the same credential and endpoint; native server compatibility remains the existing ADR 0059 boundary |
| `-user <character>` | Requested character, when supplied | Enter that eligible roster character once; absent or unmatched leaves character selection available |
| `-rodat on/off` | Controls retail DAT writes; the retail host forces read-only by default | No retail process or writable DAT mode is started |

An omitted server port is 9000. An explicit port must be decimal 1-65535.
Repeated login options retain their last value. Missing account, password, host
or option value refuses the attempt with a fixed message that contains none of
the supplied values. Other retail-only arguments are not forwarded to UE.

## Credential and lifecycle boundary

Native is the default for launcher and lobby logins. Outside a player install,
the last valid `-MattekarBackend=retail` override or `backend=retail` in the host
configuration retains the existing retail path; a player install runs native only
(#6607) and ignores both.

The editor stack toolbar keeps a per-project Retail or Native preference for
the next PIE session in `AcBridge.StackToolbar`. It drives `ac.NativeBackend`
before PIE starts. A backend fixed by the launch arguments is displayed and
cannot be changed in the toolbar. Changing the preference leaves the current
PIE session and any running retail client alone. The status follows the active
PIE backend when a session is running. In Native, Load Decal uses the lobby's
`lobby.json` preference and is available when both Decal and its native plugin
host are installed.

For a native launcher login the host creates the existing current-user-only,
local-only lobby pipe before starting UE. Its UE arguments contain only
`-MattekarBackend=native` and `-MattekarNativeLogin=<pipe>` in addition to the
host's ordinary release/mod metadata. The host does not forward the launcher's
argument string, account or password. The pipe is not a file. No credential is
written to a log, settings file or child environment.

The host sends one `LAUNCHER_LOGIN` record (kind 6) using the existing lobby
framing. It carries VERSION=1, HOST, PORT, EMULATOR, ACCOUNT, PASSWORD and optional
CHARACTER (field 12). Existing message meanings and the shared-memory ABI are
unchanged. The sender verifies that the connected pipe client belongs to the
UE process it started, including a packaged bootstrap's descendant process.

UE polls this one-shot link during startup, validates and consumes the record,
then closes it. It calls the same in-process `StartNative` handoff as lobby
Play. Password buffers are cleared after encoding, receipt and handoff, including
failure paths. The account is not saved into the lobby or credential vault.
The lobby's saved Load Decal choice applies normally, and character select offers
it too (#5934). A launcher's own Decal injection lands in the host, where Decal's
`Inject.dll` unloads itself from a process that is not the AC client, so it
neither loads Decal nor tells the host the launcher wanted it (#5888).

The connection starts without asking the player to choose a saved server or
account. If a character name was provided, the first roster selects an eligible
case-insensitive name match and requests world entry once. The server marks an
admin character's roster name with a leading `+`, which a launcher's saved name
usually omits: a requested name without one also matches that name with the `+`,
unless the roster holds the exact name, available or not. It never substitutes another character. Later logoff leaves normal character selection available.
Authentication, missing-character and link failures remain visible through the
normal native lobby status. The host monitors UE for its lifetime and never
starts `acclient.exe` on this path.
