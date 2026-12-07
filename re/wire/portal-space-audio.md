# Portal-space audio

The stock sound-event witness recorded Wave DID `0x0A000316` while the
client was in portal space. The dispatch uses object 0, flags 0, priority
1.0, volume 0.3, pan 0, and client gain -1000 in hundredths of a dB.
Stock redispatches the wave while the tunnel holds. The existing UE
retail-backed fill starts after the stock client leaves portal space when
the destination is still loading. It stops at collapse so a final voice
cannot play through the reveal.

Native has neither stock dispatches nor stock client-mode publication.
Its audio domain supplies the same wave and mix across the teleport
gate's opaque tunnel hold, from the first eligible tick until collapse
or reveal. The same cadence and stop rules apply in both presentation
views. Native uses the wave's duration between emissions and retries
when the wave is still resolving. A hidden fast transition, world exit,
or lost audio ownership ends the loop. Resetting owned voices clears the
cadence so another eligible hold can begin immediately.

The loop is local presentation. It does not produce another session sound
event or satisfy a session sound-delivery ticket.
