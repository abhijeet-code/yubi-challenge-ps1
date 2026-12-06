#pragma once

#include <cmath>
#include <cstdint>
#include <iomanip>
#include <sstream>
#include <string>

namespace bond {

class Fixed1e6 {
public:
    static constexpr int64_t SCALE = 1'000'000LL;

    constexpr Fixed1e6() noexcept : raw_(0) {}
    constexpr explicit Fixed1e6(int64_t raw) noexcept : raw_(raw) {}

    static Fixed1e6 from_double(double v) noexcept {
        return Fixed1e6(static_cast<int64_t>(std::llrint(v * static_cast<double>(SCALE))));
    }

    static constexpr Fixed1e6 from_int(int64_t v) noexcept {
        return Fixed1e6(v * SCALE);
    }

    constexpr int64_t raw() const noexcept { return raw_; }
    constexpr double to_double() const noexcept {
        return static_cast<double>(raw_) / static_cast<double>(SCALE);
    }

    constexpr Fixed1e6 operator+(Fixed1e6 o) const noexcept { return Fixed1e6(raw_ + o.raw_); }
    constexpr Fixed1e6 operator-(Fixed1e6 o) const noexcept { return Fixed1e6(raw_ - o.raw_); }
    constexpr Fixed1e6 operator-() const noexcept { return Fixed1e6(-raw_); }

    constexpr Fixed1e6& operator+=(Fixed1e6 o) noexcept {
        raw_ += o.raw_;
        return *this;
    }
    constexpr Fixed1e6& operator-=(Fixed1e6 o) noexcept {
        raw_ -= o.raw_;
        return *this;
    }

    constexpr Fixed1e6 operator*(Fixed1e6 o) const noexcept {
        __int128 prod = static_cast<__int128>(raw_) * static_cast<__int128>(o.raw_);
        return Fixed1e6(div_round_even(prod, SCALE));
    }

    constexpr Fixed1e6 operator/(Fixed1e6 o) const noexcept {
        __int128 num = static_cast<__int128>(raw_) * static_cast<__int128>(SCALE);
        return Fixed1e6(div_round_even(num, static_cast<__int128>(o.raw_)));
    }

    constexpr bool operator==(Fixed1e6 o) const noexcept { return raw_ == o.raw_; }
    constexpr bool operator!=(Fixed1e6 o) const noexcept { return raw_ != o.raw_; }
    constexpr bool operator<(Fixed1e6 o) const noexcept { return raw_ < o.raw_; }
    constexpr bool operator<=(Fixed1e6 o) const noexcept { return raw_ <= o.raw_; }
    constexpr bool operator>(Fixed1e6 o) const noexcept { return raw_ > o.raw_; }
    constexpr bool operator>=(Fixed1e6 o) const noexcept { return raw_ >= o.raw_; }

    std::string to_string(int decimals = 6) const {
        std::ostringstream oss;
        oss << std::fixed << std::setprecision(decimals) << to_double();
        return oss.str();
    }

private:
    int64_t raw_;

    static constexpr int64_t div_round_even(__int128 num, __int128 den) noexcept {
        bool neg = (num < 0) ^ (den < 0);
        __int128 an = num < 0 ? -num : num;
        __int128 ad = den < 0 ? -den : den;
        __int128 q = an / ad;
        __int128 r = an % ad;
        __int128 twice_r = r * 2;
        if (twice_r > ad || (twice_r == ad && (q & 1))) {
            ++q;
        }
        return static_cast<int64_t>(neg ? -q : q);
    }
};

} // namespace bond