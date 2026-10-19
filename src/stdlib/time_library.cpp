#include "stdlib/time_library.hpp"
#include "stdlib/library_install.hpp"
#include "stdlib/native_call.hpp"
#include "common/lua_error.hpp"
#include <array>
#include <chrono>

namespace luax::core {
namespace {
using namespace std::chrono;
constexpr LuaInteger minMillis = -62135596800000LL;
constexpr LuaInteger maxMillis = 253402300799999LL;
void now(NativeCallFrame& frame) {
    if (frame.arguments().size() != 0)
        throw RuntimeError("time.now_ms: no arguments expected");
    frame.results().addInteger(frame.currentTimeMilliseconds());
}
void parse(NativeCallFrame& frame) {
    const auto& args = frame.arguments();
    if (args.size() != 1 || !args.value(0).isString())
        throw RuntimeError("time.parse_utc: one string expected");
    const StrView s = args.value(0).asString()->view();
    frame.consumeNativeWork(s.size() + 1);
    if (s.size() != 24 || s[4] != '-' || s[7] != '-' || s[10] != 'T' || s[13] != ':' || s[16] != ':' || s[19] != '.' ||
        s[23] != 'Z')
        throw RuntimeError("time.parse_utc: expected YYYY-MM-DDTHH:mm:ss.sssZ");
    auto digits = [&](usize start, usize count) {
        unsigned result = 0;
        for (usize i = start; i < start + count; ++i) {
            if (s[i] < '0' || s[i] > '9')
                throw RuntimeError("time.parse_utc: invalid digit");
            result = result * 10 + static_cast<unsigned>(s[i] - '0');
        }
        return result;
    };
    const unsigned y = digits(0, 4), m = digits(5, 2), d = digits(8, 2);
    const unsigned h = digits(11, 2), minute = digits(14, 2), second = digits(17, 2), ms = digits(20, 3);
    const year_month_day date{year{static_cast<int>(y)}, month{m}, day{d}};
    if (y == 0 || !date.ok() || h > 23 || minute > 59 || second > 59)
        throw RuntimeError("time.parse_utc: date or time is out of range");
    const auto result = duration_cast<milliseconds>(sys_days(date).time_since_epoch()) + hours(h) + minutes(minute) +
                        seconds(second) + milliseconds(ms);
    frame.results().addInteger(static_cast<LuaInteger>(result.count()));
}
void format(NativeCallFrame& frame) {
    const auto& args = frame.arguments();
    if (args.size() != 1 || !args.value(0).isInteger())
        throw RuntimeError("time.format_utc: one integer expected");
    const LuaInteger ms = args.value(0).asInteger();
    if (ms < minMillis || ms > maxMillis)
        throw RuntimeError("time.format_utc: year must be in 0001..9999");
    frame.consumeNativeWork(25);
    const sys_time<milliseconds> point{milliseconds{ms}};
    const auto datePoint = floor<days>(point);
    const year_month_day date{datePoint};
    const hh_mm_ss<milliseconds> daytime{point - datePoint};
    luax::Arr<char, 24> out{};
    auto digits = [&](usize start, usize count, unsigned value) {
        while (count != 0) {
            out[start + --count] = static_cast<char>('0' + value % 10);
            value /= 10;
        }
    };
    digits(0, 4, static_cast<unsigned>(static_cast<int>(date.year())));
    digits(5, 2, static_cast<unsigned>(date.month()));
    digits(8, 2, static_cast<unsigned>(date.day()));
    digits(11, 2, static_cast<unsigned>(daytime.hours().count()));
    digits(14, 2, static_cast<unsigned>(daytime.minutes().count()));
    digits(17, 2, static_cast<unsigned>(daytime.seconds().count()));
    digits(20, 3, static_cast<unsigned>(daytime.subseconds().count()));
    out[4] = out[7] = '-';
    out[10] = 'T';
    out[13] = out[16] = ':';
    out[19] = '.';
    out[23] = 'Z';
    frame.results().addString(StrView(out.data(), out.size()));
}
} // 命名空间
void installTimeLibrary(LuaState& state, Table& environment) {
    const luax::Arr<std::pair<StrView, NativeFunction>, 3> functions{
        {{"now_ms", now}, {"parse_utc", parse}, {"format_utc", format}}};
    installNativeLibrary(state, environment, "time", functions);
}
} // 命名空间 luax::core
