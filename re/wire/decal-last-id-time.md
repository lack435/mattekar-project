# Decal LastIdTime

The installed x86 Decal Automation interface exposes `IWorldObject.LastIdTime`
as an HRESULT getter with a signed 32-bit `long` result.

The paired public SDK observer captured eight objects after successful
appraisals. Each stock getter returned `S_OK` and the whole Unix second of
its most recent pre-snapshot `IdentReceived` callback. The observer's
monotonic timestamps were anchored using the UTC write time of its shutdown
record. The never-appraised player returned `S_OK`, zero, and `HasIdData`
false. Native returned `E_NOTIMPL` for all nine objects.

Private capture: AC/Reports/6814/20261204-paired-v3. Derived UTC alignment:
AC/Reports/6817/20261204-stock-epoch-alignment.

## Appraisal transition

A controlled stock take armed the observer for a fresh generated chest. Its
initial value was zero. On the first successful appraisal, `LastIdTime` was
1796377846 inside `IdentReceived` and inside `MessageProcessed`, matching the
observer's UTC Unix second. A duplicate reply in the same second had the same
value. A second request a few seconds later replaced the value with 1796377852
before both callbacks.

Record the local UTC Unix second when a successful appraisal is applied to its
known object instance. Store it with the appraisal data before `IdentReceived`.
A new instance starts at zero. Native replay records lack the original UTC
receipt time, so the reconstructed appraisal uses the time it is applied.

Private controlled capture: AC/Reports/6817/20261204-stock-callbacks.
