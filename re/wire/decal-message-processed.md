# Decal MessageProcessed

The x86 Decal Automation interface IACHooksEvents exposes
MessageProcessed(pbData, dwSize) at DISPID 6. In IDispatch::Invoke both
arguments are VT_I4. DISPPARAMS places the byte count first and the 32-bit
process-local pointer second. The pointer starts at the top-level opcode.
The buffer is borrowed for the synchronous callback. A consumer that keeps
the bytes must copy them while the callback is running.

## Delivery

Deliver one callback for each inbound game message after the world and
character projections and the network filter dispatch have run. The
callback carries the complete message bytes, including the game-event
envelope when present. Outbound game actions and local host notices do not
raise the callback. Replay applies the same delivery rule to the inbound
messages it dispatches.

The four-byte inbound character-logoff acknowledgment (`F653`) ends the
character's message stream. Stock dispatches it to the plugin and Echo
filters after `Logoff(Authorized)`. The terminal acknowledgment has no
`MessageProcessed` callback.

A source-only observer on stock Decal 2.9.8.3 recorded 559 messages across
16 inbound opcodes during login and play. For each, PluginBase.ServerDispatch
was immediately followed by the Echo server callback, then MessageProcessed
with the same length and payload digest. None of the 53 outbound messages
had a MessageProcessed counterpart. The 14 appraisal replies
(F7B0/00C9) followed that order too. When an appraisal raised the
world filter's IdentReceived change, that change preceded ServerDispatch.
The capture is private at AC/Reports/6776/20261203-dan-stock.

Decal.Adapter's FairIDQueue subscribes to CoreManager.MessageProcessed.
Adapter raises it from the IACHooksEvents sink. The identify queue needs
the appraisal reply there to retire the matching pending request.
Native already delivers the appraisal properties and world filter change,
but those callbacks alone leave the request pending and the timer resends
F7B1/00C8.
