#pragma once

#include <cctype>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace eclipse::ai::utf8 {
    inline bool isCyrillic(std::string_view text) {
        for (size_t i = 0; i + 1 < text.size(); ++i) {
            auto a = static_cast<unsigned char>(text[i]);
            auto b = static_cast<unsigned char>(text[i + 1]);
            if ((a == 0xD0 || a == 0xD1 || a == 0xD2) && (b & 0xC0) == 0x80) {
                return true;
            }
        }
        return false;
    }

    // Lowercase ASCII and the Cyrillic letters used by Russian and Ukrainian.
    // The original UTF-8 byte sequence is preserved for all other characters.
    inline std::string lowercase(std::string_view input) {
        std::string result;
        result.reserve(input.size());

        for (size_t i = 0; i < input.size(); ++i) {
            auto c = static_cast<unsigned char>(input[i]);
            if (c >= 'A' && c <= 'Z') {
                result.push_back(static_cast<char>(c + ('a' - 'A')));
                continue;
            }

            if (c == 0xD0 && i + 1 < input.size()) {
                auto next = static_cast<unsigned char>(input[i + 1]);
                // А..П -> а..п (same UTF-8 lead byte)
                if (next >= 0x90 && next <= 0x9F) {
                    result.push_back(static_cast<char>(0xD0));
                    result.push_back(static_cast<char>(next + 0x20));
                    ++i;
                    continue;
                }
                // Р..Я -> р..я (the lowercase range crosses into D1)
                if (next >= 0xA0 && next <= 0xAF) {
                    result.push_back(static_cast<char>(0xD1));
                    result.push_back(static_cast<char>(next - 0x20));
                    ++i;
                    continue;
                }
                // Ё -> ё
                if (next == 0x81) {
                    result.push_back(static_cast<char>(0xD1));
                    result.push_back(static_cast<char>(0x91));
                    ++i;
                    continue;
                }
                // Ukrainian Є, І, Ї -> є, і, ї
                if (next == 0x84 || next == 0x86 || next == 0x87) {
                    result.push_back(static_cast<char>(0xD1));
                    result.push_back(static_cast<char>(next + 0x10));
                    ++i;
                    continue;
                }
            }

            // Ukrainian Ґ -> ґ
            if (c == 0xD2 && i + 1 < input.size() &&
                static_cast<unsigned char>(input[i + 1]) == 0x90) {
                result.push_back(static_cast<char>(0xD2));
                result.push_back(static_cast<char>(0x91));
                ++i;
                continue;
            }

            result.push_back(static_cast<char>(c));
        }

        return result;
    }

    inline bool isWordByte(unsigned char c) {
        return c >= 0x80 || std::isalnum(c) || c == '_';
    }

    inline bool isAscii(std::string_view text) {
        for (unsigned char c : text) {
            if (c >= 0x80) return false;
        }
        return true;
    }
}
