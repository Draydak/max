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

#ifndef RPK_FRAME_HPP
#define RPK_FRAME_HPP

#include <lz4frame.h>

#include <cstddef>
#include <cstdint>

namespace Rpk {

/* Content size from the header of an LZ4 frame, 0 if the header is damaged or lacks the size or the checksum. */
[[nodiscard]] inline size_t GetFrameContentSize(const uint8_t* const frame, const size_t frame_size) {
    LZ4F_dctx* context = nullptr;
    size_t result = 0;

    if (!LZ4F_isError(LZ4F_createDecompressionContext(&context, LZ4F_VERSION))) {
        LZ4F_frameInfo_t info{};
        size_t header_size = frame_size;

        if (!LZ4F_isError(LZ4F_getFrameInfo(context, &info, frame, &header_size)) &&
            info.contentChecksumFlag == LZ4F_contentChecksumEnabled &&
            static_cast<size_t>(info.contentSize) == info.contentSize) {
            result = static_cast<size_t>(info.contentSize);
        }

        LZ4F_freeDecompressionContext(context);
    }

    return result;
}

/* Unpacks a whole LZ4 frame into content_size bytes. Fails on a damaged frame and on a content checksum mismatch. */
[[nodiscard]] inline bool UnpackFrame(const uint8_t* const frame, const size_t frame_size, uint8_t* const content,
                                      const size_t content_size) {
    LZ4F_dctx* context = nullptr;
    bool result = false;

    if (!LZ4F_isError(LZ4F_createDecompressionContext(&context, LZ4F_VERSION))) {
        LZ4F_decompressOptions_t options{};
        size_t frame_offset = 0;
        size_t content_offset = 0;
        size_t hint = 1;
        bool progress = true;

        options.stableDst = 1;

        while (hint != 0 && !LZ4F_isError(hint) && progress) {
            size_t input_size = frame_size - frame_offset;
            size_t output_size = content_size - content_offset;

            hint = LZ4F_decompress(context, content + content_offset, &output_size, frame + frame_offset, &input_size,
                                   &options);

            frame_offset += input_size;
            content_offset += output_size;
            progress = input_size > 0 || output_size > 0;
        }

        result = hint == 0 && frame_offset == frame_size && content_offset == content_size;

        LZ4F_freeDecompressionContext(context);
    }

    return result;
}

}  // namespace Rpk

#endif /* RPK_FRAME_HPP */
