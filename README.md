# omp-time

`omp-time` ist ein open.mp Component-Plugin, das in Pawn erweiterte Zeitfunktionen und NTP-Synchronisierung bereitstellt.

## Features

- Unix-Zeit mit optionaler NTP-Korrektur (`OTime_Now`)
- Datum/Zeit-Operationen (Parts extrahieren, Start/Ende des Tages, Leap Year, Month Days)
- ISO8601 parse/format + `strftime`-Formatierung
- Duration-String Parsing in Millisekunden (`OTime_ParseDurationMs`, z. B. `1d3h10m5s`)
- NTP-Sync gegen mehrere Quellen mit Fallback
- Abfrage von Sync-Metadaten (Offset, RTT, Stratum, letzte Quelle)
- Tag-sichere Pawn-API (`Timestamp`, `Seconds`, `Minutes`, ...), Operatoren und Format-Templates

## Build

Voraussetzungen:

- CMake >= 3.20
- C++20 Compiler
- open.mp SDK Headers
- `amx/amx.h` Include-Pfad (typisch aus open.mp Monorepo: `open.mp/lib/pawn/source`)

Beispiel (open.mp Monorepo Layout):

```bash
cmake -S . -B build \
  -DOPENMP_SDK_PATH=/home/chairman/Projects/FCNPC/open.mp/SDK \
  -DAMX_INCLUDE_PATH=/home/chairman/Projects/FCNPC/open.mp/lib/pawn/source
cmake --build build --config Release
```

Für 32-bit Server (z. B. viele klassische Linux-Deployments):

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

Dann die Binary in den Server-Ordner `components/` kopieren und in `config.json` laden.

## Pawn Include

- Include-Datei: `pawno_include/omp_time.inc`

## Kurzes Pawn-Beispiel

```pawn
#include <omp_time>

public OnGameModeInit()
{
    // Optional: eigene NTP-Quellen
    OTime_NTPSetDefaultSources();
    OTime_NTPAddSource("ptbtime1.ptb.de");

    if (OTime_NTPSync(1200))
    {
        new src[64], iso[32];
        OTime_NTPGetLastSource(src, sizeof src);

        new now = OTime_Now(true);
        OTime_FormatISO8601(now, iso, sizeof iso, true);

        printf("[time] synced via %s | now=%s | offset=%dms | rtt=%dms",
            src,
            iso,
            OTime_NTPGetLastOffsetMs(),
            OTime_NTPGetLastRoundTripMs());
    }
    else
    {
        printf("[time] ntp sync failed, status=%d", OTime_NTPGetLastStatus());
    }
    return 1;
}
```

## Hinweise

- `OTime_NTPSync` ist derzeit **blocking**. Am besten beim Start oder in unkritischen Momenten ausführen.
- Zeitfunktionen arbeiten mit Unix-Sekunden (`cell`/`int` in Pawn).
- Die Architektur muss zum Server passen (`ELFCLASS32` vs `ELFCLASS64`).

## Third-Party

Es wurden sinnvoll übernehmbare Konzepte aus `Southclaws/pawn-chrono` (MIT) adaptiert.
Details und Lizenztext: `THIRD_PARTY_NOTICES.md`.
