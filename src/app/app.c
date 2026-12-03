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
    if (!SDL_SetHintWithPriority("SDL_GPU_DRIVER", "vulkan", SDL_HINT_OVERRIDE)
        || !SDL_SetHintWithPriority(SDL_HINT_RENDER_DRIVER, software ? "software" : "gpu",
                                    SDL_HINT_OVERRIDE)) {
        fprintf(stderr, "Cannot select Vulkan renderer: %s\n", SDL_GetError());
        return 0;
    }
    *renderer = SDL_CreateRenderer(*window, software ? "software" : "gpu");
    if (!*renderer) {
        fprintf(stderr, "Cannot create %s renderer: %s\n",
                software ? "test software" : "Vulkan GPU", SDL_GetError());
        return 0;
    }
    return 1;
}

void app_shutdown(SDL_Window *window, SDL_Renderer *renderer)
{
    if (renderer) SDL_DestroyRenderer(renderer);
    if (window) SDL_DestroyWindow(window);
    SDL_Quit();
}
