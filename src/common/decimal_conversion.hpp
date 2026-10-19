#pragma once

#include "common/lua_types.hpp"

#include <cerrno>
#include <cfenv>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <locale.h>
#include <new>
#include <type_traits>

#if defined(__APPLE__)
#include <xlocale.h>
#endif

namespace luax::core {
namespace decimal_detail {

// Older libc++ versions do not implement floating-point from_chars. The
// fallback's immutable C locale is bounded libc metadata shared by all calls;
// each caller supplies its own allocation domain for the NUL-terminated copy.
class NumberLocale final {
public:
    NumberLocale() {
        if (handle == nullptr)
            throw std::bad_alloc();
    }
    ~NumberLocale() {
#if defined(_WIN32)
        _free_locale(handle);
#else
        freelocale(handle);
#endif
    }
    NumberLocale(const NumberLocale&) = delete;
    NumberLocale& operator=(const NumberLocale&) = delete;

#if defined(_WIN32)
    _locale_t handle = _create_locale(LC_NUMERIC, "C");
#else
    locale_t handle = newlocale(LC_NUMERIC_MASK, "C", nullptr);
#endif
};

inline const NumberLocale& numberLocale() {
    static const NumberLocale locale;
    return locale;
}

class NumberRounding final {
public:
    NumberRounding() : previous_(std::fegetround()) {
        ready = previous_ != -1 && (previous_ == FE_TONEAREST || std::fesetround(FE_TONEAREST) == 0);
    }
    ~NumberRounding() {
        if (ready && previous_ != FE_TONEAREST)
            std::fesetround(previous_);
    }
    NumberRounding(const NumberRounding&) = delete;
    NumberRounding& operator=(const NumberRounding&) = delete;

    bool ready;

private:
    int previous_;
};

} // namespace decimal_detail

// The caller validates the decimal grammar first. Conversion is independent of
// process locale and rounding mode, accepts representable nonzero subnormals,
// and rejects overflow or a nonzero significand rounded to zero.
template <typename Number, typename MakeBuffer>
bool parseFiniteDecimal(StrView text, Number& value, MakeBuffer&& makeBuffer) {
    static_assert(std::is_same_v<Number, double>);
    if constexpr (requires {
                      std::from_chars(text.data(), text.data() + text.size(), value, std::chars_format::general);
                  }) {
        const auto parsed = std::from_chars(text.data(), text.data() + text.size(), value, std::chars_format::general);
        return parsed.ec == std::errc{} && parsed.ptr == text.data() + text.size() && std::isfinite(value);
    } else {
        const auto& locale = decimal_detail::numberLocale();
        auto terminated = makeBuffer();
        terminated.reserve(text.size() + 1);
        terminated.insert(terminated.end(), text.begin(), text.end());
        terminated.push_back('\0');
        const decimal_detail::NumberRounding rounding;
        if (!rounding.ready)
            return false;
        char* end = nullptr;
        errno = 0;
#if defined(_WIN32)
        value = _strtod_l(terminated.data(), &end, locale.handle);
#else
        value = strtod_l(terminated.data(), &end, locale.handle);
#endif
        // libc may report ERANGE for a representable nonzero subnormal.
        if (end == terminated.data() || end != terminated.data() + text.size() || !std::isfinite(value) ||
            (errno != 0 && errno != ERANGE))
            return false;
        if (value == 0) {
            for (char ch : text) {
                if (ch == 'e' || ch == 'E')
                    break;
                if (ch >= '1' && ch <= '9')
                    return false;
            }
        }
        return true;
    }
}

} // namespace luax::core
