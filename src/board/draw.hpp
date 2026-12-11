#pragma once

#include <SDL.h>

namespace board {

void fill(SDL_Renderer* r, SDL_Rect rc, SDL_Color c);
void round_rect(SDL_Renderer* r, SDL_Rect rc, int radius, SDL_Color c);
void round_frame(SDL_Renderer* r, SDL_Rect rc, int radius, int thick, SDL_Color c);
void disc(SDL_Renderer* r, float cx, float cy, float rad, SDL_Color c);
void ring(SDL_Renderer* r, float cx, float cy, float rad, float thick, SDL_Color c);
void line(SDL_Renderer* r, float x0, float y0, float x1, float y1, float thick, SDL_Color c);
// Diagonal hatching inside rc: "this tile is not telling you anything".
void hatch(SDL_Renderer* r, SDL_Rect rc, int spacing, SDL_Color c);
SDL_Color mix(SDL_Color a, SDL_Color b, float t);

}  // namespace board
