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

#include <gtest/gtest.h>
#include <unicode/bytestream.h>
#include <unicode/casemap.h>
#include <unicode/normalizer2.h>
#include <unicode/uchar.h>
#include <unicode/uversion.h>

#include <string>

/* Upper case by the case rules of a locale. */
static std::string IcuTest_ToUpper(const char* locale, const char* text) {
    std::string result;
    icu::StringByteSink<std::string> sink(&result);
    UErrorCode status = U_ZERO_ERROR;

    icu::CaseMap::utf8ToUpper(locale, 0, text, sink, nullptr, status);

    EXPECT_TRUE(U_SUCCESS(status)) << u_errorName(status);

    return result;
}

/* Capital first letter by the case rules of a locale, the rest unchanged. */
static std::string IcuTest_ToCapital(const char* locale, const char* text) {
    std::string result;
    icu::StringByteSink<std::string> sink(&result);
    UErrorCode status = U_ZERO_ERROR;

    icu::CaseMap::utf8ToTitle(locale, U_TITLECASE_WHOLE_STRING | U_TITLECASE_NO_LOWERCASE, nullptr, text, sink, nullptr,
                              status);

    EXPECT_TRUE(U_SUCCESS(status)) << u_errorName(status);

    return result;
}

/* Normalization Form C. */
static std::string IcuTest_ToNfc(const char* text) {
    std::string result;
    icu::StringByteSink<std::string> sink(&result);
    UErrorCode status = U_ZERO_ERROR;
    const icu::Normalizer2* nfc = icu::Normalizer2::getNFCInstance(status);

    if (U_SUCCESS(status)) {
        nfc->normalizeUTF8(0, text, sink, nullptr, status);
    }

    EXPECT_TRUE(U_SUCCESS(status)) << u_errorName(status);

    return result;
}

TEST(IcuTest, Version) {
    UVersionInfo version;
    char text[U_MAX_VERSION_STRING_LENGTH];

    EXPECT_STREQ(U_ICU_VERSION, "79.1");

    u_getVersion(version);
    u_versionToString(version, text);

    EXPECT_STREQ(text, "79.1");

    u_getUnicodeVersion(version);
    u_versionToString(version, text);

    EXPECT_STREQ(text, "18.0");
}

TEST(IcuTest, Nfc) {
    EXPECT_EQ(IcuTest_ToNfc("e\u0301"), "\u00E9");
    EXPECT_EQ(IcuTest_ToNfc("o\u030B"), "\u0151");
    EXPECT_EQ(IcuTest_ToNfc("\u212B"), "\u00C5");
    EXPECT_EQ(IcuTest_ToNfc("\u00E9t\u00E9"), "\u00E9t\u00E9");
    EXPECT_EQ(IcuTest_ToNfc(""), "");
}

TEST(IcuTest, Casing) {
    EXPECT_EQ(IcuTest_ToUpper("", "istasyon"), "ISTASYON");
    EXPECT_EQ(IcuTest_ToUpper("tr", "istasyon"), "\u0130STASYON");
    EXPECT_EQ(IcuTest_ToCapital("tr", "istasyon"), "\u0130stasyon");
    EXPECT_EQ(IcuTest_ToUpper("de", "stra\u00DFe"), "STRASSE");
    EXPECT_EQ(IcuTest_ToCapital("nl", "ijsselmeer"), "IJsselmeer");
    EXPECT_EQ(IcuTest_ToCapital("en", "ijsselmeer"), "Ijsselmeer");
    EXPECT_EQ(IcuTest_ToCapital("hu", "\u0151shaj\u00F3k"), "\u0150shaj\u00F3k");
}
