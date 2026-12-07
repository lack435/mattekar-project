# Game time and the calendar

How the 2015 client turns its clock into Dereth's date and time of day: the `GameTime` part of the region record
(`0x13000000` in `client_portal.dat`), the `GameTime` object the client keeps for it (global `0x8EE9C8`), and the
strings the map's date and time label shows ([ui-map.md](ui-map.md)). VAs are from the disassembly.
`ue/Plugins/AcBridge/Source/AcClientCore/Private/AcCore/AcDatRegionCalendar.cpp` implements this note.

## The clock

`GameTime::UseTime` (`0x5A7800`) runs on `Timer::cur_time` (`0x8379A8`) plus the object's `clock_offset` (`+0x78`) and
`time_zero_start_delta` (`+0x80`). Nothing but the constructor and `Destroy` writes those two, so they stay 0 and the
calendar's clock is `Timer::cur_time` itself. That timer is not the local clock alone: `ClientNet::HandleTimeSynch`
(`0x5448F0`) passes each packet header's server time to `Timer::set_time` (`0x40FB00`), which moves the timer's external
offset forward to the server's time when the server is ahead. So `cur_time` is the server-synchronized clock (about 3e8
seconds on a live server). The bridge publishes it as `AcLighting.game_time`; the native session publishes its own
synchronized clock there (`FPlatformTime::Seconds()` plus the transport's server clock offset).

### Decal clock

UtilityBelt's DerethTime HUD and `getgameticks[]` read the 2015 client's clock as an aligned, little-endian
64-bit float at `0x008379A8`. The value is server-synchronized seconds, before UtilityBelt applies its own
calendar adjustment. On htpc, the stock HUD counted down. Native Original View stayed at 35 minutes and
returned `27435600` from the expression on successive reads, the result of applying that adjustment to a
zero clock. See [UtilityBelt's DerethTime source](https://gitlab.com/utilitybelt/utilitybelt.gitlab.io/-/blob/master/UtilityBelt/Tools/DerethTime.cs).

The native transport publishes the same clock it supplies to `AcLighting.game_time` on each transport pass
after synchronization. A new native endpoint starts with zero and carries the current value in an aligned,
atomically updated field after the replay log in the [native Decal mapping](native-decal-actions.md). The
clock is independent of the ring commit cursor, record replay, rendering and the selected presentation.
The sidecar copies it to its own data slot before processing ring callbacks, including when the ring is idle.
The slot shares the client projection's data-only page, which the sidecar restores to read-only after
updating. The plugin continues to calculate the calendar and draw the HUD.

## The record

After the region's name, land definitions and heights ([native-region-lighting.md](native-region-lighting.md)), retail
`GameTime::UnPack` (`0x5A7FD0`) reads: the zero time of year (f64), the zero year (i32), the day length in seconds (f32),
days per year (i32), the year specifier (packed string), then three counted arrays: times of day (begin fraction f32,
night flag i32, name), weekdays (name) and seasons (begin day i32, name). Packed strings are a u16 length (0xFFFF then a
u32 for a long one) and the bytes, padded to four. The year length is the day length times the days per year, in
double. The 2015 Dereth record: zero time 3600, zero year 10, 7620-second days, 360 days a year, "P.Y."; sixteen times
of day each 1/16 of the day from "Darktide" to "Gloaming-and-Half"; twelve 30-day seasons from "Morningthaw" to
"Wintersebb".

## The date

`GameTime::CalcDayBegin` (`0x5A7510`), at clock t, in double precision (the x87 runs at 53 bits):

- absolute = t + zero time; year floor = floor(absolute / year length);
- year = trunc(year floor) + zero year;
- remainder = absolute - year floor * year length;
- day of year (zero-based) = trunc(floor(remainder / day length));
- season: start at season 0 and step on while the next season's begin day is at or below the day of year (at most to
  the last season);
- day begin = t - (remainder - day of year * day length).

Each trunc is the client's `_ftol2`: toward zero, keeping the low 32 bits of a 64-bit result. A clock before the
calendar's zero floors into the year before.

`GameTime::CalcTimeOfDay` (`0x5A75B0`): fraction = (t - day begin) / day length; the time of day steps on from period 0
while the next period's begin fraction is at or below it.

`UseTime` keeps these as state: it recomputes the day when the clock passes the next event and the day fraction reaches
1, and the time of day when the clock passes the next event (the next period's start). So the state equals the values
computed afresh at the current clock, but for rounding at the instant of a boundary.

## The strings

`GameTime::GetDateTimeString` (`0x5A78B0`, thiscall on the `GameTime`, two stack arguments: the date buffer then the time
buffer, `ret 8`) passes the year, season, weekday, day of year and time of day to the formatter (`0x5A7640`), which
ignores the weekday:

- time: the time of day's name; a space if it is 30 characters or longer (the caller's buffer is 30 bytes);
- date: `"%s %s, %s %s"` of the season's name, the day of the season (day of year - season begin + 1, printed `%d`), the
  year (`%d`) and the year specifier; a space if the four lengths plus 9 reach 60 (the caller's buffer is 60 bytes).

At t = 3e8 on Dereth's calendar: "Verdantine 11, 119 P.Y." and "Midsong".
