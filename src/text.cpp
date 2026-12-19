/* Copyright (c) 2020 M.A.X. Port Team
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

#include "text.hpp"

#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_OUTLINE_H

#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <map>

#include "custom_assets.hpp"
#include "point.hpp"
#include "resource_manager.hpp"
#include "settings.hpp"
#include "sound_manager.hpp"
#include "svga.h"
#include "window_manager.hpp"

#define TEXT_FONT_MANAGER_COUNT 10
#define TEXT_FONT_META(id, height) {(id), (height)}
#define TEXT_DEFAULT_GLYPH {nullptr, 0, 0, 0, 0, 0, 0}
#define TEXT_GLYPH_METRICS_SCALE (64)
#define TEXT_CACHE_ENTRIES (30)

typedef void (*text_font_func)(int32_t);

typedef struct FontMgr {
    int32_t low_font_num;
    int32_t high_font_num;
    text_font_func text_font;
    text_to_buf_func text_to_buf;
    text_height_func text_height;
    text_width_func text_width;
    text_char_width_func text_char_width;
    text_mono_width_func text_mono_width;
    text_spacing_func text_spacing;
    text_size_func text_size;
} FontMgr, *FontMgrPtr;

static void Text_LoadFontTTF(int32_t n, FT_Library library, struct Font& font);
static void Text_SetFontTTF(int32_t font_num);
static int32_t Text_FontExistsTTF(int32_t font_num, FontMgrPtr* mgr);
static void Text_BlitTTF(uint8_t* buf, const char* str, int32_t swidth, int32_t fullw, int32_t color);
static int32_t Text_GetHeightTTF(void);
static int32_t Text_GetWidthTTF(const char* str);
static int32_t Text_GetGlyphWidthTTF(uint32_t glyph);
static int32_t Text_GetMonospaceWidthTTF(const char* str);
static int32_t Text_GetSpacingTTF(void);
static int32_t Text_GetSizeTTF(const char* str);
static bool Text_FitBounds(Rect* output, Rect* bounds1, Rect* bounds2);
static bool Text_IsFitting(Rect* bounds1, Rect* bounds2);
static inline struct FontGlyph& Text_GetGlyph(Uint32 key);
static Uint32* Text_Utf8ToUcs4(const char* str);
static uint32_t Text_GetHash(const char* str);
static Uint32* Text_GetCachedString(const char* str, uint32_t& hash);
static void Text_AddCachedString(Uint32* buffer, uint32_t& hash);

struct FontGlyph {
    uint8_t* buffer;
    uint16_t width;
    uint16_t height;
    int16_t pitch;
    int16_t ulx;
    int16_t uly;
    int16_t advance;
};

struct FontMeta {
    int32_t id;
    int32_t height;
};

struct Font {
    int32_t ascender;
    int32_t max_width;
    int32_t max_height;
    SDL_iconv_t cd;
    std::map<Uint32, struct FontGlyph> glyphs;
};

struct TextCacheEntry {
    uint32_t hash;
    Uint32* buffer;
};

struct TextCache {
    struct TextCacheEntry entries[TEXT_CACHE_ENTRIES];
    int32_t write_index;
};

const struct FontMeta Text_FontMetas[] = {
    TEXT_FONT_META(GNW_TEXT_FONT_0, 10), TEXT_FONT_META(GNW_TEXT_FONT_1, 16), TEXT_FONT_META(GNW_TEXT_FONT_2, 9),
    TEXT_FONT_META(GNW_TEXT_FONT_3, 9),  TEXT_FONT_META(GNW_TEXT_FONT_4, 11), TEXT_FONT_META(GNW_TEXT_FONT_5, 10),
    TEXT_FONT_META(GNW_TEXT_FONT_6, 16), TEXT_FONT_META(GNW_TEXT_FONT_7, 9),  TEXT_FONT_META(GNW_TEXT_FONT_8, 10),
    TEXT_FONT_META(GNW_TEXT_FONT_9, 16),
};

static struct TextCache Text_StringCache;
static struct Font Text_Fonts[GNW_TEXT_FONT_COUNT];
static struct FontMgr Text_FontManagers[TEXT_FONT_MANAGER_COUNT];
static int32_t Text_TotalManagers;
static struct Font* Text_CurrentFont;
static int32_t Text_CurrentFontIndex = -1;

struct NativeFontFace {
    FT_Face face;
    uint8_t* buffer;
    uint32_t size;
    int32_t base_height;
    bool bold;
    bool file_is_bold;
};
static FT_Library Text_NativeLibrary = nullptr;
static NativeFontFace Text_NativeFaces[3] = {};
static SDL_iconv_t Text_NativeIconv = reinterpret_cast<SDL_iconv_t>(-1);
static bool Text_NativeFontsEnabled = true;

text_to_buf_func Text_Blit;
text_height_func Text_GetHeight;
text_width_func Text_GetWidth;
text_char_width_func Text_GetGlyphWidth;
text_mono_width_func Text_GetMonospaceWidth;
text_spacing_func Text_GetSpacing;
text_size_func Text_GetSize;

uint32_t Text_TypeWriter_CharacterTimeMs = 50;
uint32_t Text_TypeWriter_BeepTimeMs = 100;

static bool Text_FilenameLooksBold(const std::string& name) {
    std::string lower;
    lower.reserve(name.size());
    for (unsigned char c : name) {
        lower.push_back(static_cast<char>(std::tolower(c)));
    }
    return lower.find("bold") != std::string::npos || lower.find("bd.") != std::string::npos ||
           lower == "georgiab.ttf" || lower == "verdanab.ttf";
}

static uint8_t* Text_ReadFontBuffer(ResourceID id, uint32_t* out_size, bool want_bold, bool* out_file_is_bold) {
    if (out_size) {
        *out_size = 0;
    }
    if (out_file_is_bold) {
        *out_file_is_bold = false;
    }

    auto read_file_bytes = [&](const std::filesystem::path& path) -> uint8_t* {
        std::error_code ec;
        if (!std::filesystem::exists(path, ec) || !std::filesystem::is_regular_file(path, ec)) {
            return nullptr;
        }
        std::ifstream f(path, std::ios::binary | std::ios::ate);
        if (!f) {
            return nullptr;
        }
        const std::streamsize sz = f.tellg();
        if (sz <= 0 || sz > 64 * 1024 * 1024) {
            return nullptr;
        }
        f.seekg(0, std::ios::beg);
        uint8_t* buf = new (std::nothrow) uint8_t[static_cast<size_t>(sz)];
        if (!buf || !f.read(reinterpret_cast<char*>(buf), sz)) {
            delete[] buf;
            return nullptr;
        }
        if (out_size) {
            *out_size = static_cast<uint32_t>(sz);
        }
        if (out_file_is_bold) {
            *out_file_is_bold = Text_FilenameLooksBold(path.filename().string());
        }
        return buf;
    };

    const std::string& profile = CustomAssets_GetProfile();
    auto settings = ResourceManager_GetSettings();
    const char* setting_key = nullptr;
    if (id == FONT_1) {
        setting_key = "native_font_1";
    } else if (id == FONT_2) {
        setting_key = "native_font_2";
    } else if (id == FONT_5) {
        setting_key = "native_font_5";
    }

    if (settings && setting_key) {
        std::string chosen = settings->GetStringValue(setting_key);
        if (!chosen.empty()) {
            auto try_resolve = [&](const std::string& fname) -> uint8_t* {
                if (!profile.empty() && profile != "original") {
                    if (uint8_t* b = read_file_bytes(ResourceManager_FilePathGameBase / "custom" / profile / "fonts" / fname)) {
                        return b;
                    }
                }
                if (uint8_t* b = read_file_bytes(ResourceManager_FilePathGameBase / "fonts" / fname)) {
                    return b;
                }
#ifdef _WIN32
                if (uint8_t* b = read_file_bytes(std::filesystem::path("C:/Windows/Fonts") / fname)) {
                    return b;
                }
#endif
                return nullptr;
            };
            if (want_bold && !Text_FilenameLooksBold(chosen)) {
                std::string bold_name = chosen;
                const size_t dot = bold_name.rfind('.');
                if (dot != std::string::npos) {
                    const std::string stem = bold_name.substr(0, dot);
                    const std::string ext = bold_name.substr(dot);
                    for (const std::string& cand : {stem + "-Bold" + ext, stem + "bd" + ext, stem + "b" + ext}) {
                        if (uint8_t* b = try_resolve(cand)) {
                            return b;
                        }
                    }
                    if (stem.size() > 8 && stem.substr(stem.size() - 8) == "-Regular") {
                        if (uint8_t* b = try_resolve(stem.substr(0, stem.size() - 8) + "-Bold" + ext)) {
                            return b;
                        }
                    }
                }
            }
            if (uint8_t* b = try_resolve(chosen)) {
                return b;
            }
        }
    }

    if (!profile.empty() && profile != "original") {
        const char* custom_filename = nullptr;
        const char* sys_font_path = nullptr;
        if (id == FONT_1) {
            custom_filename = "FONT1.ttf";
            sys_font_path = "C:/Windows/Fonts/timesbd.ttf";
        } else if (id == FONT_2) {
            custom_filename = "FONT2.ttf";
            sys_font_path = want_bold ? "C:/Windows/Fonts/arialbd.ttf" : "C:/Windows/Fonts/arial.ttf";
        } else if (id == FONT_5) {
            custom_filename = "FONT5.ttf";
            sys_font_path = "C:/Windows/Fonts/timesbd.ttf";
        }
        if ((id == FONT_1 || id == FONT_5) && want_bold) {
            if (uint8_t* buf = read_file_bytes(ResourceManager_FilePathGameBase / "fonts" / "RobotoSlab-Bold.ttf")) {
                return buf;
            }
        }
        if (custom_filename && !(id == FONT_2 && !want_bold)) {
            const auto custom_path = ResourceManager_FilePathGameBase / "custom" / profile / "fonts" / custom_filename;
            if (uint8_t* buf = read_file_bytes(custom_path)) {
                return buf;
            }
        }
        if (id == FONT_1 || id == FONT_5) {
            const auto bundled_slab = ResourceManager_FilePathGameBase / "fonts" /
                                      (want_bold ? "RobotoSlab-Bold.ttf" : "RobotoSlab-Regular.ttf");
            if (uint8_t* buf = read_file_bytes(bundled_slab)) {
                return buf;
            }
        }
#ifdef _WIN32
        if (sys_font_path) {
            if (uint8_t* buf = read_file_bytes(sys_font_path)) {
                return buf;
            }
        }
#endif
    }

    uint32_t res_size = ResourceManager_GetResourceSize(id);
    uint8_t* res_buf = ResourceManager_ReadResource(id);
    if (res_buf && out_size) {
        *out_size = res_size;
    }
    return res_buf;
}

int32_t Text_Init(void) {
    FT_Library Text_Library;
    struct FontMgr manager = {GNW_TEXT_FONT_0,    GNW_TEXT_FONT_9,  Text_SetFontTTF,       Text_BlitTTF,
                              Text_GetHeightTTF,  Text_GetWidthTTF, Text_GetGlyphWidthTTF, Text_GetMonospaceWidthTTF,
                              Text_GetSpacingTTF, Text_GetSizeTTF};

    if (FT_Init_FreeType(&Text_Library)) {
        SDL_Log("%s", _(6a9c));

        return -1;
    }

    memset(&Text_StringCache, 0, sizeof(Text_StringCache));

    int32_t first_font = -1;
    int32_t result;

    Text_TotalManagers = 0;

    for (int32_t i = GNW_TEXT_FONT_0; i < GNW_TEXT_FONT_COUNT; ++i) {
        Text_LoadFontTTF(i, Text_Library, Text_Fonts[i]);

        if (Text_Fonts[i].glyphs.size()) {
            if (first_font == -1) {
                first_font = i;
            }
        }
    }

    if (first_font != -1) {
        result = Text_AddManager(&manager);

        if (result != -1) {
            Text_SetFont(first_font);

            result = 0;
        } else {
            result = -1;
        }
    } else {
        result = -1;
    }

    Text_NativeLibrary = Text_Library;
    Text_NativeIconv = SDL_iconv_open("UCS-4LE", "UTF-8");
    Text_ReloadNativeFonts();

    return result;
}

bool Text_UseNativeFonts(void) { return Text_NativeFontsEnabled; }

void Text_ReloadNativeFonts(void) {
    auto settings = ResourceManager_GetSettings();
    Text_NativeFontsEnabled = settings ? (settings->GetNumericValue("native_fonts") != 0) : true;

    for (int32_t i = 0; i < 3; ++i) {
        if (Text_NativeFaces[i].face) {
            FT_Done_Face(Text_NativeFaces[i].face);
            Text_NativeFaces[i].face = nullptr;
        }
        delete[] Text_NativeFaces[i].buffer;
        Text_NativeFaces[i].buffer = nullptr;
        Text_NativeFaces[i].size = 0;
        Text_NativeFaces[i].bold = false;
        Text_NativeFaces[i].file_is_bold = false;
    }

    if (!Text_NativeLibrary || !Text_NativeFontsEnabled) {
        return;
    }

    const struct {
        ResourceID id;
        int32_t base_height;
        const char* size_key;
        const char* bold_key;
    } native_defs[3] = {
        {FONT_1, 16, "native_font_1_size", "native_font_1_bold"},
        {FONT_2, 8, "native_font_2_size", "native_font_2_bold"},
        {FONT_5, 12, "native_font_5_size", "native_font_5_bold"},
    };
    for (int32_t i = 0; i < 3; ++i) {
        const int32_t size_off = settings ? std::clamp<int32_t>(settings->GetNumericValue(native_defs[i].size_key), -4, 6) : 0;
        const bool want_bold = settings ? (settings->GetNumericValue(native_defs[i].bold_key) != 0) : (i == 1);
        Text_NativeFaces[i].base_height = std::max<int32_t>(6, native_defs[i].base_height + size_off);
        Text_NativeFaces[i].bold = want_bold;
        Text_NativeFaces[i].buffer = Text_ReadFontBuffer(native_defs[i].id, &Text_NativeFaces[i].size, want_bold,
                                                         &Text_NativeFaces[i].file_is_bold);
        if (Text_NativeFaces[i].buffer &&
            FT_New_Memory_Face(Text_NativeLibrary, Text_NativeFaces[i].buffer, Text_NativeFaces[i].size, 0,
                               &Text_NativeFaces[i].face) == FT_Err_Ok) {
            FT_Select_Charmap(Text_NativeFaces[i].face, FT_ENCODING_UNICODE);
        } else {
            Text_NativeFaces[i].face = nullptr;
        }
    }
}

std::vector<std::string> Text_ListAvailableNativeFonts(void) {
    std::vector<std::string> fonts;
    fonts.push_back("");
    auto add_unique = [&](const std::string& name) {
        if (!name.empty() && std::find(fonts.begin(), fonts.end(), name) == fonts.end()) {
            fonts.push_back(name);
        }
    };
    auto scan_dir = [&](const std::filesystem::path& dir) {
        std::error_code ec;
        if (!std::filesystem::exists(dir, ec) || !std::filesystem::is_directory(dir, ec)) {
            return;
        }
        for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
            if (!entry.is_regular_file(ec)) {
                continue;
            }
            const auto ext = entry.path().extension().string();
            if (ext == ".ttf" || ext == ".TTF" || ext == ".otf" || ext == ".OTF") {
                const std::string fname = entry.path().filename().string();
                if (fname == "FONT1.ttf" || fname == "FONT2.ttf" || fname == "FONT5.ttf") {
                    continue;
                }
                add_unique(fname);
            }
        }
    };
    const std::string& profile = CustomAssets_GetProfile();
    if (!profile.empty() && profile != "original") {
        scan_dir(ResourceManager_FilePathGameBase / "custom" / profile / "fonts");
    }
    scan_dir(ResourceManager_FilePathGameBase / "fonts");
#ifdef _WIN32
    static const char* const kCuratedWinFonts[] = {
        "arial.ttf", "arialbd.ttf", "times.ttf", "timesbd.ttf", "georgia.ttf",
        "tahoma.ttf", "verdana.ttf", "consola.ttf",
    };
    std::error_code ec;
    for (const char* wf : kCuratedWinFonts) {
        if (std::filesystem::exists(std::filesystem::path("C:/Windows/Fonts") / wf, ec)) {
            add_unique(wf);
        }
    }
#endif
    return fonts;
}

void Text_Exit(void) {
    for (int32_t i = 0; i < 3; ++i) {
        if (Text_NativeFaces[i].face) {
            FT_Done_Face(Text_NativeFaces[i].face);
            Text_NativeFaces[i].face = nullptr;
        }
        delete[] Text_NativeFaces[i].buffer;
        Text_NativeFaces[i].buffer = nullptr;
        Text_NativeFaces[i].size = 0;
    }
    if (Text_NativeIconv != reinterpret_cast<SDL_iconv_t>(-1)) {
        SDL_iconv_close(Text_NativeIconv);
        Text_NativeIconv = reinterpret_cast<SDL_iconv_t>(-1);
    }
    if (Text_NativeLibrary) {
        FT_Done_FreeType(Text_NativeLibrary);
        Text_NativeLibrary = nullptr;
    }
    for (int32_t i = GNW_TEXT_FONT_0; i < GNW_TEXT_FONT_COUNT; ++i) {
        if (Text_Fonts[i].cd != reinterpret_cast<SDL_iconv_t>(-1)) {
            SDL_iconv_close(Text_Fonts[i].cd);
            Text_Fonts[i].cd = reinterpret_cast<SDL_iconv_t>(-1);
        }

        Text_Fonts[i].glyphs.clear();
    }

    for (auto& entry : Text_StringCache.entries) {
        delete[] entry.buffer;
        entry.buffer = nullptr;
        entry.hash = 0;
    }
}

void Text_LoadFontTTF(int32_t n, FT_Library library, struct Font& font) {
    ResourceID id;
    int32_t pixel_height = Text_FontMetas[n].height;
    int32_t screen_height = Svga_GetScreenHeight();
    if (screen_height <= 0) {
        if (auto settings = ResourceManager_GetSettings()) {
            screen_height = settings->GetNumericValue("window_height");
        }
    }
    if (screen_height < 480) {
        screen_height = 480;
    }
    const double hud_scale = static_cast<double>(screen_height) / 480.0;

    switch (n) {
        case GNW_TEXT_FONT_1: {
            id = FONT_1;
        } break;

        case GNW_TEXT_FONT_2: {
            id = FONT_2;
        } break;

        case GNW_TEXT_FONT_5: {
            id = FONT_5;
        } break;

        case GNW_TEXT_FONT_7: {
            id = FONT_2;
            pixel_height = static_cast<int32_t>(std::lround(static_cast<double>(Text_FontMetas[n].height) * hud_scale));
        } break;

        case GNW_TEXT_FONT_8: {
            id = FONT_5;
            pixel_height = static_cast<int32_t>(std::lround(static_cast<double>(Text_FontMetas[n].height) * hud_scale));
        } break;

        case GNW_TEXT_FONT_9: {
            id = FONT_1;
            pixel_height = static_cast<int32_t>(std::lround(static_cast<double>(Text_FontMetas[n].height) * hud_scale));
        } break;

        default: {
            font.cd = reinterpret_cast<SDL_iconv_t>(-1);

            return;
        } break;
    }

    FT_Face font_face = nullptr;

    font.cd = SDL_iconv_open("UCS-4LE", "UTF-8");

    if (font.cd == reinterpret_cast<SDL_iconv_t>(-1)) {
        font.glyphs.clear();

        return;
    }

    uint32_t file_size = ResourceManager_GetResourceSize(id);
    uint8_t* file_base = ResourceManager_ReadResource(id);

    if (file_base) {
        if (FT_New_Memory_Face(library, file_base, file_size, 0, &font_face) == FT_Err_Ok) {
            if (FT_Set_Pixel_Sizes(font_face, pixel_height, pixel_height) == FT_Err_Ok) {
                FT_Select_Charmap(font_face, FT_ENCODING_UNICODE);

                FT_ULong char_code;
                FT_UInt glyph_index;
                const FT_Size_Metrics* metrics = &font_face->size->metrics;

                font.ascender =
                    (metrics->y_ppem * metrics->ascender) / (metrics->ascender + std::abs(metrics->descender));
                font.max_width = 0;
                font.max_height = metrics->y_ppem;

                char_code = FT_Get_First_Char(font_face, &glyph_index);

                while (glyph_index) {
                    if (FT_Load_Glyph(font_face, glyph_index, FT_LOAD_DEFAULT | FT_LOAD_NO_BITMAP) == FT_Err_Ok) {
                        const FT_GlyphSlot slot = font_face->glyph;
                        struct FontGlyph font_glyph = TEXT_DEFAULT_GLYPH;

                        if (FT_Render_Glyph(slot, FT_RENDER_MODE_MONO) == FT_Err_Ok) {
                            font_glyph.width = slot->metrics.width / TEXT_GLYPH_METRICS_SCALE;
                            font_glyph.height = slot->metrics.height / TEXT_GLYPH_METRICS_SCALE;
                            font_glyph.ulx = slot->metrics.horiBearingX / TEXT_GLYPH_METRICS_SCALE;
                            font_glyph.uly = font.ascender - (slot->metrics.horiBearingY / TEXT_GLYPH_METRICS_SCALE);
                            font_glyph.advance = slot->metrics.horiAdvance / TEXT_GLYPH_METRICS_SCALE;

                            font_glyph.pitch = slot->bitmap.pitch;
                            font_glyph.buffer = new (std::nothrow) uint8_t[slot->bitmap.pitch * slot->bitmap.rows];

                            if (font_glyph.buffer) {
                                buf_to_buf(slot->bitmap.buffer, slot->bitmap.pitch, slot->bitmap.rows,
                                           slot->bitmap.pitch, font_glyph.buffer, slot->bitmap.pitch);
                            }

                            font.max_width = std::max<int32_t>(font.max_width, font_glyph.width);
                            font.max_height = std::max<int32_t>(font.max_height, font_glyph.height);
                        }

                        font.glyphs.insert({char_code, font_glyph});
                    }

                    char_code = FT_Get_Next_Char(font_face, char_code, &glyph_index);
                }

                FT_Done_Face(font_face);

            } else {
                SDL_iconv_close(font.cd);
                font.cd = reinterpret_cast<SDL_iconv_t>(-1);
                FT_Done_Face(font_face);
                font.glyphs.clear();
            }

        } else {
            SDL_iconv_close(font.cd);
            font.cd = reinterpret_cast<SDL_iconv_t>(-1);
            font.glyphs.clear();
        }

        delete[] file_base;

    } else {
        SDL_iconv_close(font.cd);
        font.cd = reinterpret_cast<SDL_iconv_t>(-1);
        font.glyphs.clear();
    }
}

int32_t Text_AddManager(FontMgrPtr mgr) {
    int32_t result;
    FontMgrPtr mgr_temp;

    result = -1;

    if (mgr) {
        if (Text_TotalManagers < TEXT_FONT_MANAGER_COUNT) {
            if (mgr->low_font_num < mgr->high_font_num) {
                int32_t k = mgr->low_font_num;

                while (!Text_FontExistsTTF(k, &mgr_temp)) {
                    k++;
                    if (k > mgr->high_font_num) {
                        memcpy(&Text_FontManagers[Text_TotalManagers], mgr, sizeof(FontMgr));
                        Text_TotalManagers++;
                        result = 0;
                        break;
                    }
                }
            }
        }
    }

    return result;
}

int32_t Text_RemoveManager(int32_t font_num) {
    FontMgrPtr mgr;
    int32_t result = -1;

    if (Text_FontExistsTTF(font_num, &mgr)) {
        int32_t i = 0;

        while (i < Text_TotalManagers &&
               (mgr != &Text_FontManagers[i] || (Text_CurrentFontIndex >= Text_FontManagers[i].low_font_num &&
                                                 Text_CurrentFontIndex <= Text_FontManagers[i].high_font_num))) {
            ++i;
        }

        if (i < Text_TotalManagers - 1) {
            memmove(&Text_FontManagers[i], &Text_FontManagers[i + 1],
                    sizeof(FontMgr) * (Text_TotalManagers - i) - sizeof(FontMgr));
            --Text_TotalManagers;
            result = 0;
        }
    }

    return result;
}

void Text_SetFontTTF(int32_t font_num) {
    if (font_num < GNW_TEXT_FONT_COUNT) {
        if (Text_Fonts[font_num].glyphs.size()) {
            Text_CurrentFont = &Text_Fonts[font_num];
        }
    }
}

int32_t Text_GetFont(void) { return Text_CurrentFontIndex; }

void Text_SetFont(int32_t font_num) {
    FontMgrPtr mgr;

    if (Text_FontExistsTTF(font_num, &mgr)) {
        Text_Blit = mgr->text_to_buf;
        Text_GetHeight = mgr->text_height;
        Text_GetWidth = mgr->text_width;
        Text_GetGlyphWidth = mgr->text_char_width;
        Text_GetMonospaceWidth = mgr->text_mono_width;
        Text_GetSpacing = mgr->text_spacing;
        Text_GetSize = mgr->text_size;

        Text_CurrentFontIndex = font_num;

        mgr->text_font(font_num);
    }
}

int32_t Text_FontExistsTTF(int32_t font_num, FontMgrPtr* mgr) {
    int32_t result;
    int32_t i = 0;

    while (i < Text_TotalManagers &&
           (font_num < Text_FontManagers[i].low_font_num || font_num > Text_FontManagers[i].high_font_num)) {
        ++i;
    }

    if (i < Text_TotalManagers) {
        *mgr = &Text_FontManagers[i];
        result = 1;
    } else {
        result = 0;
    }

    return result;
}

struct FontGlyph& Text_GetGlyph(Uint32 key) {
    if (!Text_CurrentFont->glyphs.contains(key)) {
        struct FontGlyph font_glyph = TEXT_DEFAULT_GLYPH;

        Text_CurrentFont->glyphs.insert({key, font_glyph});
    }

    return Text_CurrentFont->glyphs[key];
}

uint32_t Text_GetHash(const char* str) {
    uint32_t hash = 0;

    for (; *str; ++str) {
        hash += *str;
        hash += (hash << 10);
        hash ^= (hash >> 6);
    }

    hash += (hash << 3);
    hash ^= (hash >> 11);
    hash += (hash << 15);

    return hash;
}

Uint32* Text_GetCachedString(const char* str, uint32_t& hash) {
    hash = Text_GetHash(str);

    for (auto& cache : Text_StringCache.entries) {
        if (cache.hash == hash) {
            return cache.buffer;
        }
    }

    return nullptr;
}

void Text_AddCachedString(Uint32* buffer, uint32_t& hash) {
    ++Text_StringCache.write_index;

    if (Text_StringCache.write_index >= TEXT_CACHE_ENTRIES) {
        Text_StringCache.write_index = 0;
    }

    auto& entry = Text_StringCache.entries[Text_StringCache.write_index];

    delete[] entry.buffer;
    entry.buffer = buffer;
    entry.hash = hash;
}

Uint32* Text_Utf8ToUcs4(const char* str) {
    uint32_t hash;
    Uint32* result = Text_GetCachedString(str, hash);

    if (result) {
        return result;
    }

    if (Text_CurrentFont->cd != reinterpret_cast<SDL_iconv_t>(-1)) {
        size_t src_len = strlen(str) + 1;
        size_t dst_len = src_len;
        Uint32* buffer = new (std::nothrow) Uint32[dst_len];

        if (buffer) {
            const char* src_str = const_cast<char*>(str);
            char* dst_str = reinterpret_cast<char*>(buffer);

            buffer[dst_len - 1] = 0;
            dst_len *= sizeof(Uint32);

            SDL_iconv(Text_CurrentFont->cd, nullptr, nullptr, nullptr, nullptr);

            if (SDL_iconv(Text_CurrentFont->cd, &src_str, &src_len, &dst_str, &dst_len) != SDL_ICONV_ERROR) {
                Text_AddCachedString(buffer, hash);
                result = buffer;

            } else {
                delete[] buffer;
            }
        }
    }

    return result;
}

void Text_BlitTTF(uint8_t* buf, const char* str, int32_t swidth, int32_t fullw, int32_t color) {
    uint8_t* data;
    uint8_t* bstart;
    uint8_t* bnext;

    if (buf && str && str[0] != '\0' && swidth > 0 && !(color & GNW_TEXT_UNDERLINE)) {
        int32_t win_id = 0;
        int32_t sx = 0;
        int32_t sy = 0;
        if (Svga_FindWindowAtBuffer(buf, fullw, &win_id, &sx, &sy) && Svga_UseNativeTextForWindow(win_id, nullptr) &&
            (Svga_IsZoomedWindow(win_id) || !Svga_IsInMainMapRect(sx, sy))) {
            const int32_t box_w = std::max<int32_t>(swidth, std::min<int32_t>(swidth + 4, Text_GetWidth(str) + 2));
            const int32_t box_h = Text_GetHeight() + 2;
            const FontColor fc = {static_cast<uint8_t>(color & 0xFF), COLOR_BLACK, COLOR_BLACK};
            const bool shadow = (color & GNW_TEXT_OUTLINE) != 0;
            if (Text_SetNativeOverlayLine(win_id, Text_GetFont(), str, sx, sy, box_w, box_h, false, fc, shadow)) {
                return;
            }
        }
    }

    bstart = buf;

    if (color & GNW_TEXT_OUTLINE) {
        color &= ~GNW_TEXT_OUTLINE;
        Text_Blit(&buf[fullw + 1], str, swidth, fullw, (color & (~GNW_TEXT_COLOR_MASK)) | Color_RGB2Color(0));
    }

    Uint32* uni_str = Text_Utf8ToUcs4(str);

    if (uni_str) {
        for (Uint32* uni_str_pos = uni_str; *uni_str_pos; ++uni_str_pos) {
            const struct FontGlyph& glyph = Text_GetGlyph(*uni_str_pos);
            const int32_t offset = fullw * glyph.uly + glyph.ulx;

            bnext = &buf[glyph.advance];

            if (glyph.width && glyph.height) {
                if ((intptr_t)(bnext - bstart) > swidth) {
                    break;
                }

                for (int32_t h = 0; h < glyph.height; ++h) {
                    uint8_t mask = 0x80;
                    data = &glyph.buffer[glyph.pitch * h];

                    for (int32_t w = 0; w < glyph.width; ++w, ++buf) {
                        if (!mask) {
                            mask = 0x80;
                            ++data;
                        }

                        if (mask & *data) {
                            buf[offset] = color;
                        }

                        mask >>= 1;
                    }

                    buf += fullw - glyph.width;
                }
            }

            buf = bnext;
        }
    }

    if (color & GNW_TEXT_UNDERLINE) {
        const int32_t width = buf - bstart;
        buf = &bstart[fullw * (Text_GetHeight() - 1)];

        for (int32_t i = 0; i < width; i++) {
            buf[i] = color;
        }
    }
}

int32_t Text_GetHeightTTF(void) { return Text_CurrentFont->max_height; }

int32_t Text_GetWidthTTF(const char* str) {
    int32_t width = 0;
    Uint32* uni_str = Text_Utf8ToUcs4(str);

    if (uni_str) {
        for (Uint32* uni_str_pos = uni_str; *uni_str_pos; ++uni_str_pos) {
            const struct FontGlyph& glyph = Text_GetGlyph(*uni_str_pos);

            width += glyph.advance;
        }
    }

    return width;
}

int32_t Text_GetGlyphWidthTTF(Uint32 glyph) {
    const struct FontGlyph& font_glyph = Text_GetGlyph(glyph);

    return font_glyph.advance;
}

int32_t Text_GetMonospaceWidthTTF(const char* str) {
    int32_t count = 0;
    Uint32* uni_str = Text_Utf8ToUcs4(str);

    if (uni_str) {
        for (Uint32* uni_str_pos = uni_str; *uni_str_pos; ++uni_str_pos) {
            ++count;
        }
    }

    return count * Text_CurrentFont->max_width;
}

int32_t Text_GetSpacingTTF(void) { return 0; }

int32_t Text_GetSizeTTF(const char* str) { return Text_GetWidth(str) * Text_GetHeight(); }

SmartString* Text_SplitText(const char* text, int32_t max_row_count, int32_t width, int32_t* row_count) {
    SmartString string;
    SmartString* string_array;
    bool flag;

    if (max_row_count && text) {
        string_array = nullptr;
        *row_count = 0;
        flag = true;

        do {
            const char* text_copy = text;
            string.Clear();

            for (; *text_copy && *text_copy != ' ' && *text_copy != '\n'; ++text_copy) {
                if (*text_copy != '\r') {
                    string += *text_copy;
                }
            }

            int32_t string_character_count = string.GetLength();
            int32_t string_pixel_count = Text_GetWidth(string.GetCStr());

            if (string_pixel_count > width && string_character_count >= 4 && *row_count < (max_row_count - 1)) {
                int32_t pixels_remaining = width;

                if (!flag) {
                    pixels_remaining -= Text_GetWidth(string_array[*row_count - 1].GetCStr()) + Text_GetGlyphWidth(' ');

                    if (*row_count < (max_row_count - 1)) {
                        int32_t segment_pixels =
                            Text_GetGlyphWidth('-') + Text_GetGlyphWidth(string[0]) + Text_GetGlyphWidth(string[1]);

                        if (pixels_remaining < segment_pixels) {
                            pixels_remaining = width;
                        }
                    }
                }

                pixels_remaining -= Text_GetGlyphWidth('-') + Text_GetWidth(string.GetCStr());

                for (int32_t i = string_character_count - 2; i < string_character_count; ++i) {
                    pixels_remaining += Text_GetGlyphWidth(string[i]);
                }

                string_character_count -= 2;

                while (string_character_count > 1 && pixels_remaining < 0) {
                    --string_character_count;
                    pixels_remaining += Text_GetGlyphWidth(string[string_character_count]);
                }

                if (string_character_count > 1) {
                    text_copy = &text[string_character_count];
                    string[string_character_count] = '-';
                    string[string_character_count + 1] = '\0';
                }
            }

            if (*text_copy == ' ') {
                while (*text_copy == ' ') {
                    ++text_copy;
                }

                if (*text_copy == '\r') {
                    ++text_copy;
                }

                if (*text_copy == '\n') {
                    ++text_copy;
                }
            }

            if (*text == '\r') {
                ++text;
            }

            text = text_copy;

            if (*text == '\n') {
                ++text;
            }

            if ((*row_count < max_row_count) &&
                (flag || (Text_GetWidth(string_array[*row_count - 1].GetCStr()) + Text_GetGlyphWidth(' ') +
                              Text_GetWidth(string.GetCStr()) >
                          width))) {
                SmartString* new_array = new (std::nothrow) SmartString[*row_count + 1];

                for (int32_t i = 0; i < *row_count; ++i) {
                    new_array[i] = string_array[i];
                }

                delete[] string_array;
                string_array = new_array;

                string_array[*row_count] = string;
                ++(*row_count);

            } else {
                string_array[*row_count - 1] += ' ';
                string_array[*row_count - 1] += string;
            }

            flag = *text_copy == '\n';
        } while (*text);

    } else {
        string_array = nullptr;
    }

    return string_array;
}

void Text_TextBox(uint8_t* buffer, uint16_t length, const char* text, int32_t ulx, int32_t uly, int32_t width,
                  int32_t height, int32_t color, bool horizontal_align, bool vertical_align) {
    int32_t font_height = Text_GetHeight();
    int32_t row_count;
    int32_t max_row_count;
    SmartString* string_array;

    if (color & GNW_TEXT_OUTLINE) {
        ++font_height;
    }

    max_row_count = height / font_height;

    if (max_row_count && text) {
        string_array = Text_SplitText(text, max_row_count, width, &row_count);

        const int32_t box_rel_uly = uly;
        const int32_t vcenter_offset = vertical_align ? (((height + 1) - (font_height * row_count)) / 2) : 0;
        if (vertical_align) {
            uly += vcenter_offset;
        }

        max_row_count = row_count;

        int32_t win_id = 0;
        int32_t sx = 0;
        int32_t sy = 0;
        float scale = 1.0f;
        if (Svga_FindWindowAtBuffer(buffer, length, &win_id, &sx, &sy) && Svga_UseNativeTextForWindow(win_id, &scale) &&
            (Svga_IsZoomedWindow(win_id) || !Svga_IsInMainMapRect(sx, sy))) {
            const bool zoomed = Svga_IsZoomedWindow(win_id);
            const float font_scale = zoomed ? scale : static_cast<float>(WindowManager_GetScale());
            const float inv_font_scale = zoomed ? 1.0f : (1.0f / std::max(0.1f, font_scale));
            const int32_t native_uly =
                vertical_align
                    ? (box_rel_uly + (zoomed ? std::max<int32_t>(0, vcenter_offset - 1) : (vcenter_offset + 2)))
                    : uly;
            const int32_t box_w =
                (!horizontal_align && max_row_count == 1)
                    ? std::max<int32_t>(1, std::min<int32_t>(width, Text_GetWidth(string_array[0].GetCStr()) + 4))
                    : width;
            const int32_t pix_w = std::max<int32_t>(1, static_cast<int32_t>(std::lround(box_w * scale)));
            const int32_t pix_h = std::max<int32_t>(1, static_cast<int32_t>(std::lround(height * scale)));
            SDL_Surface* surf = SDL_CreateSurface(pix_w, pix_h, SDL_PIXELFORMAT_RGBA32);
            if (surf) {
                SDL_ClearSurface(surf, 0.0f, 0.0f, 0.0f, 0.0f);
                FontColor fc = {static_cast<uint8_t>(color & 0xFF), COLOR_BLACK, COLOR_BLACK};
                const bool shadow = (color & GNW_TEXT_OUTLINE) != 0;
                for (int32_t r = 0; r < max_row_count; ++r) {
                    const int32_t row_y = std::max<int32_t>(
                        0, static_cast<int32_t>(std::lround((r * font_height + (native_uly - box_rel_uly)) * inv_font_scale)));
                    const int32_t row_w = std::max<int32_t>(1, static_cast<int32_t>(std::lround(box_w * inv_font_scale)));
                    Text_BlitNativeLineToSurface(surf, Text_GetFont(), string_array[r].GetCStr(), font_scale, 0, row_y,
                                                 row_w, horizontal_align, fc, shadow);
                }
                SDL_Texture* tex = Svga_CreateRgbaTextureFromSurface(surf);
                SDL_DestroySurface(surf);
                if (tex) {
                    Svga_SetTextOverlay(win_id, tex, static_cast<float>(sx + ulx), static_cast<float>(sy + box_rel_uly),
                                        static_cast<float>(box_w), static_cast<float>(height));
                    delete[] string_array;
                    return;
                }
            }
        }

        for (row_count = 0; row_count < max_row_count; ++row_count) {
            int32_t string_width;

            if (horizontal_align) {
                string_width = Text_GetWidth(string_array[row_count].GetCStr()) + 1;

                if (string_width > width) {
                    string_width = width;
                }

                string_width = (width - string_width) / 2;
            } else {
                string_width = 0;
            }

            Text_Blit(&buffer[(row_count * font_height + uly) * length + ulx + string_width],
                      string_array[row_count].GetCStr(), width, length, color);
        }

        delete[] string_array;
    }
}

void Text_TextBox(WindowInfo* window, const char* text, int32_t ulx, int32_t uly, int32_t width, int32_t height,
                  bool horizontal_align, bool vertical_align, FontColor color) {
    int32_t font_height = Text_GetHeight() + 1;
    int32_t row_count;
    int32_t max_row_count;
    SmartString* string_array;

    max_row_count = height / font_height;

    if (max_row_count && text) {
        string_array = Text_SplitText(text, max_row_count, width, &row_count);

        const int32_t box_rel_uly = uly;
        if (vertical_align) {
            uly += ((height + 1) - (font_height * row_count)) / 2;
        }

        max_row_count = row_count;

        int32_t win_id = 0;
        int32_t sx = 0;
        int32_t sy = 0;
        float scale = 1.0f;
        if (window && window->id > 0 && Svga_FindWindowAtBuffer(window->buffer, window->width, &win_id, &sx, &sy) &&
            win_id == window->id && Svga_UseNativeTextForWindow(win_id, &scale)) {
            const int32_t box_w =
                (!horizontal_align && max_row_count == 1)
                    ? std::max<int32_t>(1, std::min<int32_t>(width, Text_GetWidth(string_array[0].GetCStr()) + 4))
                    : width;
            const int32_t pix_w = std::max<int32_t>(1, static_cast<int32_t>(std::lround(box_w * scale)));
            const int32_t pix_h = std::max<int32_t>(1, static_cast<int32_t>(std::lround(height * scale)));
            SDL_Surface* surf = SDL_CreateSurface(pix_w, pix_h, SDL_PIXELFORMAT_RGBA32);
            if (surf) {
                SDL_ClearSurface(surf, 0.0f, 0.0f, 0.0f, 0.0f);
                for (int32_t r = 0; r < max_row_count; ++r) {
                    Text_BlitNativeLineToSurface(surf, Text_GetFont(), string_array[r].GetCStr(), scale, 0,
                                                 r * font_height + (uly - box_rel_uly), box_w, horizontal_align, color,
                                                 true);
                }
                SDL_Texture* tex = Svga_CreateRgbaTextureFromSurface(surf);
                SDL_DestroySurface(surf);
                if (tex) {
                    Svga_SetTextOverlay(win_id, tex, static_cast<float>(sx + ulx), static_cast<float>(sy + box_rel_uly),
                                        static_cast<float>(box_w), static_cast<float>(height));
                    delete[] string_array;
                    return;
                }
            }
        }

        for (row_count = 0; row_count < max_row_count; ++row_count) {
            Text_TextLine(window, string_array[row_count].GetCStr(), ulx, row_count * font_height + uly, width,
                          horizontal_align, color);
        }

        delete[] string_array;
    }
}

void Text_TextLine(WindowInfo* window, const char* str, int32_t ulx, int32_t uly, int32_t swidth, bool horizontal_align,
                   FontColor color) {
    if (window && window->id > 0 && Svga_UseNativeTextForWindow(window->id, nullptr) && str && str[0] != '\0') {
        int32_t win_id = 0;
        int32_t sx = 0;
        int32_t sy = 0;
        if (Svga_FindWindowAtBuffer(window->buffer, window->width, &win_id, &sx, &sy) && win_id == window->id) {
            const int32_t text_height = Text_GetHeight() + 2;
            const int32_t box_w = std::max<int32_t>(swidth, Text_GetWidth(str) + 2);
            if (Text_SetNativeOverlayLine(win_id, Text_GetFont(), str, sx + ulx, sy + uly, box_w, text_height,
                                          horizontal_align, color, true)) {
                return;
            }
        }
    }

    const int32_t text_width = Text_GetWidth(str) + 1;
    const int32_t text_height = Text_GetHeight() + 1;

    if (horizontal_align) {
        int32_t spacing = (swidth - text_width) / 2;

        if (spacing > 0) {
            ulx += spacing;
        }
    }

    const int32_t buffer_size = text_width * text_height;
    uint8_t* buffer = new (std::nothrow) uint8_t[buffer_size];
    memset(buffer, Color_RGB2Color(0), buffer_size);

    Text_Blit(buffer, str, swidth, text_width, color.base);

    for (int32_t y = text_height - 2; y >= 0; --y) {
        for (int32_t x = 0; x < text_width; ++x) {
            if (buffer[text_width * y + x] == color.base) {
                if (buffer[text_width * (y + 1) + x + 1] == color.base) {
                    buffer[text_width * (y + 1) + x + 1] = color.outline;

                } else {
                    buffer[text_width * (y + 1) + x + 1] = color.shadow;
                }
            }
        }
    }

    trans_buf_to_buf(buffer, text_width, text_height, text_width, &window->buffer[ulx + window->width * uly],
                     window->width);

    delete[] buffer;
}

void Text_TypeWriter_TextBox(WindowInfo* window, const char* text, int32_t ulx, int32_t uly, int32_t width,
                             int32_t alignment) {
    int32_t width_text;
    int32_t text_position;
    uint64_t initial_time_stamp;
    uint64_t time_stamp;
    char character[2];

    width_text = Text_GetWidth(text);

    if (alignment == 1 && width_text < width) {
        ulx += width - width_text;
    } else if (alignment == 2 && width_text < width) {
        ulx += (width - width_text) / 2;
    }

    text_position = 0;
    character[1] = '\0';
    initial_time_stamp = timer_get();
    time_stamp = timer_get();

    if (Text_TypeWriter_CharacterTimeMs > 0) {
        ResourceManager_GetSoundManager().PlaySfx(MBUTT0);
    }

    while (text[text_position] && width > 0) {
        Rect bounds;
        int32_t character_width;

        character[0] = text[text_position];
        Text_TextLine(window, character, ulx, uly, width, false, Fonts_BrightSilverColor);

        character_width = Text_GetWidth(character);
        width -= character_width;

        bounds.ulx = ulx;
        bounds.uly = uly;
        bounds.lrx = ulx + character_width;
        bounds.lry = uly + Text_GetHeight();

        ulx += character_width;
        ++text_position;

        win_draw_rect(window->id, &bounds);

        if (Text_TypeWriter_CharacterTimeMs > 0) {
            if (timer_elapsed_time(time_stamp) >= Text_TypeWriter_BeepTimeMs) {
                ResourceManager_GetSoundManager().PlaySfx(MBUTT0);
                time_stamp = timer_get();
            }

            for (;;) {
                if (timer_elapsed_time(initial_time_stamp) >= (Text_TypeWriter_CharacterTimeMs * text_position)) {
                    break;
                }

                if (get_input() != -1) {
                    Text_TypeWriter_CharacterTimeMs = 0;
                }
            }
        }
    }
}

void Text_TypeWriter_TextBoxMultiLineWrapText(WindowInfo* window, const char* text, int32_t ulx, int32_t uly,
                                              int32_t width, int32_t height, int32_t alignment) {
    int32_t font_height;
    int32_t max_row_count;
    int32_t row_count;
    SmartString* strings;

    font_height = Text_GetHeight() + 1;
    max_row_count = height / font_height;

    if (max_row_count && text) {
        strings = Text_SplitText(text, max_row_count, width, &row_count);

        uly += (height + 1 - row_count * font_height) / 2;

        for (int32_t i = 0; i < row_count; ++i) {
            Text_TypeWriter_TextBox(window, strings[i].GetCStr(), ulx, uly + i * font_height, width, alignment);
        }

        delete[] strings;
    }
}

bool Text_FitBounds(Rect* output, Rect* bounds1, Rect* bounds2) {
    if (bounds1->ulx <= bounds2->ulx) {
        output->ulx = bounds2->ulx;

    } else {
        output->ulx = bounds1->ulx;
    }
    if (bounds1->uly <= bounds2->uly) {
        output->uly = bounds2->uly;

    } else {
        output->uly = bounds1->uly;
    }

    if (bounds1->lrx >= bounds2->lrx) {
        output->lrx = bounds2->lrx;

    } else {
        output->lrx = bounds1->lrx;
    }

    if (bounds1->lry >= bounds2->lry) {
        output->lry = bounds2->lry;

    } else {
        output->lry = bounds1->lry;
    }

    return output->lrx > output->ulx && output->lry > output->uly;
}

bool Text_IsFitting(Rect* bounds1, Rect* bounds2) {
    return bounds1->ulx <= bounds2->ulx && bounds1->lrx >= bounds2->lrx && bounds1->uly <= bounds2->uly &&
           bounds1->lry >= bounds2->lry;
}

void Text_AutofitTextBox(uint8_t* buffer, uint16_t pitch, const char* text, Rect* text_area, Rect* draw_area,
                         int32_t color, bool horizontal_align) {
    Rect render_area;

    if (Text_FitBounds(&render_area, text_area, draw_area)) {
        if (Text_IsFitting(&render_area, text_area)) {
            Text_TextBox(buffer, pitch, text, text_area->ulx, text_area->uly, text_area->lrx - text_area->ulx,
                         text_area->lry - text_area->uly, color, horizontal_align);

        } else {
            int32_t render_width;
            int32_t render_height;
            int32_t text_width;
            int32_t text_height;
            uint8_t* text_buffer;
            uint8_t* target_buffer;

            render_width = render_area.lrx - render_area.ulx;
            render_height = render_area.lry - render_area.uly;
            text_width = text_area->lrx - text_area->ulx;
            text_height = text_area->lry - text_area->uly;

            text_buffer = new (std::nothrow) uint8_t[text_width * text_height];
            buffer = &buffer[pitch * render_area.uly + render_area.ulx];
            target_buffer =
                &text_buffer[(render_area.uly - text_area->uly) * text_width + (render_area.ulx - text_area->ulx)];

            buf_to_buf(buffer, render_width, render_height, pitch, target_buffer, text_width);

            Text_TextBox(text_buffer, text_width, text, 0, 0, text_width, text_height, color, horizontal_align);

            buf_to_buf(target_buffer, render_width, render_height, text_width, buffer, pitch);

            delete[] text_buffer;
        }
    }
}

size_t Text_AppendUtf8(char* const dst, const char* const src, const size_t dst_bytes) noexcept {
    SDL_assert(dst);
    SDL_assert(src);

    if (!dst || !src || dst_bytes == 0) {
        return 0;
    }

    const size_t length = SDL_strnlen(dst, dst_bytes);

    if (length + 1 >= dst_bytes) {
        return length;
    }

    return length + SDL_utf8strlcpy(&dst[length], src, dst_bytes - length);
}

bool Text_BlitNativeLineToSurface(SDL_Surface* surface, int32_t font_num, const char* str, float pixel_scale,
                                  int32_t logical_ulx, int32_t logical_uly, int32_t logical_swidth,
                                  bool horizontal_align, FontColor color, bool drop_shadow, bool right_align) {
    if (!surface || !str || str[0] == '\0' || pixel_scale <= 0.0f) {
        return false;
    }

    int32_t face_idx = 2;  // FONT_5 default
    if (font_num == GNW_TEXT_FONT_1 || font_num == GNW_TEXT_FONT_9) {
        face_idx = 0;  // FONT_1
    } else if (font_num == GNW_TEXT_FONT_2 || font_num == GNW_TEXT_FONT_7) {
        face_idx = 1;  // FONT_2
    }

    FT_Face face = Text_NativeFaces[face_idx].face;
    if (!face || Text_NativeIconv == reinterpret_cast<SDL_iconv_t>(-1)) {
        return false;
    }

    const uint32_t pixel_height =
        std::max<uint32_t>(6u, static_cast<uint32_t>(std::lround(Text_NativeFaces[face_idx].base_height * pixel_scale)));
    if (FT_Set_Pixel_Sizes(face, 0, pixel_height) != FT_Err_Ok) {
        return false;
    }

    const size_t utf8_len = std::strlen(str);
    std::vector<Uint32> ucs4(utf8_len + 1, 0);
    {
        const char* in_buf = str;
        size_t in_bytes = utf8_len;
        char* out_buf = reinterpret_cast<char*>(ucs4.data());
        size_t out_bytes = utf8_len * sizeof(Uint32);
        if (SDL_iconv(Text_NativeIconv, &in_buf, &in_bytes, &out_buf, &out_bytes) == static_cast<size_t>(-1)) {
            return false;
        }
    }

    // Measure total pixel advance
    int32_t total_advance = 0;
    for (size_t i = 0; ucs4[i] != 0; ++i) {
        const FT_UInt gi = FT_Get_Char_Index(face, ucs4[i]);
        if (FT_Load_Glyph(face, gi, FT_LOAD_DEFAULT | FT_LOAD_NO_BITMAP) == FT_Err_Ok) {
            total_advance += static_cast<int32_t>(face->glyph->metrics.horiAdvance >> 6);
        }
    }

    const FT_Size_Metrics* metrics = &face->size->metrics;
    const int32_t ascender =
        (metrics->y_ppem * metrics->ascender) / std::max<int32_t>(1, metrics->ascender + std::abs(metrics->descender));

    int32_t pen_x = static_cast<int32_t>(std::lround(logical_ulx * pixel_scale));
    const int32_t box_w_px = static_cast<int32_t>(std::lround(logical_swidth * pixel_scale));
    if (right_align && box_w_px > total_advance) {
        pen_x += (box_w_px - total_advance);
    } else if (horizontal_align && box_w_px > total_advance) {
        pen_x += (box_w_px - total_advance) / 2;
    }
    const int32_t base_y = static_cast<int32_t>(std::lround(logical_uly * pixel_scale)) + ascender;

    uint8_t fg_r = 255, fg_g = 255, fg_b = 255;
    Svga_GetPaletteColorRgb(color.base, &fg_r, &fg_g, &fg_b);
    uint8_t sh_r = 0, sh_g = 0, sh_b = 0;
    Svga_GetPaletteColorRgb(color.shadow, &sh_r, &sh_g, &sh_b);

    const int32_t shadow_off = drop_shadow ? std::max<int32_t>(1, static_cast<int32_t>(std::lround(pixel_scale))) : 0;

    auto blend_pixel = [&](int32_t px, int32_t py, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
        if (a == 0 || px < 0 || py < 0 || px >= surface->w || py >= surface->h) {
            return;
        }
        uint8_t* dst =
            static_cast<uint8_t*>(surface->pixels) + static_cast<size_t>(py) * surface->pitch + static_cast<size_t>(px) * 4;
        const float sa = static_cast<float>(a) / 255.0f;
        const float da = static_cast<float>(dst[3]) / 255.0f;
        const float out_a = sa + da * (1.0f - sa);
        if (out_a > 0.0f) {
            dst[0] = static_cast<uint8_t>(std::clamp((r * sa + dst[0] * da * (1.0f - sa)) / out_a, 0.0f, 255.0f));
            dst[1] = static_cast<uint8_t>(std::clamp((g * sa + dst[1] * da * (1.0f - sa)) / out_a, 0.0f, 255.0f));
            dst[2] = static_cast<uint8_t>(std::clamp((b * sa + dst[2] * da * (1.0f - sa)) / out_a, 0.0f, 255.0f));
            dst[3] = static_cast<uint8_t>(std::clamp(out_a * 255.0f, 0.0f, 255.0f));
        }
    };

    if (drop_shadow) {
        int32_t sx = pen_x;
        for (size_t i = 0; ucs4[i] != 0; ++i) {
            const FT_UInt gi = FT_Get_Char_Index(face, ucs4[i]);
            if (FT_Load_Glyph(face, gi, FT_LOAD_DEFAULT | FT_LOAD_NO_BITMAP) == FT_Err_Ok) {
                if (Text_NativeFaces[face_idx].bold && !Text_NativeFaces[face_idx].file_is_bold &&
                    face->glyph->format == FT_GLYPH_FORMAT_OUTLINE) {
                    FT_Outline_Embolden(&face->glyph->outline, 32);
                }
                if (FT_Render_Glyph(face->glyph, FT_RENDER_MODE_NORMAL) == FT_Err_Ok) {
                const FT_GlyphSlot slot = face->glyph;
                const int32_t gx = sx + slot->bitmap_left + shadow_off;
                const int32_t gy = base_y - slot->bitmap_top + shadow_off;
                for (uint32_t row = 0; row < slot->bitmap.rows; ++row) {
                    const uint8_t* src = slot->bitmap.buffer + row * slot->bitmap.pitch;
                    for (uint32_t col = 0; col < slot->bitmap.width; ++col) {
                        blend_pixel(gx + static_cast<int32_t>(col), gy + static_cast<int32_t>(row), sh_r, sh_g, sh_b,
                                    src[col]);
                    }
                }
                sx += static_cast<int32_t>(slot->metrics.horiAdvance >> 6);
                }
            }
        }
    }

    int32_t fx = pen_x;
    for (size_t i = 0; ucs4[i] != 0; ++i) {
        const FT_UInt gi = FT_Get_Char_Index(face, ucs4[i]);
        if (FT_Load_Glyph(face, gi, FT_LOAD_DEFAULT | FT_LOAD_NO_BITMAP) == FT_Err_Ok) {
            if (Text_NativeFaces[face_idx].bold && !Text_NativeFaces[face_idx].file_is_bold &&
                face->glyph->format == FT_GLYPH_FORMAT_OUTLINE) {
                FT_Outline_Embolden(&face->glyph->outline, 32);
            }
            if (FT_Render_Glyph(face->glyph, FT_RENDER_MODE_NORMAL) == FT_Err_Ok) {
                const FT_GlyphSlot slot = face->glyph;
                const int32_t gx = fx + slot->bitmap_left;
                const int32_t gy = base_y - slot->bitmap_top;
                for (uint32_t row = 0; row < slot->bitmap.rows; ++row) {
                    const uint8_t* src = slot->bitmap.buffer + row * slot->bitmap.pitch;
                    for (uint32_t col = 0; col < slot->bitmap.width; ++col) {
                        blend_pixel(gx + static_cast<int32_t>(col), gy + static_cast<int32_t>(row), fg_r, fg_g, fg_b,
                                    src[col]);
                    }
                }
                fx += static_cast<int32_t>(slot->metrics.horiAdvance >> 6);
            }
        }
    }

    return true;
}

bool Text_SetNativeOverlayLine(int32_t win_id, int32_t font_num, const char* str, int32_t screen_x, int32_t screen_y,
                               int32_t logical_w, int32_t logical_h, bool horizontal_align, FontColor color,
                               bool drop_shadow, bool right_align) {
    if (win_id <= 0 || !str || str[0] == '\0' || logical_w <= 0 || logical_h <= 0) {
        return false;
    }

    float scale = 1.0f;
    if (!Svga_UseNativeTextForWindow(win_id, &scale)) {
        return false;
    }
    const bool zoomed = Svga_IsZoomedWindow(win_id);
    const float font_scale = zoomed ? scale : static_cast<float>(WindowManager_GetScale());
    const float inv_font_scale = zoomed ? 1.0f : (1.0f / std::max(0.1f, font_scale));
    const int32_t pix_w = std::max<int32_t>(1, static_cast<int32_t>(std::lround(logical_w * scale)));
    const int32_t pix_h = std::max<int32_t>(1, static_cast<int32_t>(std::lround(logical_h * scale)));
    SDL_Surface* surf = SDL_CreateSurface(pix_w, pix_h, SDL_PIXELFORMAT_RGBA32);
    if (!surf) {
        return false;
    }

    SDL_ClearSurface(surf, 0.0f, 0.0f, 0.0f, 0.0f);
    const int32_t blit_w = std::max<int32_t>(1, static_cast<int32_t>(std::lround(logical_w * inv_font_scale)));
    if (!Text_BlitNativeLineToSurface(surf, font_num, str, font_scale, 0, 0, blit_w, horizontal_align, color,
                                      drop_shadow, right_align)) {
        SDL_DestroySurface(surf);
        return false;
    }

    SDL_Texture* tex = Svga_CreateRgbaTextureFromSurface(surf);
    SDL_DestroySurface(surf);
    if (!tex) {
        return false;
    }

    Svga_SetTextOverlay(win_id, tex, static_cast<float>(screen_x), static_cast<float>(screen_y),
                        static_cast<float>(logical_w), static_cast<float>(logical_h));
    return true;
}
