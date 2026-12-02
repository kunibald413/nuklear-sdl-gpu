# nuklear-sdl-gpu

single-header backend and demo for [Nuklear](https://github.com/Immediate-Mode-UI/Nuklear) using the [SDL3 GPU API](https://wiki.libsdl.org/SDL3/CategoryGPU).

## build & run

tested on Windows using the **MSYS2 UCRT64** terminal: Nuklear 4.13.4 | SDL 3.5.0 GPU (direct3d12)

```bash
git clone --recurse-submodules https://github.com/kunibald413/nuklear-sdl-gpu
cd nuklear-sdl-gpu
./run.sh   # build & run
```

## overview

similar to [vulkan example](https://github.com/Immediate-Mode-UI/Nuklear/tree/c8bfb4df1298c89/demo/sdl_vulkan)

- `src/nk_sdl_gpu.h` backend (`#define NK_SDL_GPU_IMPLEMENTATION`)
- `src/main.c` demo app, custom texture loading

## shader

prebuilt `shadercross` binaries here: [nightly builds](https://nightly.link/libsdl-org/SDL_shadercross/workflows/main/main) or [GitHub Actions artifacts](https://github.com/libsdl-org/SDL_shadercross/actions).

compile:

```bash
cd shaders
./compile_shaders.sh
```

## credits

- [Nuklear](https://github.com/immediate-mode-ui/nuklear)
- [SDL](https://github.com/libsdl-org/SDL)
- [SDL_gpu_examples](https://github.com/TheSpydog/SDL_gpu_examples)
- [SDL_shadercross](https://github.com/libsdl-org/SDL_shadercross)
