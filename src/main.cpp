#include <sdk.hpp>
#include <Server/Components/Pawn/pawn.hpp>
#include <Server/Components/Pawn/Impl/pawn_impl.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdlib>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <limits>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

#ifdef _WIN32
#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netdb.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#endif

namespace otime
{

enum class TimePart : int
{
	Year = 0,
	Month = 1,
	Day = 2,
	Hour = 3,
	Minute = 4,
	Second = 5,
	Weekday = 6,
	YearDay = 7,
	WeekOfYear = 8,
};

enum class NtpStatus : int
{
	Ok = 0,
	NoSources = 1,
	ResolveFailed = 2,
	SocketError = 3,
	Timeout = 4,
	InvalidResponse = 5,
};

struct NtpResult
{
	NtpStatus status = NtpStatus::ResolveFailed;
	double offsetSec = 0.0;
	double roundTripSec = 0.0;
	int stratum = 0;
	int syncUnix = 0;
	std::string source;
};

struct State
{
	ICore* core = nullptr;
	IPawnComponent* pawn = nullptr;
	bool eventsRegistered = false;

	std::mutex lock;
	std::vector<std::string> ntpSources;
	bool ntpHasSync = false;
	double ntpOffsetSec = 0.0;
	NtpResult lastSync;

#ifdef _WIN32
	bool wsStarted = false;
#endif

	void log(const char* fmt, ...) const
	{
		if (!core)
		{
			return;
		}
		va_list args;
		va_start(args, fmt);
		core->vprintLn(fmt, args);
		va_end(args);
	}

	void setDefaultSourcesLocked()
	{
		ntpSources.clear();
		ntpSources.emplace_back("time.cloudflare.com");
		ntpSources.emplace_back("time.google.com");
		ntpSources.emplace_back("pool.ntp.org");
		ntpSources.emplace_back("time.windows.com");
	}
};

static State g;

#ifdef _WIN32
using SocketHandle = SOCKET;
constexpr SocketHandle kInvalidSocket = INVALID_SOCKET;
#else
using SocketHandle = int;
constexpr SocketHandle kInvalidSocket = -1;
#endif

constexpr int kNtpPort = 123;
constexpr double kNtpUnixDelta = 2208988800.0;

static int clampToInt(int64_t value)
{
	if (value > static_cast<int64_t>(std::numeric_limits<int>::max()))
	{
		return std::numeric_limits<int>::max();
	}
	if (value < static_cast<int64_t>(std::numeric_limits<int>::min()))
	{
		return std::numeric_limits<int>::min();
	}
	return static_cast<int>(value);
}

static int unixFromDouble(double seconds)
{
	if (!std::isfinite(seconds))
	{
		return 0;
	}
	const double floored = std::floor(seconds);
	if (floored > static_cast<double>(std::numeric_limits<int>::max()))
	{
		return std::numeric_limits<int>::max();
	}
	if (floored < static_cast<double>(std::numeric_limits<int>::min()))
	{
		return std::numeric_limits<int>::min();
	}
	return static_cast<int>(floored);
}

static double unixNowDouble()
{
	const auto now = std::chrono::system_clock::now();
	return std::chrono::duration<double>(now.time_since_epoch()).count();
}

static int unixNow(bool applyNtp)
{
	double now = unixNowDouble();
	if (applyNtp)
	{
		std::scoped_lock guard(g.lock);
		if (g.ntpHasSync)
		{
			now += g.ntpOffsetSec;
		}
	}
	return unixFromDouble(now);
}

static std::string trimAscii(std::string_view input)
{
	size_t start = 0;
	while (start < input.size() && std::isspace(static_cast<unsigned char>(input[start])) != 0)
	{
		++start;
	}

	size_t end = input.size();
	while (end > start && std::isspace(static_cast<unsigned char>(input[end - 1])) != 0)
	{
		--end;
	}

	return std::string(input.substr(start, end - start));
}

static bool readAmxString(AMX* amx, cell param, std::string& out)
{
	cell* addr = nullptr;
	if (amx_GetAddr(amx, param, &addr) != AMX_ERR_NONE || addr == nullptr)
	{
		return false;
	}

	int len = 0;
	if (amx_StrLen(addr, &len) != AMX_ERR_NONE || len < 0)
	{
		return false;
	}

	std::vector<char> buffer(static_cast<size_t>(len) + 1u, '\0');
	if (amx_GetString(buffer.data(), addr, 0, buffer.size()) != AMX_ERR_NONE)
	{
		return false;
	}

	out.assign(buffer.data(), static_cast<size_t>(len));
	return true;
}

static bool writeAmxString(AMX* amx, cell outputParam, cell lenParam, std::string_view value)
{
	const int maxLen = static_cast<int>(lenParam);
	if (maxLen <= 0)
	{
		return false;
	}

	cell* addr = nullptr;
	if (amx_GetAddr(amx, outputParam, &addr) != AMX_ERR_NONE || addr == nullptr)
	{
		return false;
	}

	const int srcLen = static_cast<int>(std::min<size_t>(
		value.size(),
		static_cast<size_t>(std::numeric_limits<int>::max())));

	return amx_SetStringLen(addr, value.data(), srcLen, 0, 0, static_cast<size_t>(maxLen)) == AMX_ERR_NONE;
}

static bool writeAmxCellRef(AMX* amx, cell refParam, cell value)
{
	cell* addr = nullptr;
	if (amx_GetAddr(amx, refParam, &addr) != AMX_ERR_NONE || addr == nullptr)
	{
		return false;
	}
	*addr = value;
	return true;
}

static bool isLeapYear(int year)
{
	if (year % 400 == 0)
	{
		return true;
	}
	if (year % 100 == 0)
	{
		return false;
	}
	return (year % 4) == 0;
}

static int daysInMonth(int year, int month)
{
	if (month < 1 || month > 12)
	{
		return 0;
	}
	static constexpr int kDays[12] = {
		31, 28, 31, 30, 31, 30,
		31, 31, 30, 31, 30, 31,
	};
	if (month == 2 && isLeapYear(year))
	{
		return 29;
	}
	return kDays[month - 1];
}

static int64_t daysFromCivil(int year, unsigned month, unsigned day)
{
	year -= (month <= 2) ? 1 : 0;
	const int era = (year >= 0 ? year : year - 399) / 400;
	const unsigned yoe = static_cast<unsigned>(year - era * 400);
	const int adjustedMonth = static_cast<int>(month) + (month > 2 ? -3 : 9);
	const unsigned doy = static_cast<unsigned>((153 * adjustedMonth + 2) / 5) + day - 1;
	const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
	return static_cast<int64_t>(era) * 146097 + static_cast<int64_t>(doe) - 719468;
}

static bool makeUnixUtc(int year, int month, int day, int hour, int minute, int second, int64_t& outUnix)
{
	if (month < 1 || month > 12)
	{
		return false;
	}
	const int maxDay = daysInMonth(year, month);
	if (maxDay == 0 || day < 1 || day > maxDay)
	{
		return false;
	}
	if (hour < 0 || hour > 23 || minute < 0 || minute > 59 || second < 0 || second > 59)
	{
		return false;
	}

	const int64_t days = daysFromCivil(year, static_cast<unsigned>(month), static_cast<unsigned>(day));
	const int64_t seconds = static_cast<int64_t>(hour) * 3600 + static_cast<int64_t>(minute) * 60 + second;
	outUnix = days * 86400 + seconds;
	return true;
}

static bool toTm(int64_t unixTs, bool utc, std::tm& out)
{
	if (unixTs < static_cast<int64_t>(std::numeric_limits<std::time_t>::min()) ||
		unixTs > static_cast<int64_t>(std::numeric_limits<std::time_t>::max()))
	{
		return false;
	}

	const std::time_t t = static_cast<std::time_t>(unixTs);

#ifdef _WIN32
	if (utc)
	{
		return gmtime_s(&out, &t) == 0;
	}
	return localtime_s(&out, &t) == 0;
#else
	if (utc)
	{
		return gmtime_r(&t, &out) != nullptr;
	}
	return localtime_r(&t, &out) != nullptr;
#endif
}

static bool parseIso8601(std::string_view input, int& outUnix)
{
	const std::string s = trimAscii(input);
	if (s.empty())
	{
		return false;
	}

	int year = 0, month = 0, day = 0;
	int hour = 0, minute = 0, second = 0;
	int consumed = 0;

	if (std::sscanf(s.c_str(), "%d-%d-%dT%d:%d:%d%n", &year, &month, &day, &hour, &minute, &second, &consumed) != 6)
	{
		consumed = 0;
		if (std::sscanf(s.c_str(), "%d-%d-%d %d:%d:%d%n", &year, &month, &day, &hour, &minute, &second, &consumed) != 6)
		{
			return false;
		}
	}

	const std::string tail = trimAscii(std::string_view(s).substr(static_cast<size_t>(consumed)));

	int tzOffsetSeconds = 0;
	if (!tail.empty() && tail != "Z" && tail != "z")
	{
		if (tail.size() != 6 && tail.size() != 5)
		{
			return false;
		}

		const char sign = tail[0];
		if (sign != '+' && sign != '-')
		{
			return false;
		}

		auto isDigit = [](char c) -> bool { return c >= '0' && c <= '9'; };
		int tzHour = 0;
		int tzMinute = 0;

		if (tail.size() == 6)
		{
			if (tail[3] != ':' || !isDigit(tail[1]) || !isDigit(tail[2]) || !isDigit(tail[4]) || !isDigit(tail[5]))
			{
				return false;
			}
			tzHour = (tail[1] - '0') * 10 + (tail[2] - '0');
			tzMinute = (tail[4] - '0') * 10 + (tail[5] - '0');
		}
		else
		{
			if (!isDigit(tail[1]) || !isDigit(tail[2]) || !isDigit(tail[3]) || !isDigit(tail[4]))
			{
				return false;
			}
			tzHour = (tail[1] - '0') * 10 + (tail[2] - '0');
			tzMinute = (tail[3] - '0') * 10 + (tail[4] - '0');
		}

		if (tzHour > 23 || tzMinute > 59)
		{
			return false;
		}

		tzOffsetSeconds = tzHour * 3600 + tzMinute * 60;
		if (sign == '-')
		{
			tzOffsetSeconds = -tzOffsetSeconds;
		}
	}

	int64_t baseUtc = 0;
	if (!makeUnixUtc(year, month, day, hour, minute, second, baseUtc))
	{
		return false;
	}

	const int64_t adjustedUtc = baseUtc - static_cast<int64_t>(tzOffsetSeconds);
	if (adjustedUtc < static_cast<int64_t>(std::numeric_limits<int>::min()) ||
		adjustedUtc > static_cast<int64_t>(std::numeric_limits<int>::max()))
	{
		return false;
	}

	outUnix = static_cast<int>(adjustedUtc);
	return true;
}

static bool durationUnitMultiplier(std::string_view unit, int64_t& outMultiplier)
{
	// A pragmatic subset of pawn-chrono style units.
	if (unit == "ms")
	{
		outMultiplier = 1;
		return true;
	}
	if (unit == "s")
	{
		outMultiplier = 1000;
		return true;
	}
	if (unit == "m")
	{
		outMultiplier = 60 * 1000;
		return true;
	}
	if (unit == "h")
	{
		outMultiplier = 60 * 60 * 1000;
		return true;
	}
	if (unit == "d")
	{
		outMultiplier = 24 * 60 * 60 * 1000;
		return true;
	}
	if (unit == "w")
	{
		outMultiplier = 7LL * 24 * 60 * 60 * 1000;
		return true;
	}
	return false;
}

static bool parseDurationMs(std::string_view input, int64_t& outMilliseconds)
{
	// Derived from pawn-chrono's DurationParse semantics (MIT), adapted for omp-time.
	const std::string trimmed = trimAscii(input);
	if (trimmed.empty())
	{
		return false;
	}

	size_t i = 0;
	int sign = 1;

	if (trimmed[i] == '+' || trimmed[i] == '-')
	{
		sign = (trimmed[i] == '-') ? -1 : 1;
		++i;
	}

	bool sawToken = false;
	int64_t totalMs = 0;

	while (i < trimmed.size())
	{
		while (i < trimmed.size() && std::isspace(static_cast<unsigned char>(trimmed[i])) != 0)
		{
			++i;
		}
		if (i >= trimmed.size())
		{
			break;
		}

		// Parse integer amount.
		if (!std::isdigit(static_cast<unsigned char>(trimmed[i])))
		{
			return false;
		}
		int64_t amount = 0;
		while (i < trimmed.size() && std::isdigit(static_cast<unsigned char>(trimmed[i])) != 0)
		{
			const int digit = trimmed[i] - '0';
			if (amount > (std::numeric_limits<int64_t>::max() - digit) / 10)
			{
				return false;
			}
			amount = amount * 10 + digit;
			++i;
		}

		while (i < trimmed.size() && std::isspace(static_cast<unsigned char>(trimmed[i])) != 0)
		{
			++i;
		}

		// Parse unit token.
		const size_t unitStart = i;
		while (i < trimmed.size() && std::isalpha(static_cast<unsigned char>(trimmed[i])) != 0)
		{
			++i;
		}
		if (unitStart == i)
		{
			return false;
		}

		std::string unit;
		unit.reserve(i - unitStart);
		for (size_t j = unitStart; j < i; ++j)
		{
			unit.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(trimmed[j]))));
		}

		int64_t multiplier = 0;
		if (!durationUnitMultiplier(unit, multiplier))
		{
			return false;
		}
		if (amount > std::numeric_limits<int64_t>::max() / multiplier)
		{
			return false;
		}

		const int64_t partMs = amount * multiplier;
		if (totalMs > std::numeric_limits<int64_t>::max() - partMs)
		{
			return false;
		}
		totalMs += partMs;
		sawToken = true;
	}

	if (!sawToken)
	{
		return false;
	}

	if (sign < 0)
	{
		totalMs = -totalMs;
	}

	outMilliseconds = totalMs;
	return true;
}

static void closeSocketHandle(SocketHandle s)
{
#ifdef _WIN32
	if (s != INVALID_SOCKET)
	{
		closesocket(s);
	}
#else
	if (s >= 0)
	{
		::close(s);
	}
#endif
}

static uint32_t readBe32(const uint8_t* ptr)
{
	return (static_cast<uint32_t>(ptr[0]) << 24) |
		(static_cast<uint32_t>(ptr[1]) << 16) |
		(static_cast<uint32_t>(ptr[2]) << 8) |
		static_cast<uint32_t>(ptr[3]);
}

static void writeBe32(uint8_t* ptr, uint32_t value)
{
	ptr[0] = static_cast<uint8_t>((value >> 24) & 0xFF);
	ptr[1] = static_cast<uint8_t>((value >> 16) & 0xFF);
	ptr[2] = static_cast<uint8_t>((value >> 8) & 0xFF);
	ptr[3] = static_cast<uint8_t>(value & 0xFF);
}

static void encodeNtpTimestamp(uint8_t* dst, double unixSec)
{
	const double ntpSec = unixSec + kNtpUnixDelta;
	double integral = 0.0;
	double fractional = std::modf(ntpSec, &integral);
	if (fractional < 0.0)
	{
		fractional = 0.0;
	}

	uint32_t secPart = 0;
	if (integral <= 0.0)
	{
		secPart = 0;
	}
	else if (integral >= static_cast<double>(std::numeric_limits<uint32_t>::max()))
	{
		secPart = std::numeric_limits<uint32_t>::max();
	}
	else
	{
		secPart = static_cast<uint32_t>(integral);
	}

	double scaledFrac = fractional * 4294967296.0;
	if (scaledFrac < 0.0)
	{
		scaledFrac = 0.0;
	}
	if (scaledFrac > static_cast<double>(std::numeric_limits<uint32_t>::max()))
	{
		scaledFrac = static_cast<double>(std::numeric_limits<uint32_t>::max());
	}
	const uint32_t fracPart = static_cast<uint32_t>(scaledFrac);

	writeBe32(dst, secPart);
	writeBe32(dst + 4, fracPart);
}

static double decodeNtpTimestamp(const uint8_t* src)
{
	const uint32_t secPart = readBe32(src);
	const uint32_t fracPart = readBe32(src + 4);
	return (static_cast<double>(secPart) - kNtpUnixDelta) + (static_cast<double>(fracPart) / 4294967296.0);
}

static bool setSocketTimeoutMs(SocketHandle sock, int timeoutMs)
{
#ifdef _WIN32
	const DWORD timeout = static_cast<DWORD>(timeoutMs);
	const int okRecv = setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&timeout), sizeof(timeout));
	const int okSend = setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&timeout), sizeof(timeout));
	return okRecv == 0 && okSend == 0;
#else
	struct timeval tv
	{
	};
	tv.tv_sec = timeoutMs / 1000;
	tv.tv_usec = (timeoutMs % 1000) * 1000;
	const int okRecv = setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
	const int okSend = setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
	return okRecv == 0 && okSend == 0;
#endif
}

static int statusPriority(NtpStatus status)
{
	switch (status)
	{
	case NtpStatus::InvalidResponse: return 5;
	case NtpStatus::Timeout: return 4;
	case NtpStatus::SocketError: return 3;
	case NtpStatus::ResolveFailed: return 2;
	case NtpStatus::NoSources: return 1;
	case NtpStatus::Ok: return 0;
	}
	return 0;
}

static NtpResult queryNtpHost(const std::string& host, int timeoutMs)
{
	NtpResult result;
	result.source = host;
	result.status = NtpStatus::ResolveFailed;

	struct addrinfo hints
	{
	};
	hints.ai_family = AF_UNSPEC;
	hints.ai_socktype = SOCK_DGRAM;
	hints.ai_protocol = IPPROTO_UDP;

	struct addrinfo* aiList = nullptr;
	const int gai = getaddrinfo(host.c_str(), "123", &hints, &aiList);
	if (gai != 0 || aiList == nullptr)
	{
		result.status = NtpStatus::ResolveFailed;
		return result;
	}

	NtpStatus hostStatus = NtpStatus::SocketError;

	for (struct addrinfo* ai = aiList; ai != nullptr; ai = ai->ai_next)
	{
		SocketHandle sock = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
		if (sock == kInvalidSocket)
		{
			hostStatus = NtpStatus::SocketError;
			continue;
		}

		setSocketTimeoutMs(sock, timeoutMs);

		std::array<uint8_t, 48> request{};
		request[0] = 0x1B; // LI=0, VN=3, Mode=3 (client)

		const double t1 = unixNowDouble();
		encodeNtpTimestamp(request.data() + 40, t1);

#ifdef _WIN32
		const int addrLen = static_cast<int>(ai->ai_addrlen);
#else
		const socklen_t addrLen = static_cast<socklen_t>(ai->ai_addrlen);
#endif

		const int sent = sendto(
			sock,
			reinterpret_cast<const char*>(request.data()),
			static_cast<int>(request.size()),
			0,
			ai->ai_addr,
			addrLen);
		if (sent < 0)
		{
			hostStatus = NtpStatus::SocketError;
			closeSocketHandle(sock);
			continue;
		}

		std::array<uint8_t, 48> response{};
		struct sockaddr_storage srcAddr
		{
		};
#ifdef _WIN32
		int srcLen = static_cast<int>(sizeof(srcAddr));
#else
		socklen_t srcLen = static_cast<socklen_t>(sizeof(srcAddr));
#endif
		const int received = recvfrom(
			sock,
			reinterpret_cast<char*>(response.data()),
			static_cast<int>(response.size()),
			0,
			reinterpret_cast<sockaddr*>(&srcAddr),
			&srcLen);

		const double t4 = unixNowDouble();
		closeSocketHandle(sock);

		if (received < static_cast<int>(response.size()))
		{
			hostStatus = (received < 0) ? NtpStatus::Timeout : NtpStatus::InvalidResponse;
			continue;
		}

		const int mode = response[0] & 0x7;
		const int stratum = response[1];
		if ((mode != 4 && mode != 5) || stratum <= 0 || stratum > 15)
		{
			hostStatus = NtpStatus::InvalidResponse;
			continue;
		}

		const double t2 = decodeNtpTimestamp(response.data() + 32);
		const double t3 = decodeNtpTimestamp(response.data() + 40);
		double delay = (t4 - t1) - (t3 - t2);
		if (delay < 0.0)
		{
			delay = 0.0;
		}
		const double offset = ((t2 - t1) + (t3 - t4)) / 2.0;

		result.status = NtpStatus::Ok;
		result.offsetSec = offset;
		result.roundTripSec = delay;
		result.stratum = stratum;
		result.syncUnix = unixFromDouble(t4 + offset);
		freeaddrinfo(aiList);
		return result;
	}

	freeaddrinfo(aiList);
	result.status = hostStatus;
	return result;
}

static bool performNtpSync(int timeoutMs)
{
#ifdef _WIN32
	if (!g.wsStarted)
	{
		std::scoped_lock guard(g.lock);
		g.lastSync = NtpResult{};
		g.lastSync.status = NtpStatus::SocketError;
		return false;
	}
#endif

	std::vector<std::string> sources;
	{
		std::scoped_lock guard(g.lock);
		sources = g.ntpSources;
	}

	if (sources.empty())
	{
		std::scoped_lock guard(g.lock);
		g.lastSync = NtpResult{};
		g.lastSync.status = NtpStatus::NoSources;
		return false;
	}

	bool haveBest = false;
	NtpResult best;
	NtpStatus worstError = NtpStatus::ResolveFailed;

	for (const std::string& source : sources)
	{
		NtpResult current = queryNtpHost(source, timeoutMs);
		if (current.status == NtpStatus::Ok)
		{
			if (!haveBest || current.roundTripSec < best.roundTripSec)
			{
				best = std::move(current);
				haveBest = true;
			}
		}
		else if (statusPriority(current.status) > statusPriority(worstError))
		{
			worstError = current.status;
		}
	}

	std::scoped_lock guard(g.lock);
	if (haveBest)
	{
		g.ntpHasSync = true;
		g.ntpOffsetSec = best.offsetSec;
		g.lastSync = best;
		return true;
	}

	g.lastSync = NtpResult{};
	g.lastSync.status = worstError;
	g.lastSync.syncUnix = unixNow(false);
	return false;
}

static cell AMX_NATIVE_CALL n_OTime_Now(AMX*, const cell* params)
{
	const int argc = params[0] / sizeof(cell);
	const bool applyNtp = (argc >= 1) ? (params[1] != 0) : true;
	return static_cast<cell>(unixNow(applyNtp));
}

static cell AMX_NATIVE_CALL n_OTime_DiffSeconds(AMX*, const cell* params)
{
	if ((params[0] / sizeof(cell)) < 2)
	{
		return 0;
	}
	const int64_t diff = static_cast<int64_t>(params[2]) - static_cast<int64_t>(params[1]);
	return static_cast<cell>(clampToInt(diff));
}

static cell AMX_NATIVE_CALL n_OTime_AddSeconds(AMX*, const cell* params)
{
	if ((params[0] / sizeof(cell)) < 2)
	{
		return 0;
	}
	const int64_t sum = static_cast<int64_t>(params[1]) + static_cast<int64_t>(params[2]);
	return static_cast<cell>(clampToInt(sum));
}

static cell AMX_NATIVE_CALL n_OTime_GetPart(AMX*, const cell* params)
{
	const int argc = params[0] / sizeof(cell);
	if (argc < 2)
	{
		return -1;
	}

	const int unixTs = static_cast<int>(params[1]);
	const int part = static_cast<int>(params[2]);
	const bool utc = (argc >= 3) ? (params[3] != 0) : true;

	std::tm tm
	{
	};
	if (!toTm(unixTs, utc, tm))
	{
		return -1;
	}

	switch (static_cast<TimePart>(part))
	{
	case TimePart::Year:
		return static_cast<cell>(tm.tm_year + 1900);
	case TimePart::Month:
		return static_cast<cell>(tm.tm_mon + 1);
	case TimePart::Day:
		return static_cast<cell>(tm.tm_mday);
	case TimePart::Hour:
		return static_cast<cell>(tm.tm_hour);
	case TimePart::Minute:
		return static_cast<cell>(tm.tm_min);
	case TimePart::Second:
		return static_cast<cell>(tm.tm_sec);
	case TimePart::Weekday:
		return static_cast<cell>(tm.tm_wday);
	case TimePart::YearDay:
		return static_cast<cell>(tm.tm_yday + 1);
	case TimePart::WeekOfYear:
		{
			char buf[8] = {'\0'};
			if (std::strftime(buf, sizeof(buf), "%V", &tm) == 0)
			{
				return -1;
			}
			return static_cast<cell>(std::atoi(buf));
		}
	}

	return -1;
}

static cell AMX_NATIVE_CALL n_OTime_IsLeapYear(AMX*, const cell* params)
{
	if ((params[0] / sizeof(cell)) < 1)
	{
		return 0;
	}
	return isLeapYear(static_cast<int>(params[1])) ? 1 : 0;
}

static cell AMX_NATIVE_CALL n_OTime_DaysInMonth(AMX*, const cell* params)
{
	if ((params[0] / sizeof(cell)) < 2)
	{
		return 0;
	}
	return static_cast<cell>(daysInMonth(static_cast<int>(params[1]), static_cast<int>(params[2])));
}

static cell AMX_NATIVE_CALL n_OTime_StartOfDay(AMX*, const cell* params)
{
	const int argc = params[0] / sizeof(cell);
	if (argc < 1)
	{
		return -1;
	}

	const int unixTs = static_cast<int>(params[1]);
	const bool utc = (argc >= 2) ? (params[2] != 0) : true;

	std::tm tm
	{
	};
	if (!toTm(unixTs, utc, tm))
	{
		return -1;
	}

	if (utc)
	{
		int64_t out = 0;
		if (!makeUnixUtc(tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, 0, 0, 0, out))
		{
			return -1;
		}
		return static_cast<cell>(clampToInt(out));
	}

	tm.tm_hour = 0;
	tm.tm_min = 0;
	tm.tm_sec = 0;
	tm.tm_isdst = -1;
	const std::time_t local = std::mktime(&tm);
	return static_cast<cell>(clampToInt(static_cast<int64_t>(local)));
}

static cell AMX_NATIVE_CALL n_OTime_EndOfDay(AMX*, const cell* params)
{
	const int argc = params[0] / sizeof(cell);
	if (argc < 1)
	{
		return -1;
	}

	const int unixTs = static_cast<int>(params[1]);
	const bool utc = (argc >= 2) ? (params[2] != 0) : true;

	std::tm tm
	{
	};
	if (!toTm(unixTs, utc, tm))
	{
		return -1;
	}

	if (utc)
	{
		int64_t out = 0;
		if (!makeUnixUtc(tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, 23, 59, 59, out))
		{
			return -1;
		}
		return static_cast<cell>(clampToInt(out));
	}

	tm.tm_hour = 23;
	tm.tm_min = 59;
	tm.tm_sec = 59;
	tm.tm_isdst = -1;
	const std::time_t local = std::mktime(&tm);
	return static_cast<cell>(clampToInt(static_cast<int64_t>(local)));
}

static cell AMX_NATIVE_CALL n_OTime_MakeUnixUTC(AMX*, const cell* params)
{
	const int argc = params[0] / sizeof(cell);
	if (argc < 3)
	{
		return -1;
	}

	const int year = static_cast<int>(params[1]);
	const int month = static_cast<int>(params[2]);
	const int day = static_cast<int>(params[3]);
	const int hour = (argc >= 4) ? static_cast<int>(params[4]) : 0;
	const int minute = (argc >= 5) ? static_cast<int>(params[5]) : 0;
	const int second = (argc >= 6) ? static_cast<int>(params[6]) : 0;

	int64_t unixTs = 0;
	if (!makeUnixUtc(year, month, day, hour, minute, second, unixTs))
	{
		return -1;
	}
	return static_cast<cell>(clampToInt(unixTs));
}

static cell AMX_NATIVE_CALL n_OTime_ParseISO8601(AMX* amx, const cell* params)
{
	if ((params[0] / sizeof(cell)) < 2)
	{
		return 0;
	}

	std::string iso;
	if (!readAmxString(amx, params[1], iso))
	{
		return 0;
	}

	int unixTs = 0;
	if (!parseIso8601(iso, unixTs))
	{
		return 0;
	}

	return writeAmxCellRef(amx, params[2], static_cast<cell>(unixTs)) ? 1 : 0;
}

static cell AMX_NATIVE_CALL n_OTime_Format(AMX* amx, const cell* params)
{
	const int argc = params[0] / sizeof(cell);
	if (argc < 4)
	{
		return 0;
	}

	const int unixTs = static_cast<int>(params[1]);
	std::string fmt;
	if (!readAmxString(amx, params[2], fmt))
	{
		return 0;
	}

	const int len = static_cast<int>(params[4]);
	if (len <= 0)
	{
		return 0;
	}

	const bool utc = (argc >= 5) ? (params[5] != 0) : true;

	std::tm tm
	{
	};
	if (!toTm(unixTs, utc, tm))
	{
		return 0;
	}

	const size_t cap = static_cast<size_t>(std::clamp(len, 1, 4096));
	std::vector<char> out(cap, '\0');
	const size_t written = std::strftime(out.data(), out.size(), fmt.c_str(), &tm);
	if (!writeAmxString(amx, params[3], params[4], std::string_view(out.data(), written)))
	{
		return 0;
	}

	return static_cast<cell>(written);
}

static cell AMX_NATIVE_CALL n_OTime_FormatISO8601(AMX* amx, const cell* params)
{
	const int argc = params[0] / sizeof(cell);
	if (argc < 3)
	{
		return 0;
	}

	const int unixTs = static_cast<int>(params[1]);
	const int len = static_cast<int>(params[3]);
	if (len <= 0)
	{
		return 0;
	}

	const bool utc = (argc >= 4) ? (params[4] != 0) : true;

	std::tm tm
	{
	};
	if (!toTm(unixTs, utc, tm))
	{
		return 0;
	}

	std::string result;
	if (utc)
	{
		char buf[32] = {'\0'};
		const size_t written = std::strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%SZ", &tm);
		result.assign(buf, written);
	}
	else
	{
		char buf[40] = {'\0'};
		const size_t written = std::strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%S%z", &tm);
		result.assign(buf, written);
		if (result.size() >= 5)
		{
			result.insert(result.size() - 2, ":");
		}
	}

	if (!writeAmxString(amx, params[2], params[3], result))
	{
		return 0;
	}
	return static_cast<cell>(result.size());
}

static cell AMX_NATIVE_CALL n_OTime_ParseDurationMs(AMX* amx, const cell* params)
{
	if ((params[0] / sizeof(cell)) < 2)
	{
		return 0;
	}

	std::string input;
	if (!readAmxString(amx, params[1], input))
	{
		return 0;
	}

	int64_t outMs = 0;
	if (!parseDurationMs(input, outMs))
	{
		return 0;
	}
	if (outMs < static_cast<int64_t>(std::numeric_limits<int>::min()) ||
		outMs > static_cast<int64_t>(std::numeric_limits<int>::max()))
	{
		return 0;
	}

	return writeAmxCellRef(amx, params[2], static_cast<cell>(outMs)) ? 1 : 0;
}

static cell AMX_NATIVE_CALL n_OTime_NTPClearSources(AMX*, const cell*)
{
	std::scoped_lock guard(g.lock);
	g.ntpSources.clear();
	return 1;
}

static cell AMX_NATIVE_CALL n_OTime_NTPSetDefaultSources(AMX*, const cell*)
{
	std::scoped_lock guard(g.lock);
	g.setDefaultSourcesLocked();
	return 1;
}

static cell AMX_NATIVE_CALL n_OTime_NTPAddSource(AMX* amx, const cell* params)
{
	if ((params[0] / sizeof(cell)) < 1)
	{
		return 0;
	}

	std::string host;
	if (!readAmxString(amx, params[1], host))
	{
		return 0;
	}
	host = trimAscii(host);
	if (host.empty())
	{
		return 0;
	}

	std::scoped_lock guard(g.lock);
	if (std::find(g.ntpSources.begin(), g.ntpSources.end(), host) != g.ntpSources.end())
	{
		return 1;
	}
	g.ntpSources.push_back(host);
	return 1;
}

static cell AMX_NATIVE_CALL n_OTime_NTPRemoveSource(AMX* amx, const cell* params)
{
	if ((params[0] / sizeof(cell)) < 1)
	{
		return 0;
	}

	std::string host;
	if (!readAmxString(amx, params[1], host))
	{
		return 0;
	}
	host = trimAscii(host);

	std::scoped_lock guard(g.lock);
	auto it = std::remove(g.ntpSources.begin(), g.ntpSources.end(), host);
	if (it == g.ntpSources.end())
	{
		return 0;
	}
	g.ntpSources.erase(it, g.ntpSources.end());
	return 1;
}

static cell AMX_NATIVE_CALL n_OTime_NTPGetSourceCount(AMX*, const cell*)
{
	std::scoped_lock guard(g.lock);
	return static_cast<cell>(g.ntpSources.size());
}

static cell AMX_NATIVE_CALL n_OTime_NTPGetSource(AMX* amx, const cell* params)
{
	if ((params[0] / sizeof(cell)) < 3)
	{
		return 0;
	}

	const int index = static_cast<int>(params[1]);
	std::string value;
	{
		std::scoped_lock guard(g.lock);
		if (index < 0 || static_cast<size_t>(index) >= g.ntpSources.size())
		{
			return 0;
		}
		value = g.ntpSources[static_cast<size_t>(index)];
	}

	return writeAmxString(amx, params[2], params[3], value) ? 1 : 0;
}

static cell AMX_NATIVE_CALL n_OTime_NTPSync(AMX*, const cell* params)
{
	const int argc = params[0] / sizeof(cell);
	int timeoutMs = (argc >= 1) ? static_cast<int>(params[1]) : 1500;
	timeoutMs = std::clamp(timeoutMs, 100, 10000);
	return performNtpSync(timeoutMs) ? 1 : 0;
}

static cell AMX_NATIVE_CALL n_OTime_NTPHasSync(AMX*, const cell*)
{
	std::scoped_lock guard(g.lock);
	return g.ntpHasSync ? 1 : 0;
}

static cell AMX_NATIVE_CALL n_OTime_NTPGetLastStatus(AMX*, const cell*)
{
	std::scoped_lock guard(g.lock);
	return static_cast<cell>(g.lastSync.status);
}

static cell AMX_NATIVE_CALL n_OTime_NTPGetLastOffsetMs(AMX*, const cell*)
{
	std::scoped_lock guard(g.lock);
	if (!g.ntpHasSync)
	{
		return 0;
	}
	return static_cast<cell>(std::llround(g.lastSync.offsetSec * 1000.0));
}

static cell AMX_NATIVE_CALL n_OTime_NTPGetLastRoundTripMs(AMX*, const cell*)
{
	std::scoped_lock guard(g.lock);
	return static_cast<cell>(std::llround(g.lastSync.roundTripSec * 1000.0));
}

static cell AMX_NATIVE_CALL n_OTime_NTPGetLastStratum(AMX*, const cell*)
{
	std::scoped_lock guard(g.lock);
	return static_cast<cell>(g.lastSync.stratum);
}

static cell AMX_NATIVE_CALL n_OTime_NTPGetLastSyncUnix(AMX*, const cell*)
{
	std::scoped_lock guard(g.lock);
	return static_cast<cell>(g.lastSync.syncUnix);
}

static cell AMX_NATIVE_CALL n_OTime_NTPGetLastSource(AMX* amx, const cell* params)
{
	if ((params[0] / sizeof(cell)) < 2)
	{
		return 0;
	}

	std::string source;
	{
		std::scoped_lock guard(g.lock);
		source = g.lastSync.source;
	}

	return writeAmxString(amx, params[1], params[2], source) ? 1 : 0;
}

static AMX_NATIVE_INFO kNativeList[] = {
	{"OTime_Now", n_OTime_Now},
	{"OTime_DiffSeconds", n_OTime_DiffSeconds},
	{"OTime_AddSeconds", n_OTime_AddSeconds},
	{"OTime_GetPart", n_OTime_GetPart},
	{"OTime_IsLeapYear", n_OTime_IsLeapYear},
	{"OTime_DaysInMonth", n_OTime_DaysInMonth},
	{"OTime_StartOfDay", n_OTime_StartOfDay},
	{"OTime_EndOfDay", n_OTime_EndOfDay},
	{"OTime_MakeUnixUTC", n_OTime_MakeUnixUTC},
	{"OTime_ParseISO8601", n_OTime_ParseISO8601},
	{"OTime_Format", n_OTime_Format},
	{"OTime_FormatISO8601", n_OTime_FormatISO8601},
	{"OTime_ParseDurationMs", n_OTime_ParseDurationMs},
	{"OTime_NTPClearSources", n_OTime_NTPClearSources},
	{"OTime_NTPSetDefaultSources", n_OTime_NTPSetDefaultSources},
	{"OTime_NTPAddSource", n_OTime_NTPAddSource},
	{"OTime_NTPRemoveSource", n_OTime_NTPRemoveSource},
	{"OTime_NTPGetSourceCount", n_OTime_NTPGetSourceCount},
	{"OTime_NTPGetSource", n_OTime_NTPGetSource},
	{"OTime_NTPSync", n_OTime_NTPSync},
	{"OTime_NTPHasSync", n_OTime_NTPHasSync},
	{"OTime_NTPGetLastStatus", n_OTime_NTPGetLastStatus},
	{"OTime_NTPGetLastOffsetMs", n_OTime_NTPGetLastOffsetMs},
	{"OTime_NTPGetLastRoundTripMs", n_OTime_NTPGetLastRoundTripMs},
	{"OTime_NTPGetLastStratum", n_OTime_NTPGetLastStratum},
	{"OTime_NTPGetLastSyncUnix", n_OTime_NTPGetLastSyncUnix},
	{"OTime_NTPGetLastSource", n_OTime_NTPGetLastSource},
	{nullptr, nullptr},
};

class OmpTimeComponent final : public IComponent, public PawnEventHandler
{
public:
	PROVIDE_UID(0xA9A783CBE4479131);

	StringView componentName() const override
	{
		return "omp-time";
	}

	SemanticVersion componentVersion() const override
	{
		return SemanticVersion(0, 1, 0, 0);
	}

	void onLoad(ICore* core) override
	{
		g.core = core;
		{
			std::scoped_lock guard(g.lock);
			g.setDefaultSourcesLocked();
			g.lastSync.status = NtpStatus::NoSources;
		}

#ifdef _WIN32
		WSADATA wsaData;
		if (WSAStartup(MAKEWORD(2, 2), &wsaData) == 0)
		{
			g.wsStarted = true;
		}
		else
		{
			g.log("[omp-time] Warning: WSAStartup failed, NTP sync unavailable");
		}
#endif

		g.log("[omp-time] loaded");
	}

	void onInit(IComponentList* components) override
	{
		g.pawn = components->queryComponent<IPawnComponent>();
		if (!g.pawn)
		{
			g.log("[omp-time] Pawn component not found; natives not registered");
			return;
		}

		setAmxFunctions(g.pawn->getAmxFunctions());
		g.pawn->getEventDispatcher().addEventHandler(this);
		g.eventsRegistered = true;

		if (IPawnScript* main = g.pawn->mainScript(); main != nullptr)
		{
			registerScript(*main);
		}
		for (IPawnScript* side : g.pawn->sideScripts())
		{
			if (side != nullptr)
			{
				registerScript(*side);
			}
		}
	}

	void onReady() override {}

	void onAmxLoad(IPawnScript& script) override
	{
		registerScript(script);
	}

	void onAmxUnload(IPawnScript&) override {}

	void onFree(IComponent* component) override
	{
		if (component == g.pawn)
		{
			if (g.eventsRegistered && g.pawn != nullptr)
			{
				g.pawn->getEventDispatcher().removeEventHandler(this);
				g.eventsRegistered = false;
			}
			g.pawn = nullptr;
			setAmxFunctions();
		}
	}

	void reset() override {}

	void free() override
	{
		if (g.eventsRegistered && g.pawn != nullptr)
		{
			g.pawn->getEventDispatcher().removeEventHandler(this);
			g.eventsRegistered = false;
		}

		setAmxFunctions();

#ifdef _WIN32
		if (g.wsStarted)
		{
			WSACleanup();
			g.wsStarted = false;
		}
#endif
		delete this;
	}

private:
	void registerScript(IPawnScript& script)
	{
		AMX* amx = script.GetAMX();
		if (amx == nullptr)
		{
			return;
		}

		const int err = amx_Register(amx, kNativeList, -1);
		if (err != AMX_ERR_NONE && err != AMX_ERR_NOTFOUND)
		{
			g.log("[omp-time] amx_Register failed with error %d", err);
		}
	}
};

} // namespace otime

COMPONENT_ENTRY_POINT()
{
	return new otime::OmpTimeComponent();
}
