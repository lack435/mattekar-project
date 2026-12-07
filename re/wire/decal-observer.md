# Decal observer delivery

The stage 0 raw message ring retains the outbound EnterWorldRequest
(0xF7C8) and inbound EnterGameServerReady (0xF7DF). See the
[login layouts](login-messages.md) for their wire format.

In one same-session comparison, installed Decal Adapter 2.9.8.3 did not
deliver these two pre-world records to the registered observer. After
these records, the sidecar's callbacks matched all 235 retail callbacks
in direction, opcode, length, and payload digest, in order and with
duplicates preserved. The ring reported zero producer drops and zero
reader laps. Keep both records in the raw stream when comparing the
delivery boundary with a plugin trace.
