# Decal trade accept, decline, reset and end

The public parameterless IACHooks trade methods dispatch requests through the
client's trade system. They differ from the first-party window's intent guards.
Only the server confirms acceptance, clears offers or transfers ownership.

## Stock observations

A typed SDK control used generated primary and partner characters, hidden
sim-only, with one fresh six-Apple stack. The partner never accepted. The
primary accepted, declined, reset and cancelled; no transfer occurred. Every
qualified call returned S_OK.

- Before any trade registration, TradeAccept sent F7B1/0x1FA with a 48-byte
  message: partner zero, stamp -1.0, status zero, initiator zero, own acceptance
  one, partner acceptance zero and both lists empty. The server echoed the
  primary's acceptance even though no trade was registered.
- Closed TradeDecline, TradeReset and TradeEnd sent their ordinary 12-byte
  requests, 0x1FB, 0x204 and 0x1F7. Decline received its own server event;
  closed reset/end had no matching reset/close event in this control.
- After ordinary use opened the trade, accepting an empty offer sent 48 bytes
  with the registered partner/stamp, status two, initiator one, own acceptance
  one and empty lists. The partner's acceptance stayed zero.
- After adding the fresh Apple through TradeAdd, accept and repeated accept
  each sent 56 bytes with that one whole-item content profile. Both received
  the primary's own acceptance event. No selected-quantity split occurred.
- Decline received the primary's decline event. Reset received ResetTrade and
  cleared the offer; End received CloseTrade. Repeating End while closed still
  sent 0x1F7 and returned S_OK, without another close event.

The authored reader, typed calls and captures remain local under
`out/decal-trade-group/` in the measuring checkout. The packet layouts are in
[inventory events](inventory-events.md); the ordinary window is described in
[UI trade](ui-trade.md).

## Native route

Action protocol v19 appends TradeAccept (33), TradeDecline (34), TradeReset (35)
and TradeEnd (36) after v18's advancement methods. All argument words are zero;
the request remains 48 bytes. Rebuild matching host and editor after syncing.

The native transport thread builds these requests with the ordinary trade
encoder and shared action sequence. Accept copies the server-confirmed
registration and ordered offers into the wire snapshot, setting only the
request's own-acceptance word. It does not predict acceptance in the world
state. An initially closed snapshot has the measured zero partner/status and
-1 stamp; an empty registered trade is still a valid SDK acceptance request.
Decline, reset and end have no argument payload. Server events update the
ordinary trade model and its visible windows.

The SDK reply acknowledges local dispatch rather than a server response.
There is no pending ACK for these raw methods: closed reset/end can receive
none. Native retains its busy-trade protection; End remains available to cancel
or recover a pending trade. Busy/Refused use the host's existing retail-request
S_OK normalization. Malformed arguments and transport failures retain errors.

The first-party planner keeps its open-trade, empty-offer, capacity and current
generation checks. The shared wire codec accepts the grammatical initially
closed acceptance; it does not relax those player-intent checks.

Only initially closed acceptance was measured. Retail can retain prior
registration metadata after a close (see the trade-system notes); native's
closed snapshot resets to the initial form. Acceptance after a previously
closed registration is an unqualified metadata boundary. Partner-side
acceptance and an actual completed transfer were deliberately outside this
control.

## WorldFilter notifications

A matched stock and native open, single-item offer and initiator cancellation
recorded these callbacks on the stock Decal World filter:

| Inbound game event | IWorldEvents callback | DISPID | Arguments |
| --- | --- | --- | --- |
| F7B0/0x01FD RegisterTrade | EnterTrade | 6 | trader IID, tradee IID |
| F7B0/0x0200 AddToTrade | AddTradeItem | 8 | item IID, side (1 for the initiating actor's offer in the capture) |
| F7B0/0x01FF CloseTrade | EndTrade | 7 | reason (1 for the captured cancellation) |

Each argument is VT_I4 and object IDs retain their 32-bit bit pattern. Stock
fires the callback before PluginBase ServerDispatch for the same packet, then
Echo ServerDispatch and Hooks MessageProcessed follow. The native host emits
the callback from its pre-dispatch observation of the decoded inbound event
addressed to the active character. The offer slot and registration stamp are
wire fields with no corresponding callback argument.
