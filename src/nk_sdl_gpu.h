// based on vulkan backend demo:
// https://github.com/Immediate-Mode-UI/Nuklear/blob/c8bfb4df12/demo/sdl_vulkan/nuklear_sdl_vulkan.h

#ifndef NK_SDL_GPU_H_
#define NK_SDL_GPU_H_

#include <SDL3/SDL.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct nk_sdl_gpu_shader_data {
    const void *code;
    size_t code_size;
    SDL_GPUShaderFormat format;
    const char *entrypoint; // usually "main" for vulkan/dx12, "main0" for apple
} nk_sdl_gpu_shader_data;

NK_API struct nk_context *nk_sdl_init(
    SDL_Window *win,
    SDL_GPUDevice *device,
    SDL_GPUTextureFormat color_format,
    nk_sdl_gpu_shader_data vert_shader,
    nk_sdl_gpu_shader_data frag_shader,
    Uint32 max_vertex_buffer,
    Uint32 max_element_buffer);

NK_API void nk_sdl_font_stash_begin(struct nk_font_atlas **atlas);
NK_API void nk_sdl_font_stash_end(void);
NK_API bool nk_sdl_handle_event(SDL_Event *evt);
NK_API void nk_sdl_handle_grab(void);

// Call BEFORE beginning your main render pass so buffer uploads execute in a copy pass
NK_API void nk_sdl_prepare_render(
    SDL_GPUCommandBuffer *cmd_buf,
    enum nk_anti_aliasing AA);

// Call INSIDE an active render pass targeting your swapchain/render texture
NK_API void nk_sdl_render(
    SDL_GPUCommandBuffer *cmd_buf,
    SDL_GPURenderPass *render_pass);

NK_API void nk_sdl_shutdown(void);

#ifdef __cplusplus
}
#endif

#endif // NK_SDL_GPU_H_

// =========== IMPLEMENTATION ==========
#ifdef NK_SDL_GPU_IMPLEMENTATION
#undef NK_SDL_GPU_IMPLEMENTATION

typedef struct nk_sdl_vertex {
    float position[2];
    float uv[2];
    nk_byte col[4];
} nk_sdl_vertex;

typedef struct nk_sdl_gpu_device {
    SDL_GPUDevice *device;
    SDL_GPUGraphicsPipeline *pipeline;
    SDL_GPUSampler *sampler;
    SDL_GPUTexture *font_texture;

    SDL_GPUBuffer *vertex_buffer;
    SDL_GPUBuffer *index_buffer;
    SDL_GPUTransferBuffer *transfer_buffer;

    Uint32 max_vertex_buffer;
    Uint32 max_element_buffer;

    struct nk_buffer cmds;
    struct nk_draw_null_texture tex_null;
} nk_sdl_gpu_device;

static struct nk_sdl {
    SDL_Window *win;
    struct nk_sdl_gpu_device gpu;
    struct nk_context ctx;
    struct nk_font_atlas atlas;
    Uint64 last_render_ns;
} sdl;

typedef struct Mat4f {
    float m[4*4]; // column major (must match vert shader)
} Mat4f;

NK_INTERN void nk_sdl_clipboard_paste(nk_handle usr, struct nk_text_edit *edit) {
    (void)usr;
    char *text = SDL_GetClipboardText();
    if (text) {
        nk_textedit_paste(edit, text, nk_strlen(text));
        SDL_free(text);
    }
}

NK_INTERN void nk_sdl_clipboard_copy(nk_handle usr, const char *text, int len) {
    (void)usr;
    if (!len) return;
    char *str = (char *)malloc((size_t)len + 1);
    if (!str) return;
    memcpy(str, text, (size_t)len);
    str[len] = '\0';
    SDL_SetClipboardText(str);
    free(str);
}

NK_API struct nk_context *nk_sdl_init(
    SDL_Window *win,
    SDL_GPUDevice *device,
    SDL_GPUTextureFormat color_format,
    struct nk_sdl_gpu_shader_data vert_data,
    struct nk_sdl_gpu_shader_data frag_data,
    Uint32 max_vertex_buffer,
    Uint32 max_element_buffer)
{
    memset(&sdl, 0, sizeof(sdl));
    sdl.win = win;
    sdl.gpu.device = device;
    sdl.gpu.max_vertex_buffer = max_vertex_buffer;
    sdl.gpu.max_element_buffer = max_element_buffer;

    nk_init_default(&sdl.ctx, 0);

    {
        int dw = 0, dh = 0;
        if (SDL_GetWindowSize(win, &dw, &dh)) 
            nk_set_display_size(&sdl.ctx, (float)dw, (float)dh);
    }

    sdl.ctx.clip.copy = nk_sdl_clipboard_copy;
    sdl.ctx.clip.paste = nk_sdl_clipboard_paste;
    sdl.ctx.clip.userdata = nk_handle_ptr(0);
    nk_buffer_init_default(&sdl.gpu.cmds);

    // Create Shaders
    SDL_GPUShaderCreateInfo vs_info = {
        .code = (const Uint8 *)vert_data.code,
        .code_size = vert_data.code_size,
        .entrypoint = vert_data.entrypoint ? vert_data.entrypoint : "main",
        .format = vert_data.format,
        .stage = SDL_GPU_SHADERSTAGE_VERTEX,
        .num_uniform_buffers = 1
    };
    SDL_GPUShader *vs = SDL_CreateGPUShader(device, &vs_info);
    NK_ASSERT(vs != NULL);

    SDL_GPUShaderCreateInfo fs_info = {
        .code = (const Uint8 *)frag_data.code,
        .code_size = frag_data.code_size,
        .entrypoint = frag_data.entrypoint ? frag_data.entrypoint : "main",
        .format = frag_data.format,
        .stage = SDL_GPU_SHADERSTAGE_FRAGMENT,
        .num_samplers = 1
    };
    SDL_GPUShader *fs = SDL_CreateGPUShader(device, &fs_info);
    NK_ASSERT(fs != NULL);

    // Create Graphics Pipeline
    SDL_GPUVertexBufferDescription vb_desc = {
        .slot = 0,
        .pitch = sizeof(struct nk_sdl_vertex),
        .input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX,
        .instance_step_rate = 0
    };

    SDL_GPUVertexAttribute attributes[3] = {
        {
            .location = 0,
            .buffer_slot = 0,
            .format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2,
            .offset = NK_OFFSETOF(struct nk_sdl_vertex, position)
        },
        {
            .location = 1,
            .buffer_slot = 0,
            .format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2,
            .offset = NK_OFFSETOF(struct nk_sdl_vertex, uv)
        },
        {
            .location = 2,
            .buffer_slot = 0,
            .format = SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM,
            .offset = NK_OFFSETOF(struct nk_sdl_vertex, col)
        }
    };

    SDL_GPUColorTargetDescription color_target = {
        .format = color_format,
        .blend_state = {
            .enable_blend = true,
            .src_color_blendfactor = SDL_GPU_BLENDFACTOR_SRC_ALPHA,
            .dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA,
            .color_blend_op = SDL_GPU_BLENDOP_ADD,
            .src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_SRC_ALPHA,
            .dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE,
            .alpha_blend_op = SDL_GPU_BLENDOP_ADD,
            .color_write_mask = SDL_GPU_COLORCOMPONENT_R | SDL_GPU_COLORCOMPONENT_G |
                                SDL_GPU_COLORCOMPONENT_B | SDL_GPU_COLORCOMPONENT_A
        }
    };

    SDL_GPUGraphicsPipelineCreateInfo pipe_info = {
        .vertex_shader = vs,
        .fragment_shader = fs,
        .vertex_input_state = {
            .vertex_buffer_descriptions = &vb_desc,
            .num_vertex_buffers = 1,
            .vertex_attributes = attributes,
            .num_vertex_attributes = SDL_arraysize(attributes)
        },
        .primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST,
        .rasterizer_state = {
            .fill_mode = SDL_GPU_FILLMODE_FILL,
            .cull_mode = SDL_GPU_CULLMODE_NONE,
            .front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE
        },
        .multisample_state = {
            .sample_count = SDL_GPU_SAMPLECOUNT_1
        },
        .target_info = {
            .color_target_descriptions = &color_target,
            .num_color_targets = 1
        }
    };

    sdl.gpu.pipeline = SDL_CreateGPUGraphicsPipeline(device, &pipe_info);
    NK_ASSERT(sdl.gpu.pipeline != NULL);

    SDL_ReleaseGPUShader(device, vs);
    SDL_ReleaseGPUShader(device, fs);

    // Create Sampler
    SDL_GPUSamplerCreateInfo sampler_info = {
        .min_filter = SDL_GPU_FILTER_LINEAR,
        .mag_filter = SDL_GPU_FILTER_LINEAR,
        .mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_LINEAR,
        .address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_REPEAT,
        .address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_REPEAT,
        .address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_REPEAT
    };
    sdl.gpu.sampler = SDL_CreateGPUSampler(device, &sampler_info);
    NK_ASSERT(sdl.gpu.sampler != NULL);

    // buffers (vertex, index, transfer)
    SDL_GPUBufferCreateInfo vbuf_info = {
        .usage = SDL_GPU_BUFFERUSAGE_VERTEX,
        .size = max_vertex_buffer
    };
    sdl.gpu.vertex_buffer = SDL_CreateGPUBuffer(device, &vbuf_info);

    SDL_GPUBufferCreateInfo ibuf_info = {
        .usage = SDL_GPU_BUFFERUSAGE_INDEX,
        .size = max_element_buffer
    };
    sdl.gpu.index_buffer = SDL_CreateGPUBuffer(device, &ibuf_info);

    SDL_GPUTransferBufferCreateInfo tbuf_info = {
        .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD,
        .size = max_vertex_buffer + max_element_buffer
    };
    sdl.gpu.transfer_buffer = SDL_CreateGPUTransferBuffer(device, &tbuf_info);

    sdl.last_render_ns = SDL_GetTicksNS();
    
    return &sdl.ctx;
}

NK_API void nk_sdl_font_stash_begin(struct nk_font_atlas **atlas) {
    nk_font_atlas_init_default(&sdl.atlas);
    nk_font_atlas_begin(&sdl.atlas);
    *atlas = &sdl.atlas;
}

NK_API void nk_sdl_font_stash_end(void) {
    int w, h;
    const void *image = nk_font_atlas_bake(&sdl.atlas, &w, &h, NK_FONT_ATLAS_RGBA32);
    Uint32 image_size = (Uint32)(w * h * 4);

    // Create Font Texture
    SDL_GPUTextureCreateInfo tex_info = {
        .type = SDL_GPU_TEXTURETYPE_2D,
        .format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
        .width = (Uint32)w,
        .height = (Uint32)h,
        .layer_count_or_depth = 1,
        .num_levels = 1,
        .usage = SDL_GPU_TEXTUREUSAGE_SAMPLER
    };
    sdl.gpu.font_texture = SDL_CreateGPUTexture(sdl.gpu.device, &tex_info);
    NK_ASSERT(sdl.gpu.font_texture != NULL);

    SDL_GPUTransferBufferCreateInfo tbuf_info = {
        .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD,
        .size = image_size
    };
    SDL_GPUTransferBuffer *upload_tbuf = SDL_CreateGPUTransferBuffer(sdl.gpu.device, &tbuf_info);
    void *mapped = SDL_MapGPUTransferBuffer(sdl.gpu.device, upload_tbuf, false);
    memcpy(mapped, image, image_size);
    SDL_UnmapGPUTransferBuffer(sdl.gpu.device, upload_tbuf);

    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(sdl.gpu.device);
    SDL_GPUCopyPass *copy_pass = SDL_BeginGPUCopyPass(cmd);

    SDL_GPUTextureTransferInfo src = {
        .transfer_buffer = upload_tbuf,
        .offset = 0
    };
    SDL_GPUTextureRegion dst = {
        .texture = sdl.gpu.font_texture,
        .w = (Uint32)w,
        .h = (Uint32)h,
        .d = 1
    };

    SDL_UploadToGPUTexture(copy_pass, &src, &dst, false);
    SDL_EndGPUCopyPass(copy_pass);
    SDL_SubmitGPUCommandBuffer(cmd);
    SDL_ReleaseGPUTransferBuffer(sdl.gpu.device, upload_tbuf);
    nk_font_atlas_end(&sdl.atlas, nk_handle_ptr(sdl.gpu.font_texture), &sdl.gpu.tex_null);

    if (sdl.atlas.default_font) {
        nk_style_set_font(&sdl.ctx, &sdl.atlas.default_font->handle);
    } else if (sdl.atlas.fonts) {
        nk_style_set_font(&sdl.ctx, &sdl.atlas.fonts->handle);
    }
}

NK_API void nk_sdl_prepare_render(SDL_GPUCommandBuffer *cmd_buf, enum nk_anti_aliasing AA) {
    Uint64 now = SDL_GetTicksNS();
    sdl.ctx.delta_time_seconds = (float)(now - sdl.last_render_ns) / (float)SDL_NS_PER_SECOND;
    sdl.last_render_ns = now;

    Uint8 *mapped = (Uint8 *)SDL_MapGPUTransferBuffer(sdl.gpu.device, sdl.gpu.transfer_buffer, true);
    NK_ASSERT(mapped != NULL);
    struct nk_buffer vbuf, ebuf;
    nk_buffer_init_fixed(&vbuf, mapped, sdl.gpu.max_vertex_buffer);
    nk_buffer_init_fixed(&ebuf, mapped + sdl.gpu.max_vertex_buffer, sdl.gpu.max_element_buffer);

    static const struct nk_draw_vertex_layout_element vertex_layout[] = {
        {NK_VERTEX_POSITION, NK_FORMAT_FLOAT, NK_OFFSETOF(struct nk_sdl_vertex, position)},
        {NK_VERTEX_TEXCOORD, NK_FORMAT_FLOAT, NK_OFFSETOF(struct nk_sdl_vertex, uv)},
        {NK_VERTEX_COLOR, NK_FORMAT_R8G8B8A8, NK_OFFSETOF(struct nk_sdl_vertex, col)},
        {NK_VERTEX_LAYOUT_END}
    };

    struct nk_convert_config config = {
        .vertex_layout = vertex_layout,
        .vertex_size = sizeof(struct nk_sdl_vertex),
        .vertex_alignment = NK_ALIGNOF(struct nk_sdl_vertex),
        .tex_null = sdl.gpu.tex_null,
        .circle_segment_count = 22,
        .curve_segment_count = 22,
        .arc_segment_count = 22,
        .global_alpha = 1.0f,
        .shape_AA = AA,
        .line_AA = AA
    };

    nk_convert(&sdl.ctx, &sdl.gpu.cmds, &vbuf, &ebuf, &config);
    SDL_UnmapGPUTransferBuffer(sdl.gpu.device, sdl.gpu.transfer_buffer);

    // upload in one pass
    SDL_GPUCopyPass *copy_pass = SDL_BeginGPUCopyPass(cmd_buf);
    if (vbuf.needed > 0) {
        SDL_GPUTransferBufferLocation v_src = {
            .transfer_buffer = sdl.gpu.transfer_buffer,
            .offset = 0
        };
        SDL_GPUBufferRegion v_dst = {
            .buffer = sdl.gpu.vertex_buffer,
            .offset = 0,
            .size = (Uint32)vbuf.needed
        };
        SDL_UploadToGPUBuffer(copy_pass, &v_src, &v_dst, true);
    }
    if (ebuf.needed > 0) {
        SDL_GPUTransferBufferLocation i_src = {
            .transfer_buffer = sdl.gpu.transfer_buffer,
            .offset = sdl.gpu.max_vertex_buffer
        };
        SDL_GPUBufferRegion i_dst = {
            .buffer = sdl.gpu.index_buffer,
            .offset = 0,
            .size = (Uint32)ebuf.needed
        };
        SDL_UploadToGPUBuffer(copy_pass, &i_src, &i_dst, true);
    }
    SDL_EndGPUCopyPass(copy_pass);
}


NK_INTERN void nk_sdl_update_text_input(void) {
    struct nk_context *ctx = &sdl.ctx;
    bool active = false;

    if (ctx->active) {
        if (ctx->active->popup.win) {
            active = ctx->active->popup.win->edit.active || ctx->active->popup.win->property.active;
        } else {
            active = ctx->active->edit.active || ctx->active->property.active;
        }
    }

    if (active && !SDL_TextInputActive(sdl.win)) {
        SDL_StartTextInput(sdl.win);
    } else if (!active && SDL_TextInputActive(sdl.win)) {
        SDL_StopTextInput(sdl.win);
    }
}


NK_API void nk_sdl_render(SDL_GPUCommandBuffer *cmd_buf, SDL_GPURenderPass *render_pass) {
    int win_w, win_h, fb_w, fb_h;
    SDL_GetWindowSize(sdl.win, &win_w, &win_h);
    SDL_GetWindowSizeInPixels(sdl.win, &fb_w, &fb_h);
    if (win_w == 0 || win_h == 0 || fb_w == 0 || fb_h == 0) {
        nk_clear(&sdl.ctx);
        nk_buffer_clear(&sdl.gpu.cmds);
        return;
    }

    float scale_x = (float)fb_w / (float)win_w;
    float scale_y = (float)fb_h / (float)win_h;

    // Ortho matrix (column-major)
    // Nuklear:  Top-left (0, 0)       -> Bottom-right (win_w, win_h), +Y is down
    // SDL_GPU:  Bottom-left (-1, -1)  -> Top-right (+1, +1),          +Y is up, Z in [0.0, 1.0]
    // https://wiki.libsdl.org/SDL3/CategoryGPU#coordinate-system
    Mat4f projection = {{
        2.0f / (float)win_w,  0.0f,                 0.0f, 0.0f,
        0.0f,                -2.0f / (float)win_h,  0.0f, 0.0f,
        0.0f,                 0.0f,                -1.0f, 0.0f,
        -1.0f,                1.0f,                 0.0f, 1.0f
    }};
    SDL_BindGPUGraphicsPipeline(render_pass, sdl.gpu.pipeline);
    SDL_GPUViewport viewport = {
        .x = 0.0f,
        .y = 0.0f,
        .w = (float)fb_w,
        .h = (float)fb_h,
        .min_depth = 0.0f,
        .max_depth = 1.0f
    };
    SDL_SetGPUViewport(render_pass, &viewport);
    SDL_PushGPUVertexUniformData(cmd_buf, 0, &projection, sizeof(projection));
    SDL_GPUBufferBinding vb_binding = { .buffer = sdl.gpu.vertex_buffer, .offset = 0 };
    SDL_BindGPUVertexBuffers(render_pass, 0, &vb_binding, 1);
    SDL_GPUBufferBinding ib_binding = { .buffer = sdl.gpu.index_buffer, .offset = 0 };
    SDL_BindGPUIndexBuffer(render_pass, &ib_binding, SDL_GPU_INDEXELEMENTSIZE_16BIT);

    const struct nk_draw_command *cmd;
    Uint32 index_offset = 0;
    SDL_GPUTexture *current_texture = NULL;

    nk_draw_foreach(cmd, &sdl.ctx, &sdl.gpu.cmds) {
        if (!cmd->elem_count) continue;
        SDL_GPUTexture *tex = (SDL_GPUTexture *)cmd->texture.ptr;
        if (!tex) tex = sdl.gpu.font_texture;
        if (tex != current_texture) {
            SDL_GPUTextureSamplerBinding tex_binding = {
            .texture = tex,
            .sampler = sdl.gpu.sampler
            };
            SDL_BindGPUFragmentSamplers(render_pass, 0, &tex_binding, 1);
            current_texture = tex;
        }

        // Compute HiDPI-scaled scissor rect clamped to framebuffer
        int sx = (int)(cmd->clip_rect.x * scale_x);
        int sy = (int)(cmd->clip_rect.y * scale_y);
        int sw = (int)(cmd->clip_rect.w * scale_x);
        int sh = (int)(cmd->clip_rect.h * scale_y);
        if (sx < 0) { sw += sx; sx = 0; }
        if (sy < 0) { sh += sy; sy = 0; }
        if (sx + sw > fb_w) sw = fb_w - sx;
        if (sy + sh > fb_h) sh = fb_h - sy;

        if (sw > 0 && sh > 0) {
            SDL_Rect scissor = { .x = sx, .y = sy, .w = sw, .h = sh };
            SDL_SetGPUScissor(render_pass, &scissor);
            SDL_DrawGPUIndexedPrimitives(render_pass, cmd->elem_count, 1, index_offset, 0, 0);
        }

        index_offset += cmd->elem_count;

    } // end nk_draw_foreach

    nk_sdl_update_text_input();
    nk_clear(&sdl.ctx);
    nk_buffer_clear(&sdl.gpu.cmds);
}

NK_API void nk_sdl_handle_grab(void) {
    struct nk_context *ctx = &sdl.ctx;
    if (ctx->input.mouse.grab) {
        SDL_SetWindowRelativeMouseMode(sdl.win, true);
    } else if (ctx->input.mouse.ungrab) {
        SDL_SetWindowRelativeMouseMode(sdl.win, false);
        SDL_WarpMouseInWindow(sdl.win, ctx->input.mouse.prev.x, ctx->input.mouse.prev.y);
    } else if (ctx->input.mouse.grabbed) {
        ctx->input.mouse.pos.x = ctx->input.mouse.prev.x;
        ctx->input.mouse.pos.y = ctx->input.mouse.prev.y;
    }
}

NK_API bool nk_sdl_handle_event(SDL_Event *evt) {
    struct nk_context *ctx = &sdl.ctx;
    bool ctrl_down = (SDL_GetModState() & SDL_KMOD_CTRL) != 0;
    static bool insert_toggle = false;

    switch (evt->type) {
        case SDL_EVENT_KEY_UP:
        case SDL_EVENT_KEY_DOWN: {
            bool down = (evt->type == SDL_EVENT_KEY_DOWN);
            
            switch (evt->key.key) {
                case SDLK_LALT:
                case SDLK_RALT:      nk_input_key(ctx, NK_KEY_ALT, down); break;
                case SDLK_LSHIFT:
                case SDLK_RSHIFT:    nk_input_key(ctx, NK_KEY_SHIFT, down); break;
                case SDLK_DELETE:    nk_input_key(ctx, NK_KEY_DEL, down); break;
                case SDLK_RETURN:
                case SDLK_KP_ENTER:  nk_input_key(ctx, NK_KEY_ENTER, down); break;
                case SDLK_TAB:       nk_input_key(ctx, NK_KEY_TAB, down); break;
                case SDLK_BACKSPACE: nk_input_key(ctx, NK_KEY_BACKSPACE, down); break;
                case SDLK_HOME:
                    nk_input_key(ctx, NK_KEY_TEXT_START, down);
                    nk_input_key(ctx, NK_KEY_SCROLL_START, down);
                    break;
                case SDLK_END:
                    nk_input_key(ctx, NK_KEY_TEXT_END, down);
                    nk_input_key(ctx, NK_KEY_SCROLL_END, down);
                    break;
                case SDLK_PAGEDOWN:  nk_input_key(ctx, NK_KEY_SCROLL_DOWN, down); break;
                case SDLK_PAGEUP:    nk_input_key(ctx, NK_KEY_SCROLL_UP, down); break;
                case SDLK_F1:        nk_input_key(ctx, NK_KEY_F1, down); break;
                case SDLK_F2:        nk_input_key(ctx, NK_KEY_F2, down); break;
                case SDLK_F3:        nk_input_key(ctx, NK_KEY_F3, down); break;
                case SDLK_F4:        nk_input_key(ctx, NK_KEY_F4, down); break;
                case SDLK_F5:        nk_input_key(ctx, NK_KEY_F5, down); break;
                case SDLK_F6:        nk_input_key(ctx, NK_KEY_F6, down); break;
                case SDLK_F7:        nk_input_key(ctx, NK_KEY_F7, down); break;
                case SDLK_F8:        nk_input_key(ctx, NK_KEY_F8, down); break;
                case SDLK_F9:        nk_input_key(ctx, NK_KEY_F9, down); break;
                case SDLK_F10:       nk_input_key(ctx, NK_KEY_F10, down); break;
                case SDLK_F11:       nk_input_key(ctx, NK_KEY_F11, down); break;
                case SDLK_F12:       nk_input_key(ctx, NK_KEY_F12, down); break;
                case SDLK_Z:         nk_input_key(ctx, NK_KEY_TEXT_UNDO, down && ctrl_down); break;
                case SDLK_R:         nk_input_key(ctx, NK_KEY_TEXT_REDO, down && ctrl_down); break;
                case SDLK_C:         nk_input_key(ctx, NK_KEY_COPY, down && ctrl_down); break;
                case SDLK_V:         nk_input_key(ctx, NK_KEY_PASTE, down && ctrl_down); break;
                case SDLK_X:         nk_input_key(ctx, NK_KEY_CUT, down && ctrl_down); break;
                case SDLK_B:         nk_input_key(ctx, NK_KEY_TEXT_LINE_START, down && ctrl_down); break;
                case SDLK_E:         nk_input_key(ctx, NK_KEY_TEXT_LINE_END, down && ctrl_down); break;
                case SDLK_UP:        nk_input_key(ctx, NK_KEY_UP, down); break;
                case SDLK_DOWN:      nk_input_key(ctx, NK_KEY_DOWN, down); break;
                case SDLK_ESCAPE:    nk_input_key(ctx, NK_KEY_TEXT_RESET_MODE, down); break;
                case SDLK_INSERT:
                    if (down) insert_toggle = !insert_toggle;
                    nk_input_key(ctx, insert_toggle ? NK_KEY_TEXT_INSERT_MODE : NK_KEY_TEXT_REPLACE_MODE, down);
                    break;
                case SDLK_A:
                    if (ctrl_down) nk_input_key(ctx, NK_KEY_TEXT_SELECT_ALL, down);
                    break;
                case SDLK_LEFT:
                    nk_input_key(ctx, ctrl_down ? NK_KEY_TEXT_WORD_LEFT : NK_KEY_LEFT, down);
                    break;
                case SDLK_RIGHT:
                    nk_input_key(ctx, ctrl_down ? NK_KEY_TEXT_WORD_RIGHT : NK_KEY_RIGHT, down);
                    break;
            }
            return true;
        }
        case SDL_EVENT_MOUSE_BUTTON_UP:
        case SDL_EVENT_MOUSE_BUTTON_DOWN: {
            bool down = (evt->type == SDL_EVENT_MOUSE_BUTTON_DOWN);
            const int x = (int)evt->button.x;
            const int y = (int)evt->button.y;
            switch (evt->button.button) {
                case SDL_BUTTON_LEFT:
                    if (evt->button.clicks > 1) nk_input_button(ctx, NK_BUTTON_DOUBLE, x, y, down);
                    nk_input_button(ctx, NK_BUTTON_LEFT, x, y, down);
                    break;
                case SDL_BUTTON_MIDDLE: nk_input_button(ctx, NK_BUTTON_MIDDLE, x, y, down); break;
                case SDL_BUTTON_RIGHT:  nk_input_button(ctx, NK_BUTTON_RIGHT, x, y, down); break;
                case SDL_BUTTON_X1:     nk_input_button(ctx, NK_BUTTON_X1, x, y, down); break;
                case SDL_BUTTON_X2:     nk_input_button(ctx, NK_BUTTON_X2, x, y, down); break;
            }
            return true;
        }
        case SDL_EVENT_MOUSE_MOTION:
            if (ctx->input.mouse.grabbed) {
                int x = (int)ctx->input.mouse.prev.x;
                int y = (int)ctx->input.mouse.prev.y;
                nk_input_motion(ctx, x + (int)evt->motion.xrel, y + (int)evt->motion.yrel);
            } else {
                nk_input_motion(ctx, (int)evt->motion.x, (int)evt->motion.y);
            }
            return true;
        case SDL_EVENT_TEXT_INPUT: {
            nk_glyph glyph;
            memcpy(glyph, evt->text.text, NK_UTF_SIZE);
            nk_input_glyph(ctx, glyph);
            return true;
        }
        case SDL_EVENT_MOUSE_WHEEL:
            nk_input_scroll(ctx, nk_vec2(evt->wheel.x, evt->wheel.y));
            return true;

        case SDL_EVENT_WINDOW_RESIZED:
            nk_set_display_size(ctx, (float)evt->window.data1, (float)evt->window.data2);
            return true;

    } // end switch(event type)

    return false;
}

NK_API void nk_sdl_shutdown(void) {
    SDL_WaitForGPUIdle(sdl.gpu.device);
    nk_font_atlas_clear(&sdl.atlas);
    nk_free(&sdl.ctx);
    nk_buffer_free(&sdl.gpu.cmds);
    SDL_ReleaseGPUGraphicsPipeline(sdl.gpu.device, sdl.gpu.pipeline);
    SDL_ReleaseGPUSampler(sdl.gpu.device, sdl.gpu.sampler);
    SDL_ReleaseGPUTexture(sdl.gpu.device, sdl.gpu.font_texture);
    SDL_ReleaseGPUBuffer(sdl.gpu.device, sdl.gpu.vertex_buffer);
    SDL_ReleaseGPUBuffer(sdl.gpu.device, sdl.gpu.index_buffer);
    SDL_ReleaseGPUTransferBuffer(sdl.gpu.device, sdl.gpu.transfer_buffer);
    memset(&sdl, 0, sizeof(sdl));
}

#endif // NK_SDL_GPU_IMPLEMENTATION