/* Copyright (c) 2023 M.A.X. Port Team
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

#include <SDL3/SDL.h>
#include <gtest/gtest.h>
#include <unicode/udata.h>

#include <cstdio>
#include <cstdlib>
#include <fstream>

/* The ICU data that the build generated, in a 16-byte aligned buffer that lives until the process ends. */
static void* TestMain_LoadIcuData() {
    std::ifstream file(MAX_TESTS_ICU_DATA, std::ios::binary | std::ios::ate);
    void* result = nullptr;

    if (file) {
        const std::streamsize size = file.tellg();
        void* const data = SDL_aligned_alloc(16, static_cast<size_t>(size));

        if (data && file.seekg(0) && file.read(static_cast<char*>(data), size)) {
            result = data;

        } else {
            SDL_aligned_free(data);
        }
    }

    return result;
}

int main(int argc, char **argv) {
    void* const icu_data = TestMain_LoadIcuData();
    UErrorCode status = icu_data ? U_ZERO_ERROR : U_FILE_ACCESS_ERROR;
    int result = EXIT_FAILURE;

    ::testing::InitGoogleTest(&argc, argv);

    udata_setCommonData(icu_data, &status);

    if (U_SUCCESS(status)) {
        result = RUN_ALL_TESTS();

    } else {
        fprintf(stderr, "Failed to load the ICU data %s: %s\n", MAX_TESTS_ICU_DATA, u_errorName(status));
    }

    return result;
}
