#if defined _INC_OMP_TIME
	#endinput
#endif
#define _INC_OMP_TIME

// -----------------------------------------------------------------------------
// Unit Conversions (tag-aware usage)
// -----------------------------------------------------------------------------

#define TIME_UNITS {Milliseconds, Seconds, Minutes, Hours, Days, Weeks, Months, Years}

const Milliseconds:SecondInMilliseconds = Milliseconds:1000;
const Milliseconds:MinuteInMilliseconds = Milliseconds:60000;
const Milliseconds:HourInMilliseconds = Milliseconds:3600000;
const Milliseconds:DayInMilliseconds = Milliseconds:86400000;
const Milliseconds:WeekInMilliseconds = Milliseconds:604800000;

const Seconds:MinuteInSeconds = Seconds:60;
const Seconds:HourInSeconds = Seconds:3600;
const Seconds:DayInSeconds = Seconds:86400;
const Seconds:WeekInSeconds = Seconds:604800;
const Seconds:MonthInSeconds = Seconds:2629746;
const Seconds:YearInSeconds = Seconds:31556952;

const Minutes:HourInMinutes = Minutes:60;
const Minutes:DayInMinutes = Minutes:1440;
const Minutes:WeekInMinutes = Minutes:10080;
const Minutes:MonthInMinutes = Minutes:43829;
const Minutes:YearInMinutes = Minutes:525949;

const Hours:DayInHours = Hours:24;
const Hours:WeekInHours = Hours:168;
const Hours:MonthInHours = Hours:730;
const Hours:YearInHours = Hours:8765;

const Days:WeekInDays = Days:7;
const Days:MonthInDays = Days:30;
const Days:YearInDays = Days:365;

const Weeks:YearInWeeks = Weeks:52;

// -----------------------------------------------------------------------------
// Time Format Templates
// -----------------------------------------------------------------------------

#define OTIME_FMT_HUMAN_DATE        "%d/%m/%y"           // 31/05/18
#define OTIME_FMT_ISO8601_TIME      "%H:%M:%S"           // 09:55:22
#define OTIME_FMT_ISO8601_DATE      "%Y-%m-%d"           // 2018-05-31
#define OTIME_FMT_ISO8601_FULL_UTC  "%Y-%m-%dT%H:%M:%SZ" // 2018-05-31T09:55:22Z
#define OTIME_FMT_ISO8601_FULL_LOCAL "%Y-%m-%dT%H:%M:%S" // 2018-05-31T09:55:22

// Compatibility aliases used by pawn-chrono users.
#define HUMAN_DATE OTIME_FMT_HUMAN_DATE
#define ISO6801_TIME OTIME_FMT_ISO8601_TIME
#define ISO6801_DATE OTIME_FMT_ISO8601_DATE
#define ISO6801_FULL_UTC OTIME_FMT_ISO8601_FULL_UTC
#define ISO6801_FULL_LOCAL OTIME_FMT_ISO8601_FULL_LOCAL

enum E_OTIME_PART
{
	OTIME_PART_YEAR = 0,
	OTIME_PART_MONTH,
	OTIME_PART_DAY,
	OTIME_PART_HOUR,
	OTIME_PART_MINUTE,
	OTIME_PART_SECOND,
	OTIME_PART_WEEKDAY,
	OTIME_PART_YEAR_DAY,
	OTIME_PART_WEEK_OF_YEAR
};

enum E_OTIME_NTP_STATUS
{
	OTIME_NTP_OK = 0,
	OTIME_NTP_NO_SOURCES,
	OTIME_NTP_RESOLVE_FAILED,
	OTIME_NTP_SOCKET_ERROR,
	OTIME_NTP_TIMEOUT,
	OTIME_NTP_INVALID_RESPONSE
};

// -----------------------------------------------------------------------------
// Core Time Natives
// -----------------------------------------------------------------------------

// Current Unix time in seconds.
// applyNtp = true applies the last known NTP correction offset.
native Timestamp:OTime_Now(bool:applyNtp = true);

// b - a in seconds.
native Seconds:OTime_DiffSeconds(Timestamp:a, Timestamp:b);

// Adds signed seconds to unixTimestamp.
native Timestamp:OTime_AddSeconds(Timestamp:unixTimestamp, Seconds:seconds);

// Extract date/time part from Unix timestamp.
// utc = true -> UTC, false -> local server timezone.
native OTime_GetPart(Timestamp:unixTimestamp, E_OTIME_PART:part, bool:utc = true);

native bool:OTime_IsLeapYear(year);
native OTime_DaysInMonth(year, month);

native Timestamp:OTime_StartOfDay(Timestamp:unixTimestamp, bool:utc = true);
native Timestamp:OTime_EndOfDay(Timestamp:unixTimestamp, bool:utc = true);

// Build Unix timestamp from UTC date/time parts.
// Returns -1 on invalid date/time.
native Timestamp:OTime_MakeUnixUTC(year, month, day, hour = 0, minute = 0, second = 0);

// Parses ISO8601, e.g. "2026-03-14T20:12:00Z" or "2026-03-14 20:12:00+01:00".
// Returns true on success and writes unixTimestamp.
native bool:OTime_ParseISO8601(const iso8601[], &Timestamp:unixTimestamp);

// Parse duration expressions like: "5ms", "5s", "10m", "3h", "1d", "2w", "8m5s", "1d 3h 10m 5s".
// Returns true on success and writes total milliseconds.
native bool:OTime_ParseDurationMs(const input[], &Milliseconds:output);

// strftime formatter (UTC or local).
// Returns written characters (without terminating NUL).
native OTime_Format(Timestamp:unixTimestamp, const format[], output[], len = 64, bool:utc = true);

// ISO8601 formatter.
// utc=true => 2026-03-14T20:12:00Z
// utc=false => 2026-03-14T21:12:00+01:00
native OTime_FormatISO8601(Timestamp:unixTimestamp, output[], len = 32, bool:utc = true);

// -----------------------------------------------------------------------------
// NTP
// -----------------------------------------------------------------------------

native bool:OTime_NTPClearSources();
native bool:OTime_NTPSetDefaultSources();
native bool:OTime_NTPAddSource(const host[]);
native bool:OTime_NTPRemoveSource(const host[]);
native OTime_NTPGetSourceCount();
native bool:OTime_NTPGetSource(index, output[], len = 64);

// Blocking sync call. Returns true on successful sync.
// timeoutMs is per source/address attempt.
native bool:OTime_NTPSync(timeoutMs = 1500);

native bool:OTime_NTPHasSync();
native E_OTIME_NTP_STATUS:OTime_NTPGetLastStatus();
native OTime_NTPGetLastOffsetMs();
native OTime_NTPGetLastRoundTripMs();
native OTime_NTPGetLastStratum();
native Timestamp:OTime_NTPGetLastSyncUnix();
native bool:OTime_NTPGetLastSource(output[], len = 64);

// -----------------------------------------------------------------------------
// Tag-Safe Operators and Helpers (inspired by pawn-chrono)
// -----------------------------------------------------------------------------

stock Seconds:operator-(Timestamp:future, Timestamp:past)
{
	return Seconds:(_:future - _:past);
}

stock Timestamp:operator+(Timestamp:t, Seconds:d)
{
	return Timestamp:(_:t + _:d);
}
stock Timestamp:operator-(Timestamp:t, Seconds:d)
{
	return Timestamp:(_:t - _:d);
}

stock Timestamp:operator+(Timestamp:t, Minutes:d)
{
	return Timestamp:(_:t + (_:MinuteInSeconds * _:d));
}
stock Timestamp:operator-(Timestamp:t, Minutes:d)
{
	return Timestamp:(_:t - (_:MinuteInSeconds * _:d));
}

stock Timestamp:operator+(Timestamp:t, Hours:d)
{
	return Timestamp:(_:t + (_:HourInSeconds * _:d));
}
stock Timestamp:operator-(Timestamp:t, Hours:d)
{
	return Timestamp:(_:t - (_:HourInSeconds * _:d));
}

stock Timestamp:operator+(Timestamp:t, Days:d)
{
	return Timestamp:(_:t + (_:DayInSeconds * _:d));
}
stock Timestamp:operator-(Timestamp:t, Days:d)
{
	return Timestamp:(_:t - (_:DayInSeconds * _:d));
}

stock DurationFormat(Seconds:duration, output[], len = sizeof output)
{
	output[0] = EOS;

	new bool:isNegative = (_:duration < 0);
	if (isNegative)
	{
		duration = Seconds:(-_:duration);
	}

	new Seconds:years = Seconds:0;
	new Seconds:days = Seconds:0;
	new Seconds:hours = Seconds:0;
	new Seconds:minutes = Seconds:0;
	new Seconds:seconds = duration;
	new bool:written = false;

	if (seconds >= YearInSeconds)
	{
		years = Seconds:(_:seconds / _:YearInSeconds);
		seconds = Seconds:(_:seconds - (_:years * _:YearInSeconds));
	}
	if (seconds >= DayInSeconds)
	{
		days = Seconds:(_:seconds / _:DayInSeconds);
		seconds = Seconds:(_:seconds - (_:days * _:DayInSeconds));
	}
	if (seconds >= HourInSeconds)
	{
		hours = Seconds:(_:seconds / _:HourInSeconds);
		seconds = Seconds:(_:seconds - (_:hours * _:HourInSeconds));
	}
	if (seconds >= MinuteInSeconds)
	{
		minutes = Seconds:(_:seconds / _:MinuteInSeconds);
		seconds = Seconds:(_:seconds - (_:minutes * _:MinuteInSeconds));
	}

	if (isNegative)
	{
		format(output, len, "-");
	}

	if (years > Seconds:0)
	{
		format(output, len, "%s%d year%s", output, _:years, (_:years == 1) ? "" : "s");
		written = true;
	}
	if (days > Seconds:0)
	{
		format(output, len, "%s%s%d day%s", output, written ? ", " : "", _:days, (_:days == 1) ? "" : "s");
		written = true;
	}
	if (hours > Seconds:0)
	{
		format(output, len, "%s%s%d hour%s", output, written ? ", " : "", _:hours, (_:hours == 1) ? "" : "s");
		written = true;
	}
	if (minutes > Seconds:0)
	{
		format(output, len, "%s%s%d minute%s", output, written ? ", " : "", _:minutes, (_:minutes == 1) ? "" : "s");
		written = true;
	}
	if (seconds > Seconds:0 || !written)
	{
		format(output, len, "%s%s%d second%s", output, written ? ", " : "", _:seconds, (_:seconds == 1) ? "" : "s");
	}

	return 1;
}
