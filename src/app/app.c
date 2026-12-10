#include "app.h"
#include "game.h"

#include <stdio.h>

int app_run(int argc, char **argv)
{
    return tv_game_run(argc, argv);
}

int app_init_video(void)
{
    if (SDL_Init(SDL_INIT_VIDEO)) return 1;
    fprintf(stderr, "SDL init: %s\n", SDL_GetError());
    return 0;
}

int app_create_renderer(int width, int height, int hidden, int software,
                        SDL_Window **window, SDL_Renderer **renderer)
{
    *window = SDL_CreateWindow("Velocitor", width, height,
                               hidden ? SDL_WINDOW_HIDDEN : SDL_WINDOW_FULLSCREEN | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    if (!*window) {
        fprintf(stderr, "Cannot create window: %s\n", SDL_GetError());
        return 0;
    }
#ifndef __APPLE__
    /* The desktop targets run the GPU renderer on Vulkan; macOS has no Vulkan
       ICD and comes up on Metal instead. */
    if (!SDL_SetHintWithPriority("SDL_GPU_DRIVER", "vulkan", SDL_HINT_OVERRIDE)) {
        fprintf(stderr, "Cannot select the Vulkan GPU driver: %s\n", SDL_GetError());
        return 0;
    }
#endif
    if (!SDL_SetHintWithPriority(SDL_HINT_RENDER_DRIVER, software ? "software" : "gpu",
                                 SDL_HINT_OVERRIDE)) {
        fprintf(stderr, "Cannot select renderer driver: %s\n", SDL_GetError());
        return 0;
    }
    {
        SDL_PropertiesID props = SDL_CreateProperties();
        int ok;
        if (!props) {
            fprintf(stderr, "Cannot create renderer properties: %s\n", SDL_GetError());
            return 0;
        }
        ok = SDL_SetPointerProperty(props, SDL_PROP_RENDERER_CREATE_WINDOW_POINTER, *window)
          && SDL_SetStringProperty(props, SDL_PROP_RENDERER_CREATE_NAME_STRING,
                                   software ? "software" : "gpu")
          && (software
              || SDL_SetBooleanProperty(props,
#ifdef __APPLE__
                  SDL_PROP_RENDERER_CREATE_GPU_SHADERS_MSL_BOOLEAN, true)
#else
                  SDL_PROP_RENDERER_CREATE_GPU_SHADERS_SPIRV_BOOLEAN, true)
#endif
          );
        if (ok) *renderer = SDL_CreateRendererWithProperties(props);
        SDL_DestroyProperties(props);
        if (!ok || !*renderer) {
            fprintf(stderr, "Cannot create %s renderer: %s\n",
                    software ? "test software" : "GPU", SDL_GetError());
            return 0;
        }
    }
    return 1;
}

void app_shutdown(SDL_Window *window, SDL_Renderer *renderer)
{
    if (renderer) SDL_DestroyRenderer(renderer);
    if (window) SDL_DestroyWindow(window);
    SDL_Quit();
}
