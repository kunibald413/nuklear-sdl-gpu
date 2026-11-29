// based on vulkan demo main
// https://github.com/Immediate-Mode-UI/Nuklear/blob/c8bfb4df12/demo/sdl_vulkan/main.c

#include <limits.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#define NK_INCLUDE_FIXED_TYPES
#define NK_INCLUDE_STANDARD_IO
#define NK_INCLUDE_STANDARD_VARARGS
#define NK_INCLUDE_DEFAULT_ALLOCATOR
#define NK_INCLUDE_VERTEX_BUFFER_OUTPUT
#define NK_INCLUDE_FONT_BAKING
#define NK_INCLUDE_DEFAULT_FONT
#define NK_IMPLEMENTATION
#define NK_KEYSTATE_BASED_INPUT
#include "nuklear.h"
#define NUKLEAR_VERSION "4.13.4" // see their header


#define NK_SDL_GPU_IMPLEMENTATION
#include "nk_sdl_gpu.h"

#define WINDOW_WIDTH 1200
#define WINDOW_HEIGHT 800

#define MAX_VERTEX_BUFFER  (512 * 1024)
#define MAX_ELEMENT_BUFFER (128 * 1024)

// ======= EXAMPLES =======
// #define INCLUDE_ALL
#define INCLUDE_STYLE
// #define INCLUDE_CALCULATOR
// #define INCLUDE_CANVAS
#define INCLUDE_OVERVIEW
// #define INCLUDE_CONFIGURATOR
// #define INCLUDE_NODE_EDITOR

#ifdef INCLUDE_ALL
  #define INCLUDE_STYLE
  #define INCLUDE_CALCULATOR
  #define INCLUDE_CANVAS
  #define INCLUDE_OVERVIEW
  #define INCLUDE_CONFIGURATOR
  #define INCLUDE_NODE_EDITOR
#endif

#ifdef INCLUDE_STYLE
  #include "demo/common/style.c"
#endif
#ifdef INCLUDE_CALCULATOR
  #include "demo/common/calculator.c"
#endif
#ifdef INCLUDE_CANVAS
  #include "demo/common/canvas.c"
#endif
#ifdef INCLUDE_OVERVIEW
  #include "demo/common/overview.c"
#endif
#ifdef INCLUDE_CONFIGURATOR
  #include "demo/common/style_configurator.c"
#endif
#ifdef INCLUDE_NODE_EDITOR
  #include "demo/common/node_editor.c"
#endif


// DEMO HELPERS

// 2x2 demo texture
static SDL_GPUTexture *create_demo_texture(SDL_GPUDevice *device) {
    SDL_GPUTextureCreateInfo tex_info = {
        .type = SDL_GPU_TEXTURETYPE_2D,
        .format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
        .width = 2,
        .height = 2,
        .layer_count_or_depth = 1,
        .num_levels = 1,
        .usage = SDL_GPU_TEXTUREUSAGE_SAMPLER
    };
    SDL_GPUTexture *tex = SDL_CreateGPUTexture(device, &tex_info);
    if (!tex) return NULL;

    // 2x2 RGBA pixels (R, G, B, A)
    Uint8 pixels[2 * 2 * 4] = {
        255,   0,   0, 255,   // Red    (top-left)
        0,   255,   0, 255,     // Green  (top-right)
        0,     0, 255, 255,     // Blue   (bottom-left)
        255, 255,   0, 255    // Yellow (bottom-right)
    };

    SDL_GPUTransferBufferCreateInfo tbuf_info = {
        .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD,
        .size = sizeof(pixels)
    };
    SDL_GPUTransferBuffer *tbuf = SDL_CreateGPUTransferBuffer(device, &tbuf_info);
    void *mapped = SDL_MapGPUTransferBuffer(device, tbuf, false);
    memcpy(mapped, pixels, sizeof(pixels));
    SDL_UnmapGPUTransferBuffer(device, tbuf);

    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(device);
    SDL_GPUCopyPass *copy_pass = SDL_BeginGPUCopyPass(cmd);

    SDL_GPUTextureTransferInfo src = { .transfer_buffer = tbuf, .offset = 0 };
    SDL_GPUTextureRegion dst = { .texture = tex, .w = 2, .h = 2, .d = 1 };
    SDL_UploadToGPUTexture(copy_pass, &src, &dst, false);

    SDL_EndGPUCopyPass(copy_pass);
    SDL_SubmitGPUCommandBuffer(cmd);
    SDL_ReleaseGPUTransferBuffer(device, tbuf);

    return tex;
}

static SDL_GPUTexture *load_texture(SDL_GPUDevice *device, const char *path) {
    SDL_Surface *raw = SDL_LoadSurface(path); // bmp, png, jpeg
    if (!raw) {
        SDL_Log("SDL_LoadSurface(%s) failed: %s", path, SDL_GetError());
        return NULL;
    }

    SDL_Surface *surf = SDL_ConvertSurface(raw, SDL_PIXELFORMAT_RGBA32);
    SDL_DestroySurface(raw);
    if (!surf) return NULL;

    Uint32 size = (Uint32)(surf->w * surf->h * 4);
    SDL_GPUTextureCreateInfo tex_info = {
        .type = SDL_GPU_TEXTURETYPE_2D,
        .format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
        .width = (Uint32)surf->w,
        .height = (Uint32)surf->h,
        .layer_count_or_depth = 1,
        .num_levels = 1,
        .usage = SDL_GPU_TEXTUREUSAGE_SAMPLER
    };
    SDL_GPUTexture *tex = SDL_CreateGPUTexture(device, &tex_info);

    SDL_GPUTransferBufferCreateInfo tbuf_info = {
        .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD,
        .size = size
    };
    SDL_GPUTransferBuffer *tbuf = SDL_CreateGPUTransferBuffer(device, &tbuf_info);
    void *mapped = SDL_MapGPUTransferBuffer(device, tbuf, false);
    memcpy(mapped, surf->pixels, size);
    SDL_UnmapGPUTransferBuffer(device, tbuf);
    SDL_DestroySurface(surf);

    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(device);
    SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cmd);
    SDL_GPUTextureTransferInfo src = { .transfer_buffer = tbuf, .offset = 0 };
    SDL_GPUTextureRegion dst = { .texture = tex, .w = tex_info.width, .h = tex_info.height, .d = 1 };
    SDL_UploadToGPUTexture(copy, &src, &dst, false);
    SDL_EndGPUCopyPass(copy);
    SDL_SubmitGPUCommandBuffer(cmd);
    SDL_ReleaseGPUTransferBuffer(device, tbuf);

    return tex;
}


// END DEMO HELPERS

// ----- MAIN ------
int main(int argc, char *argv[]) {
    (void)argc;
    (void)argv;

    struct nk_context *ctx;
    struct nk_colorf bg;
    struct nk_image img;

#ifdef INCLUDE_CONFIGURATOR
    static struct nk_color color_table[NK_COLOR_COUNT];
    memcpy(color_table, nk_default_color_style, sizeof(color_table));
#endif

    if (!SDL_Init(SDL_INIT_VIDEO)) {
        SDL_Log("SDL_Init failed: %s", SDL_GetError());
        return 1;
    }

    SDL_GPUShaderFormat supported_formats =
        SDL_GPU_SHADERFORMAT_SPIRV |
        SDL_GPU_SHADERFORMAT_DXIL  |
        SDL_GPU_SHADERFORMAT_MSL;

    SDL_GPUDevice *device = SDL_CreateGPUDevice(supported_formats, true, NULL);
    if (!device) {
        SDL_Log("SDL_CreateGPUDevice failed: %s", SDL_GetError());
        SDL_Quit();
        return 1;
    }

    int ver = SDL_GetVersion();
    char title[128];
    SDL_snprintf(
        title,
        sizeof(title),
        "Nuklear %s | SDL %d.%d.%d GPU (%s)",
        NUKLEAR_VERSION,
        SDL_VERSIONNUM_MAJOR(ver),
        SDL_VERSIONNUM_MINOR(ver),
        SDL_VERSIONNUM_MICRO(ver),
        SDL_GetGPUDeviceDriver(device)
    );

    // Create Window and Claim it for the GPU Device
    SDL_Window *win = SDL_CreateWindow(
        title,
        WINDOW_WIDTH,
        WINDOW_HEIGHT,
        SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY
    );
    if (!win) {
        SDL_Log("SDL_CreateWindow failed: %s", SDL_GetError());
        SDL_DestroyGPUDevice(device);
        SDL_Quit();
        return 1;
    }

    if (!SDL_ClaimWindowForGPUDevice(device, win)) {
        SDL_Log("SDL_ClaimWindowForGPUDevice failed: %s", SDL_GetError());
        SDL_DestroyWindow(win);
        SDL_DestroyGPUDevice(device);
        SDL_Quit();
        return 1;
    }
    if (!SDL_SetGPUSwapchainParameters(device, win, SDL_GPU_SWAPCHAINCOMPOSITION_SDR, SDL_GPU_PRESENTMODE_VSYNC)) {
        SDL_Log("SDL_SetGPUSwapchainParameters failed: %s", SDL_GetError());
        SDL_DestroyWindow(win);
        SDL_DestroyGPUDevice(device);
        SDL_Quit();
        return 1;
    }

    // Load Compiled Shaders Matching the Active Backend
    SDL_GPUShaderFormat backend_formats = SDL_GetGPUShaderFormats(device);
    struct nk_sdl_gpu_shader_data vert_data = {0};
    struct nk_sdl_gpu_shader_data frag_data = {0};

    if (backend_formats & SDL_GPU_SHADERFORMAT_SPIRV) {
        vert_data.code = SDL_LoadFile("shaders/compiled/nuklear.vert.spv", &vert_data.code_size);
        frag_data.code = SDL_LoadFile("shaders/compiled/nuklear.frag.spv", &frag_data.code_size);
        vert_data.format = frag_data.format = SDL_GPU_SHADERFORMAT_SPIRV;
        vert_data.entrypoint = frag_data.entrypoint = "main";
    } else if (backend_formats & SDL_GPU_SHADERFORMAT_MSL) {
        vert_data.code = SDL_LoadFile("shaders/compiled/nuklear.vert.msl", &vert_data.code_size);
        frag_data.code = SDL_LoadFile("shaders/compiled/nuklear.frag.msl", &frag_data.code_size);
        vert_data.format = frag_data.format = SDL_GPU_SHADERFORMAT_MSL;
        vert_data.entrypoint = frag_data.entrypoint = "main0";
    } else if (backend_formats & SDL_GPU_SHADERFORMAT_DXIL) {
        vert_data.code = SDL_LoadFile("shaders/compiled/nuklear.vert.dxil", &vert_data.code_size);
        frag_data.code = SDL_LoadFile("shaders/compiled/nuklear.frag.dxil", &frag_data.code_size);
        vert_data.format = frag_data.format = SDL_GPU_SHADERFORMAT_DXIL;
        vert_data.entrypoint = frag_data.entrypoint = "main";
    }

    if (!vert_data.code || !frag_data.code) {
        SDL_Log("Failed to load shaders! SDL error: %s", SDL_GetError());
        return 1;
    }

    // Initialize Nuklear SDL3 GPU Backend
    SDL_GPUTextureFormat swapchain_format = SDL_GetGPUSwapchainTextureFormat(device, win);
    ctx = nk_sdl_init(
        win,
        device,
        swapchain_format,
        vert_data,
        frag_data,
        MAX_VERTEX_BUFFER,
        MAX_ELEMENT_BUFFER
    );

    SDL_free((void *)vert_data.code);
    SDL_free((void *)frag_data.code);

    // FONTS
    {
        struct nk_font_atlas *atlas;
        nk_sdl_font_stash_begin(&atlas);
        /* Add custom fonts here if desired:
         * struct nk_font *droid = nk_font_atlas_add_from_file(atlas, "../../../extra_font/DroidSans.ttf", 14, 0);
         */
        nk_sdl_font_stash_end();
    }

    // textures
    SDL_GPUTexture *demo_tex = create_demo_texture(device);
    img = nk_image_ptr(demo_tex);
    bg.r = 0.10f; bg.g = 0.18f; bg.b = 0.24f; bg.a = 1.0f;

    SDL_GPUTexture *my_tex = load_texture(device, "assets/bjarne.png");
    struct nk_image my_img = nk_image_ptr(my_tex);

    bool running = true;
    while (running) {
        SDL_Event evt;

        nk_input_begin(ctx);
        while (SDL_PollEvent(&evt)) {
            if (evt.type == SDL_EVENT_QUIT) {
                running = false;
            }
            if (evt.type == SDL_EVENT_KEY_DOWN &&
                evt.key.key == SDLK_Q &&
                (SDL_GetModState() & SDL_KMOD_CTRL)) {
                running = false;
            }
            nk_sdl_handle_event(&evt);
        }
        nk_sdl_handle_grab();
        nk_input_end(ctx);

        // ---------------- GUI ---------------- 
        if (nk_begin(ctx, "Demo", nk_rect(50, 50, 230, 250),
                     NK_WINDOW_BORDER | NK_WINDOW_MOVABLE | NK_WINDOW_SCALABLE |
                     NK_WINDOW_MINIMIZABLE | NK_WINDOW_TITLE)) {
            enum { EASY, HARD };
            static int op = EASY;
            static int property = 20;

            nk_layout_row_static(ctx, 30, 80, 1);
            if (nk_button_label(ctx, "button")) {
                fprintf(stdout, "button pressed\n");
            }

            nk_layout_row_dynamic(ctx, 30, 2);
            if (nk_option_label(ctx, "easy", op == EASY)) op = EASY;
            if (nk_option_label(ctx, "hard", op == HARD)) op = HARD;

            nk_layout_row_dynamic(ctx, 25, 1);
            nk_property_int(ctx, "Compression:", 0, &property, 100, 10, 1);

            nk_layout_row_dynamic(ctx, 20, 1);
            nk_label(ctx, "background:", NK_TEXT_LEFT);
            nk_layout_row_dynamic(ctx, 25, 1);
            if (nk_combo_begin_color(ctx, nk_rgb_cf(bg),
                                     nk_vec2(nk_widget_width(ctx), 400))) {
                nk_layout_row_dynamic(ctx, 120, 1);
                bg = nk_color_picker(ctx, bg, NK_RGBA);
                nk_layout_row_dynamic(ctx, 25, 1);
                bg.r = nk_propertyf(ctx, "#R:", 0, bg.r, 1.0f, 0.01f, 0.005f);
                bg.g = nk_propertyf(ctx, "#G:", 0, bg.g, 1.0f, 0.01f, 0.005f);
                bg.b = nk_propertyf(ctx, "#B:", 0, bg.b, 1.0f, 0.01f, 0.005f);
                bg.a = nk_propertyf(ctx, "#A:", 0, bg.a, 1.0f, 0.01f, 0.005f);
                nk_combo_end(ctx);
            }
        }
        nk_end(ctx);

        // Custom Texture Window
        nk_flags window_flags = NK_WINDOW_BORDER
                            | NK_WINDOW_MOVABLE
                            | NK_WINDOW_SCALABLE
                            | NK_WINDOW_MINIMIZABLE
                            | NK_WINDOW_TITLE;
        if (nk_begin(ctx, "Texture", nk_rect(500, 300, 200, 200), window_flags)) {
            struct nk_command_buffer *canvas = nk_window_get_canvas(ctx);
            struct nk_rect total_space = nk_window_get_content_region(ctx);
            nk_draw_image(canvas, total_space, &img, nk_white);
        }
        nk_end(ctx);

        if (nk_begin(ctx, "Hello", nk_rect(500, 100, 200, 200), window_flags)) {
            struct nk_command_buffer *canvas = nk_window_get_canvas(ctx);
            struct nk_rect total_space = nk_window_get_content_region(ctx);
            nk_draw_image(canvas, total_space, &my_img, nk_white);
        }
        nk_end(ctx);

        /* -------------- EXAMPLES ---------------- */
        #ifdef INCLUDE_CALCULATOR
        calculator(ctx);
        #endif
        #ifdef INCLUDE_CANVAS
        canvas(ctx);
        #endif
        #ifdef INCLUDE_OVERVIEW
        overview(ctx);
        #endif
        #ifdef INCLUDE_CONFIGURATOR
        style_configurator(ctx, color_table);
        #endif
        #ifdef INCLUDE_NODE_EDITOR
        node_editor(ctx);
        #endif

        // ---------------- RENDER ----------------
        SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(device);
        if (!cmd) {
            SDL_Log("SDL_AcquireGPUCommandBuffer failed: %s", SDL_GetError());
            break;
        }

        SDL_GPUTexture *swapchain_tex = NULL;
        if (SDL_WaitAndAcquireGPUSwapchainTexture(cmd, win, &swapchain_tex, NULL, NULL) && swapchain_tex) {
            // Upload vertex/index buffers in a copy pass BEFORE starting the render pass
            nk_sdl_prepare_render(cmd, NK_ANTI_ALIASING_ON);
            SDL_GPUColorTargetInfo color_target = {
                .texture = swapchain_tex,
                .clear_color = { bg.r, bg.g, bg.b, bg.a },
                .load_op = SDL_GPU_LOADOP_CLEAR,
                .store_op = SDL_GPU_STOREOP_STORE
            };
            SDL_GPURenderPass *pass = SDL_BeginGPURenderPass(cmd, &color_target, 1, NULL);
            nk_sdl_render(cmd, pass);
            SDL_EndGPURenderPass(pass);
        } else {
            // Window minimized or occluded: still clear Nuklear's draw queue for the next frame
            nk_clear(ctx);
            SDL_Delay(16);
        }
        SDL_SubmitGPUCommandBuffer(cmd);

    } // end loop

    // quit
    nk_sdl_shutdown();
    if (demo_tex) {
        SDL_ReleaseGPUTexture(device, demo_tex);
    }
    if (my_tex) {
        SDL_ReleaseGPUTexture(device, my_tex);
    }
    SDL_ReleaseWindowFromGPUDevice(device, win);
    SDL_DestroyWindow(win);
    SDL_DestroyGPUDevice(device);
    SDL_Quit();
    return 0;
}