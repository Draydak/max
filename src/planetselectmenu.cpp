/* Copyright (c) 2021 M.A.X. Port Team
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

#include "planetselectmenu.hpp"

#include <algorithm>
#include <vector>

#include "custom_assets.hpp"
#include "helpmenu.hpp"
#include "menu.hpp"
#include "randomizer.hpp"
#include "resource_manager.hpp"
#include "settings.hpp"
#include "svga.h"
#include "window_manager.hpp"

void PlanetSelectMenu::ButtonInit(int32_t index) {
    struct PlanetSelectMenuControlItem* control = &planet_select_menu_controls[index];

    Text_SetFont(GNW_TEXT_FONT_1);

    if (control->image_id == INVALID_ID) {
        buttons[index] = new (std::nothrow) Button(
            WindowManager_ScaleUlx(window, control->bounds.ulx), WindowManager_ScaleUly(window, control->bounds.uly),
            control->bounds.lrx - control->bounds.ulx, control->bounds.lry - control->bounds.uly);
    } else {
        buttons[index] = new (std::nothrow) Button(control->image_id, static_cast<ResourceID>(control->image_id + 1),
                                                   WindowManager_ScaleUlx(window, control->bounds.ulx),
                                                   WindowManager_ScaleUly(window, control->bounds.uly));

        if (control->label) {
            buttons[index]->SetCaption(control->label);
        }
    }

    buttons[index]->SetFlags(0);
    buttons[index]->SetRValue(1000 + index);
    buttons[index]->SetPValue(GNW_INPUT_PRESS + index);
    buttons[index]->SetSfx(control->sfx);
    buttons[index]->RegisterButton(window->id);

    menu_item[index].r_value = 1000 + index;
    menu_item[index].event_code = control->event_code;
    menu_item[index].event_handler = control->event_handler;
}

void PlanetSelectMenu::DrawMaps(int32_t draw_to_screen) {
    int32_t world_first;
    int32_t world_last;
    uint8_t* buffer_position;

    world_first = (world / 6) * 6;
    world_last = world_first + 6;

    menu_item_index = 0;
    Svga_ClearPanelOverlays();

    for (int32_t i = world_first; i < world_last; ++i) {
        process_bk();

        const int32_t slot = i % PLANET_SELECT_MENU_MAP_SLOT_COUNT;
        if (minimap_textures[slot]) {
            SDL_DestroyTexture(minimap_textures[slot]);
            minimap_textures[slot] = nullptr;
        }

        minimap_bg_images[slot]->Write(window);

        const Rect* const bounds = &planet_select_menu_controls[menu_item_index].bounds;
        bool loaded = false;

        minimap_textures[slot] = Menu_CreatePlanetMinimapTexture(i);
        if (minimap_textures[slot]) {
            float tex_w = 0.0f;
            float tex_h = 0.0f;
            if (SDL_GetTextureSize(minimap_textures[slot], &tex_w, &tex_h) && tex_w > 0.0f && tex_h > 0.0f) {
                Svga_SetPanelOverlay(3 + slot, minimap_textures[slot], 0.0f, 0.0f, tex_w, tex_h,
                                     static_cast<float>(WindowManager_ScaleUlx(window, bounds->ulx)),
                                     static_cast<float>(WindowManager_ScaleUly(window, bounds->uly)), 112.0f, 112.0f,
                                     false);
                loaded = true;
            }
        }

        if (!loaded) {
            buffer_position = &window->buffer[WindowManager_ScaleOffset(window, bounds->ulx, bounds->uly)];
            loaded = Menu_LoadPlanetMinimap(i, buffer_position, window->width) != 0;
        }

        if (loaded) {
            ++menu_item_index;

            if (draw_to_screen) {
                Rect refresh_bounds = {WindowManager_ScaleUlx(window, bounds->ulx),
                                       WindowManager_ScaleUly(window, bounds->uly),
                                       WindowManager_ScaleLrx(window, bounds->ulx, bounds->lrx),
                                       WindowManager_ScaleLry(window, bounds->uly, bounds->lry)};

                win_draw_rect(window->id, &refresh_bounds);
            }
        }
    }

    const ResourceID world_res = static_cast<ResourceID>(SNOW_PIC + world / 6);
    uint8_t* world_resource = ResourceManager_ReadResource(world_res);
    struct ImageBigHeader* world_image = reinterpret_cast<struct ImageBigHeader*>(world_resource);
    int32_t ulx = world_image->ulx;
    int32_t uly = world_image->uly;
    int32_t world_w = world_image->width;
    int32_t world_h = world_image->height;
    delete[] world_resource;

    WindowManager_LoadBigImage(world_res, window, window->width, false, false, WindowManager_ScaleUlx(window, ulx),
                               WindowManager_ScaleUly(window, uly), false);

    if (SDL_Texture* world_tex = CustomAssets_GetTexture(world_res)) {
        float tex_w = 0.0f;
        float tex_h = 0.0f;
        if (SDL_GetTextureSize(world_tex, &tex_w, &tex_h) && tex_w > 0.0f && tex_h > 0.0f) {
            Svga_SetPanelOverlay(0, world_tex, 0.0f, 0.0f, tex_w, tex_h,
                                 static_cast<float>(WindowManager_ScaleUlx(window, ulx)),
                                 static_cast<float>(WindowManager_ScaleUly(window, uly)), static_cast<float>(world_w),
                                 static_cast<float>(world_h), true);
        }
    }

    if (!image3) {
        image3 = new (std::nothrow)
            Image(WindowManager_ScaleUlx(window, planet_select_menu_planet_description.bounds.ulx),
                  WindowManager_ScaleUly(window, planet_select_menu_planet_description.bounds.uly),
                  planet_select_menu_planet_description.bounds.lrx - planet_select_menu_planet_description.bounds.ulx,
                  planet_select_menu_planet_description.bounds.lry - planet_select_menu_planet_description.bounds.uly);
        image3->Copy(window);
    }
}

void PlanetSelectMenu::DrawTexts() {
    Rect* bounds;

    const char* menu_planet_descriptions[] = {_(1471), _(c336), _(f40f), _(6c6c), _(8d9a), _(cb1d), _(5195), _(012c),
                                              _(323e), _(57a1), _(6da3), _(708f), _(6903), _(4d80), _(ae4e), _(d0a4),
                                              _(fdd7), _(0ac0), _(5f4b), _(8475), _(cffe), _(7842), _(dfdd), _(6517)};

    const char* menu_planet_names[] = {_(e43b), _(f588), _(c78b), _(895d), _(5f5f), _(e7b2), _(f3fe), _(8524),
                                       _(4bb8), _(f408), _(0935), _(7303), _(94ef), _(c46c), _(48ac), _(275a),
                                       _(ea47), _(fcf0), _(6426), _(7ea8), _(386d), _(41e5), _(bbcb), _(ba99)};

    Text_SetFont(GNW_TEXT_FONT_5);

    menu_draw_menu_title(window, &planet_select_menu_screen_title, COLOR_GREEN, true);

    if (!image1) {
        image1 = new (std::nothrow)
            Image(WindowManager_ScaleUlx(window, planet_select_menu_planet_name.bounds.ulx),
                  WindowManager_ScaleUly(window, planet_select_menu_planet_name.bounds.uly),
                  planet_select_menu_planet_name.bounds.lrx - planet_select_menu_planet_name.bounds.ulx + 1,
                  planet_select_menu_planet_name.bounds.lry - planet_select_menu_planet_name.bounds.uly + 1);
        image1->Copy(window);
    }

    image1->Write(window);
    planet_select_menu_planet_name.title = menu_planet_names[world];
    menu_draw_menu_title(window, &planet_select_menu_planet_name, COLOR_GREEN, true);

    image3->Write(window);
    planet_select_menu_planet_description.title = menu_planet_descriptions[world];
    menu_draw_menu_title(window, &planet_select_menu_planet_description, COLOR_GREEN);

    for (int32_t i = 0; i < PLANET_SELECT_MENU_ITEM_COUNT; ++i) {
        buttons[i]->Enable();
    }

    if (image2) {
        image2->Write(window);

        delete image2;
        image2 = nullptr;
    }

    bounds = &planet_select_menu_controls[world % 6].bounds;

    image2 = new (std::nothrow)
        Image(WindowManager_ScaleUlx(window, bounds->ulx), WindowManager_ScaleUly(window, bounds->uly),
              bounds->lrx - bounds->ulx + 1, bounds->lry - bounds->uly + 1);
    image2->Copy(window);

    draw_box(window->buffer, window->width, WindowManager_ScaleUlx(window, bounds->ulx),
             WindowManager_ScaleUly(window, bounds->uly), WindowManager_ScaleUlx(window, bounds->lrx),
             WindowManager_ScaleUly(window, bounds->lry), COLOR_RED);
    draw_box(window->buffer, window->width, WindowManager_ScaleUlx(window, bounds->ulx + 1),
             WindowManager_ScaleUly(window, bounds->uly + 1), WindowManager_ScaleUlx(window, bounds->lrx - 1),
             WindowManager_ScaleUly(window, bounds->lry - 1), COLOR_RED);
    win_draw(window->id);
}

void PlanetSelectMenu::AnimateWorldChange(int32_t world1, int32_t world2, bool direction) {
    ResourceID resource;
    uint8_t* world1_image;
    uint8_t* world2_image;
    uint8_t* stars_image;
    uint8_t* window_buffer;

    resource = static_cast<ResourceID>(SNOW_PIC + (world1 / 6));
    world1_image = ResourceManager_ReadResource(resource);

    resource = static_cast<ResourceID>(SNOW_PIC + (world2 / 6));
    world2_image = ResourceManager_ReadResource(resource);

    stars_image = ResourceManager_ReadResource(STAR_PIC);

    if (world1_image && world2_image && stars_image) {
        struct ImageBigHeader* image1_header = reinterpret_cast<struct ImageBigHeader*>(world1_image);
        struct ImageBigHeader* image2_header = reinterpret_cast<struct ImageBigHeader*>(world2_image);
        struct ImageBigHeader* image3_header = reinterpret_cast<struct ImageBigHeader*>(stars_image);
        int32_t width;
        int32_t height;
        Rect bounds;
        uint8_t* buffer_position;
        uint64_t time_stamp;
        int32_t offset;

        width = image1_header->width;
        height = image1_header->height;

        window_buffer = new (std::nothrow) uint8_t[width * height * 3];

        if (direction) {
            WindowManager_DecodeBigImage(image1_header, window_buffer, false, false, width * 3);
            WindowManager_DecodeBigImage(image3_header, &window_buffer[width], false, false, width * 3);
            WindowManager_DecodeBigImage(image2_header, &window_buffer[width * 2], false, false, width * 3);

        } else {
            WindowManager_DecodeBigImage(image1_header, &window_buffer[width * 2], false, false, width * 3);
            WindowManager_DecodeBigImage(image3_header, &window_buffer[width], false, false, width * 3);
            WindowManager_DecodeBigImage(image2_header, window_buffer, false, false, width * 3);
        }

        bounds.ulx = WindowManager_ScaleUlx(window, image1_header->ulx);
        bounds.uly = WindowManager_ScaleUly(window, image1_header->uly);
        bounds.lrx = WindowManager_ScaleLrx(window, image1_header->ulx, image1_header->ulx + image1_header->width);
        bounds.lry = WindowManager_ScaleLry(window, image1_header->uly, image1_header->uly + image1_header->height);

        buffer_position = &window->buffer[bounds.uly * window->width + bounds.ulx];

        const ResourceID res1 = static_cast<ResourceID>(SNOW_PIC + (world1 / 6));
        const ResourceID res2 = static_cast<ResourceID>(SNOW_PIC + (world2 / 6));
        auto ensure_panel_tex = [](ResourceID res, const struct ImageBigHeader* hdr) -> SDL_Texture* {
            SDL_Texture* tex = CustomAssets_GetTexture(res);
            if (!tex && hdr) {
                std::vector<uint8_t> tmp;
                if (CustomAssets_LoadBigImage(res, hdr, tmp)) {
                    tex = CustomAssets_GetTexture(res);
                }
            }
            return tex;
        };

        SDL_Texture* strip_texs[3] = {
            direction ? ensure_panel_tex(res1, image1_header) : ensure_panel_tex(res2, image2_header),
            ensure_panel_tex(STAR_PIC, image3_header),
            direction ? ensure_panel_tex(res2, image2_header) : ensure_panel_tex(res1, image1_header),
        };
        float strip_tw[3] = {};
        float strip_th[3] = {};
        for (int32_t p = 0; p < 3; ++p) {
            if (strip_texs[p]) {
                SDL_GetTextureSize(strip_texs[p], &strip_tw[p], &strip_th[p]);
            }
        }

        for (int32_t i = 1; i <= 16; ++i) {
            time_stamp = timer_get();

            if (direction) {
                offset = (width / 8) * i;

            } else {
                offset = (width / 8) * (16 - i);
            }

            buf_to_buf(&window_buffer[offset], width, height, width * 3, buffer_position, window->width);
            for (int32_t p = 0; p < 3; ++p) {
                const int32_t vis_x0 = std::max<int32_t>(p * width, offset);
                const int32_t vis_x1 = std::min<int32_t>((p + 1) * width, offset + width);
                if (strip_texs[p] && vis_x0 < vis_x1 && strip_tw[p] > 0.0f && strip_th[p] > 0.0f) {
                    const float frac0 = static_cast<float>(vis_x0 - p * width) / static_cast<float>(width);
                    const float frac1 = static_cast<float>(vis_x1 - p * width) / static_cast<float>(width);
                    Svga_SetPanelOverlay(p, strip_texs[p], frac0 * strip_tw[p], 0.0f, (frac1 - frac0) * strip_tw[p],
                                         strip_th[p], static_cast<float>(bounds.ulx + (vis_x0 - offset)),
                                         static_cast<float>(bounds.uly), static_cast<float>(vis_x1 - vis_x0),
                                         static_cast<float>(height), true);
                } else {
                    Svga_SetPanelOverlay(p, nullptr, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, true);
                }
            }
            win_draw_rect(window->id, &bounds);
            process_bk();

            while (timer_get() - time_stamp < TIMER_FPS_TO_MS(24)) {
                SDL_Delay(1);
            }
        }

        for (int32_t p = 0; p < 3; ++p) {
            Svga_SetPanelOverlay(p, nullptr, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, true);
        }
        delete[] window_buffer;
    }

    delete[] world1_image;
    delete[] world2_image;
    delete[] stars_image;
}

void PlanetSelectMenu::Init() {
    window = WindowManager_GetWindow(WINDOW_MAIN_WINDOW);

    event_click_done = 0;
    event_click_cancel = 0;
    image1 = nullptr;
    image2 = nullptr;
    image3 = nullptr;
    for (int32_t i = 0; i < PLANET_SELECT_MENU_MAP_SLOT_COUNT; ++i) {
        minimap_textures[i] = nullptr;
    }
    world = ResourceManager_GetSettings()->GetNumericValue("world");

    mouse_hide();

    WindowManager_LoadBigImage(PLANETSE, window, window->width, false, false, -1, -1, true);

    for (int32_t i = 0; i < PLANET_SELECT_MENU_ITEM_COUNT; ++i) {
        ButtonInit(i);
    }

    for (int32_t i = 0; i < PLANET_SELECT_MENU_MAP_SLOT_COUNT; ++i) {
        const auto bounds = &planet_select_menu_controls[i].bounds;

        minimap_bg_images[i] = new (std::nothrow)
            Image(WindowManager_ScaleUlx(window, bounds->ulx), WindowManager_ScaleUly(window, bounds->uly),
                  bounds->lrx - bounds->ulx + 1, bounds->lry - bounds->uly + 1);
        minimap_bg_images[i]->Copy(window);
    }

    DrawMaps(false);
    DrawTexts();

    mouse_show();
}

void PlanetSelectMenu::Deinit() {
    Svga_ClearPanelOverlays();

    for (int32_t i = 0; i < PLANET_SELECT_MENU_ITEM_COUNT; ++i) {
        delete buttons[i];
    }

    for (int32_t i = 0; i < PLANET_SELECT_MENU_MAP_SLOT_COUNT; ++i) {
        delete minimap_bg_images[i];
        if (minimap_textures[i]) {
            SDL_DestroyTexture(minimap_textures[i]);
            minimap_textures[i] = nullptr;
        }
    }

    delete image1;
    delete image2;
    delete image3;
}

void PlanetSelectMenu::EventPlanet() {
    if (key < menu_item_index) {
        world = ((world / 6) * 6) + key;

        DrawTexts();
    }
}

void PlanetSelectMenu::EventWorld() {
    int16_t old_world;
    bool direction;

    if (image2) {
        image2->Write(window);
        delete image2;
        image2 = nullptr;
    }

    old_world = world;
    direction = key == 7;

    if (direction) {
        world = ((world / 6) * 6) + 6;
    } else {
        world = ((world / 6) * 6) - 6;
    }

    if (world < 0) {
        world = 18;
    }

    if (world > 23) {
        world = 0;
    }

    mouse_hide();
    AnimateWorldChange(old_world, world, direction);
    DrawMaps(true);
    DrawTexts();
    mouse_show();
}

void PlanetSelectMenu::EventRandom() {
    world = Randomizer_Generate(24);
    event_click_done = true;
}

void PlanetSelectMenu::EventCancel() { event_click_cancel = true; }

void PlanetSelectMenu::EventHelp() { HelpMenu_Menu("PLANET_SETUP", WINDOW_MAIN_WINDOW); }

void PlanetSelectMenu::EventDone() { event_click_done = true; }
