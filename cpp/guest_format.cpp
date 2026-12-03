#include "guest_format.hpp"

#include <array>
#include <charconv>
#include <cstring>
#include <limits>
#include <string_view>

namespace arm64metal {
namespace {

constexpr std::size_t kMaximumFieldWidth = 4096;

void append_text(std::vector<std::uint8_t>& output, std::string_view text) {
    output.insert(output.end(), text.begin(), text.end());
}

void append_padded(std::vector<std::uint8_t>& output, std::string_view text,
                   std::size_t width, bool left, bool zero_pad, bool alternate,
                   char conversion) {
    std::string prefix;
    if (alternate && (conversion == 'x' || conversion == 'X') && text != "0") {
        prefix = conversion == 'X' ? "0X" : "0x";
    } else if (alternate && conversion == 'o' &&
               (text.empty() || text.front() != '0')) {
        prefix = "0";
    }

    const auto length = prefix.size() + text.size();
    if (length >= width) {
        append_text(output, prefix);
        append_text(output, text);
        return;
    }
    const auto padding = width - length;
    if (left) {
        append_text(output, prefix);
        append_text(output, text);
        output.insert(output.end(), padding, ' ');
        return;
    }
    if (!zero_pad) {
        output.insert(output.end(), padding, static_cast<std::uint8_t>(' '));
        append_text(output, prefix);
        append_text(output, text);
        return;
    }
    append_text(output, prefix);
    if (!text.empty() && text.front() == '-') {
        output.push_back('-');
        output.insert(output.end(), padding, static_cast<std::uint8_t>('0'));
        append_text(output, std::string_view(text).substr(1));
        return;
    }
    output.insert(output.end(), padding, static_cast<std::uint8_t>('0'));
    append_text(output, text);
}

template <typename Integer>
std::string integer_text(Integer value, int base, bool uppercase = false) {
    std::array<char, 66> buffer{};
    const auto converted = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value, base);
    if (converted.ec != std::errc{}) throw GuestFormatError("Unable to format guest integer");
    std::string result(buffer.data(), converted.ptr);
    if (uppercase) {
        for (auto& character : result) {
            if (character >= 'a' && character <= 'z') character -= 'a' - 'A';
        }
    }
    return result;
}

template <typename Signed, typename Unsigned>
Signed bit_cast_signed(Unsigned value) {
    static_assert(sizeof(Signed) == sizeof(Unsigned));
    Signed result;
    std::memcpy(&result, &value, sizeof(result));
    return result;
}

}  // namespace

std::vector<std::uint8_t> format_guest_output(
    const std::vector<std::uint8_t>& format,
    const GuestArgumentReader& argument,
    const GuestStringReader& string) {
    std::vector<std::uint8_t> output;
    std::size_t index = 0;
    while (index < format.size()) {
        const auto byte = format[index++];
        if (byte != '%') {
            output.push_back(byte);
            continue;
        }

        bool alternate = false;
        bool zero_pad = false;
        bool left = false;
        while (index < format.size() && (format[index] == '#' || format[index] == '0' ||
                                         format[index] == '-')) {
            if (format[index] == '#') alternate = true;
            if (format[index] == '0') zero_pad = true;
            if (format[index] == '-') left = true;
            ++index;
        }
        std::size_t width = 0;
        const bool dynamic_width = index < format.size() && format[index] == '*';
        if (dynamic_width) ++index;
        while (!dynamic_width && index < format.size() &&
               format[index] >= '0' && format[index] <= '9') {
            const auto digit = static_cast<std::size_t>(format[index++] - '0');
            if (width > (kMaximumFieldWidth - digit) / 10) {
                throw GuestFormatError("Guest printf field width exceeds limit");
            }
            width = width * 10 + digit;
        }

        const bool has_precision = index < format.size() && format[index] == '.';
        bool dynamic_precision = false;
        std::optional<std::size_t> precision;
        if (has_precision) {
            ++index;
            dynamic_precision = index < format.size() && format[index] == '*';
            if (dynamic_precision) {
                ++index;
            } else {
                constexpr auto maximum = std::numeric_limits<std::int32_t>::max();
                std::size_t limit = 0;
                while (index < format.size() &&
                       format[index] >= '0' && format[index] <= '9') {
                    const auto digit = static_cast<std::size_t>(format[index++] - '0');
                    if (limit > (maximum - digit) / 10) {
                        throw GuestFormatError("Guest printf string precision exceeds limit");
                    }
                    limit = limit * 10 + digit;
                }
                precision = limit;
            }
        }

        bool wide = false;
        if (index < format.size() && (format[index] == 'j' || format[index] == 'l' ||
                                      format[index] == 't' || format[index] == 'z')) {
            wide = true;
            const auto modifier = format[index++];
            if (modifier == 'l' && index < format.size() && format[index] == 'l') ++index;
        }
        if (index >= format.size()) throw GuestFormatError("Incomplete guest printf conversion");

        const auto conversion = format[index++];
        if (conversion == '%' && !wide && width == 0 && !dynamic_width && !has_precision &&
            !alternate && !zero_pad && !left) {
            output.push_back('%');
            continue;
        }
        const bool supported = conversion == 'd' || conversion == 'i' || conversion == 'u' ||
                               conversion == 'x' || conversion == 'X' || conversion == 'o' ||
                               conversion == 'c' || conversion == 's';
        if (!supported || (wide && (conversion == 'c' || conversion == 's'))) {
            throw GuestFormatError("Unsupported guest printf conversion");
        }
        if ((conversion == 'c' || conversion == 's') && alternate) {
            throw GuestFormatError("Unsupported guest printf conversion flags");
        }
        if (has_precision && conversion != 's') {
            throw GuestFormatError("Unsupported guest printf conversion");
        }
        if (dynamic_width) {
            const std::int64_t field = bit_cast_signed<std::int32_t>(
                static_cast<std::uint32_t>(argument()));
            const auto magnitude = static_cast<std::size_t>(field < 0 ? -field : field);
            if (magnitude > kMaximumFieldWidth) {
                throw GuestFormatError("Guest printf field width exceeds limit");
            }
            width = magnitude;
            left = left || field < 0;
        }

        if (dynamic_precision) {
            const auto requested = bit_cast_signed<std::int32_t>(
                static_cast<std::uint32_t>(argument()));
            if (requested >= 0) precision = static_cast<std::size_t>(requested);
        }
        const auto raw = argument();
        const auto number = wide ? raw : static_cast<std::uint32_t>(raw);
        const auto append_integer = [&](std::string_view digits) {
            append_padded(output, digits, width, left, zero_pad, alternate, conversion);
        };
        switch (conversion) {
            case 'd':
            case 'i':
                if (wide) {
                    append_integer(integer_text(bit_cast_signed<std::int64_t>(raw), 10));
                } else {
                    append_integer(integer_text(bit_cast_signed<std::int32_t>(
                        static_cast<std::uint32_t>(number)), 10));
                }
                break;
            case 'u':
                append_integer(integer_text(number, 10));
                break;
            case 'x':
                append_integer(integer_text(number, 16));
                break;
            case 'X':
                append_integer(integer_text(number, 16, true));
                break;
            case 'o':
                append_integer(integer_text(number, 8));
                break;
            case 'c': {
                const auto character = static_cast<std::uint8_t>(raw);
                if (!left && width > 1) output.insert(output.end(), width - 1, ' ');
                output.push_back(character);
                if (left && width > 1) output.insert(output.end(), width - 1, ' ');
                break;
            }
            case 's': {
                const auto bytes = string(raw, precision);
                if (!left && bytes.size() < width) output.insert(output.end(), width - bytes.size(), ' ');
                output.insert(output.end(), bytes.begin(), bytes.end());
                if (left && bytes.size() < width) output.insert(output.end(), width - bytes.size(), ' ');
                break;
            }
            default: throw GuestFormatError("Unsupported guest printf conversion");
        }
    }
    return output;
}

}  // namespace arm64metal
