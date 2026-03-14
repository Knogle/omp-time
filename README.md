# omp-time

`omp-time` is an open.mp component that exposes practical time and date functionality to Pawn, including:

- Unix time access with optional NTP correction
- UTC and local time formatting
- ISO 8601 parsing and formatting
- calendar helpers such as leap year, day boundaries, and month length
- duration parsing such as `1d 3h 10m 5s`
- multi-source NTP sync with basic diagnostics
- tag-safe Pawn helpers inspired by `pawn-chrono`

This project exists to cover time operations that are awkward, repetitive, or not realistically maintainable in pure Pawn alone.

License: MIT. See `LICENSE`.

## Features

- `Timestamp:OTime_Now(bool:applyNtp = true)` for current Unix time
- `OTime_Format` and `OTime_FormatISO8601` for string formatting
- `OTime_ParseISO8601` for date-time parsing
- `OTime_ParseDurationMs` for human-readable duration strings
- `OTime_MakeUnixUTC` for safe UTC timestamp construction
- `OTime_StartOfDay` and `OTime_EndOfDay` for day boundaries
- NTP source management and sync status inspection
- Pawn-side constants, operators, and formatting helpers

## Build

Requirements:

- CMake 3.20 or newer
- a C++20 compiler
- open.mp SDK headers
- an `amx/amx.h` include path, typically from the open.mp monorepo under `lib/pawn/source`

Example:

```bash
cmake -S . -B build \
  -DOPENMP_SDK_PATH=/path/to/open.mp/SDK \
  -DAMX_INCLUDE_PATH=/path/to/open.mp/lib/pawn/source
cmake --build build --config Release
```

For 32-bit Linux servers:

```bash
cmake -S . -B build32 \
  -DOPENMP_SDK_PATH=/path/to/open.mp/SDK \
  -DAMX_INCLUDE_PATH=/path/to/open.mp/lib/pawn/source \
  -DFORCE_32_BIT=ON
cmake --build build32 --config Release
```

Output:

- Linux: `build/omp-time.so`
- Windows: `build/Release/omp-time.dll`

The component binary must match the server architecture. A 64-bit `.so` will not load in a 32-bit server and vice versa.

## Installation

1. Build the component.
2. Copy the component binary into your server `components/` directory.
3. Copy `pawno_include/omp_time.inc` into your Pawn include path.
4. Load the component from your server configuration.

Minimal `config.json` example:

```json
{
  "pawn": {
    "legacy_plugins": [],
    "main_scripts": ["gamemode_name"],
    "side_scripts": []
  }
}
```

Minimal component loading example:

```json
{
  "pawn": {
    "legacy_plugins": [],
    "main_scripts": ["my_gamemode"],
    "side_scripts": []
  }
}
```

## Pawn Include

Include:

```pawn
#include <omp_time>
```

The include provides:

- time-unit constants such as `MinuteInSeconds`
- format templates such as `OTIME_FMT_ISO8601_FULL_UTC`
- enums for `E_OTIME_PART` and `E_OTIME_NTP_STATUS`
- tag-safe operators for `Timestamp`, `Seconds`, `Minutes`, `Hours`, and `Days`
- `DurationFormat` for friendly duration strings

## Native Reference

### Current Time

```pawn
native Timestamp:OTime_Now(bool:applyNtp = true);
```

Returns the current Unix timestamp in seconds. If `applyNtp` is `true`, the most recent successful NTP offset is applied.

Example:

```pawn
new Timestamp:now = OTime_Now();
printf("now=%d", _:now);
```

### Arithmetic

```pawn
native Seconds:OTime_DiffSeconds(Timestamp:a, Timestamp:b);
native Timestamp:OTime_AddSeconds(Timestamp:unixTimestamp, Seconds:seconds);
```

Examples:

```pawn
new Timestamp:start = OTime_Now(false);
new Timestamp:finish = OTime_AddSeconds(start, Seconds:90);
new Seconds:delta = OTime_DiffSeconds(start, finish);

printf("finish=%d delta=%d", _:finish, _:delta);
```

You can also use the Pawn operators from the include:

```pawn
new Timestamp:t = OTime_Now(false);
t += Minutes:5;
t -= Days:1;
```

### Calendar Parts

```pawn
native OTime_GetPart(Timestamp:unixTimestamp, E_OTIME_PART:part, bool:utc = true);
native bool:OTime_IsLeapYear(year);
native OTime_DaysInMonth(year, month);
native Timestamp:OTime_StartOfDay(Timestamp:unixTimestamp, bool:utc = true);
native Timestamp:OTime_EndOfDay(Timestamp:unixTimestamp, bool:utc = true);
```

`OTime_GetPart` supports:

- `OTIME_PART_YEAR`
- `OTIME_PART_MONTH`
- `OTIME_PART_DAY`
- `OTIME_PART_HOUR`
- `OTIME_PART_MINUTE`
- `OTIME_PART_SECOND`
- `OTIME_PART_WEEKDAY`
- `OTIME_PART_YEAR_DAY`
- `OTIME_PART_WEEK_OF_YEAR`

Example:

```pawn
new Timestamp:now = OTime_Now(false);
printf("year=%d month=%d day=%d",
    OTime_GetPart(now, OTIME_PART_YEAR),
    OTime_GetPart(now, OTIME_PART_MONTH),
    OTime_GetPart(now, OTIME_PART_DAY));
```

### UTC Timestamp Construction

```pawn
native Timestamp:OTime_MakeUnixUTC(year, month, day, hour = 0, minute = 0, second = 0);
```

Returns `-1` on invalid input.

Example:

```pawn
new Timestamp:ts = OTime_MakeUnixUTC(2026, 3, 14, 16, 0, 0);
if (_:ts == -1)
{
    print("invalid date");
}
```

### String Formatting

```pawn
native OTime_Format(Timestamp:unixTimestamp, const format[], output[], len = 64, bool:utc = true);
native OTime_FormatISO8601(Timestamp:unixTimestamp, output[], len = 32, bool:utc = true);
```

`OTime_Format` uses `strftime`-style format strings.

Built-in format templates:

- `OTIME_FMT_HUMAN_DATE`
- `OTIME_FMT_ISO8601_TIME`
- `OTIME_FMT_ISO8601_DATE`
- `OTIME_FMT_ISO8601_FULL_UTC`
- `OTIME_FMT_ISO8601_FULL_LOCAL`

Compatibility aliases are also provided:

- `HUMAN_DATE`
- `ISO6801_TIME`
- `ISO6801_DATE`
- `ISO6801_FULL_UTC`
- `ISO6801_FULL_LOCAL`

Examples:

```pawn
new Timestamp:now = OTime_Now(false);
new buf[64];

OTime_Format(now, "%Y-%m-%d %H:%M:%S", buf, sizeof buf, true);
printf("custom=%s", buf);

OTime_Format(now, OTIME_FMT_HUMAN_DATE, buf, sizeof buf, false);
printf("human=%s", buf);

OTime_FormatISO8601(now, buf, sizeof buf, true);
printf("iso=%s", buf);
```

### ISO 8601 Parsing

```pawn
native bool:OTime_ParseISO8601(const iso8601[], &Timestamp:unixTimestamp);
```

Supported examples:

- `2026-03-14T16:00:00Z`
- `2026-03-14 16:00:00+01:00`
- `2026-03-14T16:00:00-0500`

Example:

```pawn
new Timestamp:ts;
if (OTime_ParseISO8601("2026-03-14T16:00:00Z", ts))
{
    printf("parsed=%d", _:ts);
}
```

### Duration Parsing

```pawn
native bool:OTime_ParseDurationMs(const input[], &Milliseconds:output);
```

Supported units:

- `ms`
- `s`
- `m`
- `h`
- `d`
- `w`

Examples:

```pawn
new Milliseconds:ms;

if (OTime_ParseDurationMs("5m", ms))
{
    printf("5m=%d", _:ms);
}

if (OTime_ParseDurationMs("1d 3h 10m 5s 5ms", ms))
{
    printf("duration=%d", _:ms); // 97805005
}
```

### NTP Source Management

```pawn
native bool:OTime_NTPClearSources();
native bool:OTime_NTPSetDefaultSources();
native bool:OTime_NTPAddSource(const host[]);
native bool:OTime_NTPRemoveSource(const host[]);
native OTime_NTPGetSourceCount();
native bool:OTime_NTPGetSource(index, output[], len = 64);
```

Example:

```pawn
new host[64];

OTime_NTPClearSources();
OTime_NTPAddSource("0.pool.ntp.org");
OTime_NTPAddSource("1.pool.ntp.org");
OTime_NTPAddSource("2.pool.ntp.org");

for (new i = 0; i < OTime_NTPGetSourceCount(); i++)
{
    if (OTime_NTPGetSource(i, host, sizeof host))
    {
        printf("source[%d]=%s", i, host);
    }
}
```

### NTP Sync and Status

```pawn
native bool:OTime_NTPSync(timeoutMs = 1500);
native bool:OTime_NTPHasSync();
native E_OTIME_NTP_STATUS:OTime_NTPGetLastStatus();
native OTime_NTPGetLastOffsetMs();
native OTime_NTPGetLastRoundTripMs();
native OTime_NTPGetLastStratum();
native Timestamp:OTime_NTPGetLastSyncUnix();
native bool:OTime_NTPGetLastSource(output[], len = 64);
```

Status values:

- `OTIME_NTP_OK`
- `OTIME_NTP_NO_SOURCES`
- `OTIME_NTP_RESOLVE_FAILED`
- `OTIME_NTP_SOCKET_ERROR`
- `OTIME_NTP_TIMEOUT`
- `OTIME_NTP_INVALID_RESPONSE`

Example:

```pawn
new src[64], iso[32];

OTime_NTPClearSources();
OTime_NTPAddSource("0.pool.ntp.org");
OTime_NTPAddSource("1.pool.ntp.org");
OTime_NTPAddSource("2.pool.ntp.org");

if (OTime_NTPSync(1200))
{
    OTime_NTPGetLastSource(src, sizeof src);
    OTime_FormatISO8601(OTime_NTPGetLastSyncUnix(), iso, sizeof iso, true);

    printf("ntp ok source=%s offset=%dms rtt=%dms stratum=%d at=%s",
        src,
        OTime_NTPGetLastOffsetMs(),
        OTime_NTPGetLastRoundTripMs(),
        OTime_NTPGetLastStratum(),
        iso);
}
else
{
    printf("ntp failed status=%d", _:OTime_NTPGetLastStatus());
}
```

## Example Gamemode Snippets

### Example 1: Basic Startup Logging

```pawn
#include <omp_time>

public OnGameModeInit()
{
    new Timestamp:now = OTime_Now(false);
    new iso[32];

    OTime_FormatISO8601(now, iso, sizeof iso, true);
    printf("[time] startup=%s", iso);
    return 1;
}
```

### Example 1b: Concrete Gamemode Startup With NTP Sync

This is a practical `OnGameModeInit` flow for a real gamemode. It configures three well-known NTP pool servers, performs a sync during startup, logs diagnostics, and keeps using the corrected clock afterwards.

```pawn
#include <open.mp>
#include <omp_time>

main() {}

public OnGameModeInit()
{
    new Timestamp:now;
    new bootIso[32];
    new ntpSource[64];

    OTime_NTPClearSources();
    OTime_NTPAddSource("0.pool.ntp.org");
    OTime_NTPAddSource("1.pool.ntp.org");
    OTime_NTPAddSource("2.pool.ntp.org");

    if (OTime_NTPSync(1500))
    {
        OTime_NTPGetLastSource(ntpSource, sizeof ntpSource);

        now = OTime_Now(true);
        OTime_FormatISO8601(now, bootIso, sizeof bootIso, true);

        printf("[time] synced via %s | now=%s | offset=%dms | rtt=%dms | stratum=%d",
            ntpSource,
            bootIso,
            OTime_NTPGetLastOffsetMs(),
            OTime_NTPGetLastRoundTripMs(),
            OTime_NTPGetLastStratum());
    }
    else
    {
        now = OTime_Now(false);
        OTime_FormatISO8601(now, bootIso, sizeof bootIso, true);

        printf("[time] ntp sync failed | status=%d | fallback_now=%s",
            _:OTime_NTPGetLastStatus(),
            bootIso);
    }

    SetGameModeText("Example GM");
    AddPlayerClass(0, 1958.3783, 1343.1572, 15.3746, 270.0, 0, 0, 0, 0, 0, 0);
    return 1;
}
```

### Example 2: Daily Reset Window

```pawn
#include <omp_time>

stock bool:IsSameUtcDay(Timestamp:a, Timestamp:b)
{
    return _:OTime_StartOfDay(a, true) == _:OTime_StartOfDay(b, true);
}

public OnGameModeInit()
{
    new Timestamp:now = OTime_Now(false);
    new Timestamp:start = OTime_StartOfDay(now, true);
    new Timestamp:end = OTime_EndOfDay(now, true);

    printf("today start=%d end=%d", _:start, _:end);
    return 1;
}
```

### Example 3: Friendly Cooldown Display

```pawn
#include <omp_time>

stock ShowCooldownLeft(playerid, Timestamp:readyAt)
{
    new Seconds:left = readyAt - OTime_Now(false);
    new text[64];

    if (_:left < 0)
    {
        left = Seconds:0;
    }

    DurationFormat(left, text, sizeof text);
    SendClientMessage(playerid, -1, text);
}
```

### Example 4: Parse Admin Input

```pawn
#include <omp_time>

stock bool:TryParseBanExpiry(const input[], &Timestamp:expiry)
{
    new Milliseconds:durationMs;
    if (!OTime_ParseDurationMs(input, durationMs))
    {
        return false;
    }

    expiry = OTime_AddSeconds(OTime_Now(true), Seconds:(_:durationMs / 1000));
    return true;
}
```

## Notes

- `OTime_NTPSync` is currently blocking. Call it during startup or in a non-critical flow.
- Core timestamps are Unix seconds stored in Pawn cells.
- Duration parsing returns milliseconds.
- `MonthInSeconds`, `YearInSeconds`, and similar larger-unit constants are practical approximations, not calendar-accurate scheduling primitives.
- The component has been runtime-tested against an open.mp template server with a minimal test gamemode.

## Third-Party

This project adapts useful ideas from `Southclaws/pawn-chrono` under the MIT license.

See `THIRD_PARTY_NOTICES.md` for attribution and license text.

## License

This project is licensed under the MIT License. See `LICENSE`.
