/* Copyright (c) 2026 M.A.X. Port Team
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in all
 * copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 */

#ifndef RPK_ICUDATA_HPP
#define RPK_ICUDATA_HPP

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace Rpk {

inline constexpr size_t IcuDataAlignment = 16;

/* An item of an ICU common data package, offset and size in bytes from the start of the package. */
struct IcuDataItem {
    std::string name;
    size_t offset;
    size_t size;
};

struct IcuData {
    size_t header_size;
    std::string prefix;
    std::vector<IcuDataItem> items;
};

/* Reads the header and the table of contents of a little-endian ASCII common data package. */
[[nodiscard]] bool ParseIcuData(const std::vector<uint8_t>& package, IcuData& data, std::string& error);

/* The listed items, named without the package prefix, in a new package with the same header and aligned items. */
[[nodiscard]] bool TrimIcuData(const std::vector<uint8_t>& package, const std::vector<std::string>& items,
                               std::vector<uint8_t>& trimmed, std::string& error);

/* The keep-list is an object with an "items" array that names each item once. */
[[nodiscard]] bool ParseIcuDataItems(const std::string& text, std::vector<std::string>& items, std::string& error);
[[nodiscard]] bool LoadIcuDataItems(const std::filesystem::path& path, std::vector<std::string>& items,
                                    std::string& error);

}  // namespace Rpk

#endif /* RPK_ICUDATA_HPP */
