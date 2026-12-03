#ifndef VELOCITOR_APP_H
#define VELOCITOR_APP_H

#include <SDL3/SDL.h>

int app_run(int argc, char **argv);
int app_init_video(void);
int app_create_renderer(int width, int height, int hidden, int software,
                        SDL_Window **window, SDL_Renderer **renderer);
void app_shutdown(SDL_Window *window, SDL_Renderer *renderer);

#endif
