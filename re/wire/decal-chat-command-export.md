# Decal chat command export

Plugins import the undecorated `DispatchOnChatCommand` symbol from
`Decal.dll`. The installed x86 Decal 2.9.8.3 export takes the address of
a caller-owned BSTR as its first argument and leaves stack cleanup to the
caller on both observed return paths (#6800). The native compatibility
forwarder must expose the same x86 cdecl calling convention.

UtilityBelt supplies a second 32-bit target argument for its think and
command output (#5557). The observed stock wrapper reads only the first
argument. The native host continues to accept the target without using it.
Stock callers can use the low result byte as the handled flag. The stock
path without a chat service clears that byte without setting the full
register. A retained stock command trace observed false during setup and
true for live VTank commands using that byte.

The native export offers the supplied line to the plugin chat parser and
normalizes the result to 1 when a plugin eats it and 0 otherwise. The
caller may send an uneaten line through `InvokeChatParser`. The compatibility
export itself does not send the line to the game.

A plugin may call the export from inside its own chat parser handler:
UtilityBelt's aliases run their `ChatCommand` action this way while they
answer the typed line. The nested line is offered to the plugins too, so a
command another plugin (or the same one) handles is eaten rather than sent to
the server (#7806). The host bounds this nesting at a few levels. Plugin chat
text and `InvokeChatParser` still raise no interception from inside a handler.
