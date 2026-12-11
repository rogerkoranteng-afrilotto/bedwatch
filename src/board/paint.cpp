#include "draw.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

namespace board {

SDL_Color mix(SDL_Color a, SDL_Color b, float t) {
    auto m = [t](Uint8 x, Uint8 y) { return static_cast<Uint8>(x + (y - x) * t); };
    return {m(a.r, b.r), m(a.g, b.g), m(a.b, b.b), m(a.a, b.a)};
}

void fill(SDL_Renderer* r, SDL_Rect rc, SDL_Color c) {
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(r, c.r, c.g, c.b, c.a);
    SDL_RenderFillRect(r, &rc);
}

static void fan(SDL_Renderer* r, float cx, float cy, float rad, float a0, float a1, SDL_Color c,
                std::vector<SDL_Vertex>& v) {
    const int n = std::max(6, static_cast<int>(rad * (a1 - a0) / 2.0f));
    for (int i = 0; i < n; ++i) {
        const float t0 = a0 + (a1 - a0) * i / n, t1 = a0 + (a1 - a0) * (i + 1) / n;
        v.push_back({{cx, cy}, c, {0, 0}});
        v.push_back({{cx + rad * std::cos(t0), cy + rad * std::sin(t0)}, c, {0, 0}});
        v.push_back({{cx + rad * std::cos(t1), cy + rad * std::sin(t1)}, c, {0, 0}});
    }
    (void)r;
}

void disc(SDL_Renderer* r, float cx, float cy, float rad, SDL_Color c) {
    std::vector<SDL_Vertex> v;
    fan(r, cx, cy, rad, 0, 6.2831853f, c, v);
    SDL_RenderGeometry(r, nullptr, v.data(), static_cast<int>(v.size()), nullptr, 0);
}

void ring(SDL_Renderer* r, float cx, float cy, float rad, float thick, SDL_Color c) {
    std::vector<SDL_Vertex> v;
    const int n = std::max(24, static_cast<int>(rad));
    for (int i = 0; i < n; ++i) {
        const float t0 = 6.2831853f * i / n, t1 = 6.2831853f * (i + 1) / n;
        const SDL_FPoint a{cx + rad * std::cos(t0), cy + rad * std::sin(t0)};
        const SDL_FPoint b{cx + rad * std::cos(t1), cy + rad * std::sin(t1)};
        const SDL_FPoint ai{cx + (rad - thick) * std::cos(t0), cy + (rad - thick) * std::sin(t0)};
        const SDL_FPoint bi{cx + (rad - thick) * std::cos(t1), cy + (rad - thick) * std::sin(t1)};
        v.push_back({a, c, {0, 0}}); v.push_back({b, c, {0, 0}}); v.push_back({ai, c, {0, 0}});
        v.push_back({b, c, {0, 0}}); v.push_back({bi, c, {0, 0}}); v.push_back({ai, c, {0, 0}});
    }
    SDL_RenderGeometry(r, nullptr, v.data(), static_cast<int>(v.size()), nullptr, 0);
}

void round_rect(SDL_Renderer* r, SDL_Rect rc, int rad, SDL_Color c) {
    rad = std::min({rad, rc.w / 2, rc.h / 2});
    fill(r, {rc.x + rad, rc.y, rc.w - 2 * rad, rc.h}, c);
    fill(r, {rc.x, rc.y + rad, rad, rc.h - 2 * rad}, c);
    fill(r, {rc.x + rc.w - rad, rc.y + rad, rad, rc.h - 2 * rad}, c);
    std::vector<SDL_Vertex> v;
    const float R = static_cast<float>(rad);
    fan(r, rc.x + R, rc.y + R, R, 3.14159265f, 4.71238898f, c, v);
    fan(r, rc.x + rc.w - R, rc.y + R, R, 4.71238898f, 6.2831853f, c, v);
    fan(r, rc.x + rc.w - R, rc.y + rc.h - R, R, 0, 1.5707963f, c, v);
    fan(r, rc.x + R, rc.y + rc.h - R, R, 1.5707963f, 3.14159265f, c, v);
    SDL_RenderGeometry(r, nullptr, v.data(), static_cast<int>(v.size()), nullptr, 0);
}

void round_frame(SDL_Renderer* r, SDL_Rect rc, int rad, int t, SDL_Color c) {
    line(r, rc.x + rad, rc.y + t / 2.0f, rc.x + rc.w - rad, rc.y + t / 2.0f, t, c);
    line(r, rc.x + rad, rc.y + rc.h - t / 2.0f, rc.x + rc.w - rad, rc.y + rc.h - t / 2.0f, t, c);
    line(r, rc.x + t / 2.0f, rc.y + rad, rc.x + t / 2.0f, rc.y + rc.h - rad, t, c);
    line(r, rc.x + rc.w - t / 2.0f, rc.y + rad, rc.x + rc.w - t / 2.0f, rc.y + rc.h - rad, t, c);
    std::vector<SDL_Vertex> v;
    const float R = static_cast<float>(rad);
    const float cxs[4] = {rc.x + R, rc.x + rc.w - R, rc.x + rc.w - R, rc.x + R};
    const float cys[4] = {rc.y + R, rc.y + R, rc.y + rc.h - R, rc.y + rc.h - R};
    const float a0s[4] = {3.14159265f, 4.71238898f, 0, 1.5707963f};
    for (int k = 0; k < 4; ++k) {
        const int n = 10;
        for (int i = 0; i < n; ++i) {
            const float t0 = a0s[k] + 1.5707963f * i / n, t1 = a0s[k] + 1.5707963f * (i + 1) / n;
            const SDL_FPoint a{cxs[k] + R * std::cos(t0), cys[k] + R * std::sin(t0)};
            const SDL_FPoint b{cxs[k] + R * std::cos(t1), cys[k] + R * std::sin(t1)};
            const SDL_FPoint ai{cxs[k] + (R - t) * std::cos(t0), cys[k] + (R - t) * std::sin(t0)};
            const SDL_FPoint bi{cxs[k] + (R - t) * std::cos(t1), cys[k] + (R - t) * std::sin(t1)};
            v.push_back({a, c, {0, 0}}); v.push_back({b, c, {0, 0}}); v.push_back({ai, c, {0, 0}});
            v.push_back({b, c, {0, 0}}); v.push_back({bi, c, {0, 0}}); v.push_back({ai, c, {0, 0}});
        }
    }
    SDL_RenderGeometry(r, nullptr, v.data(), static_cast<int>(v.size()), nullptr, 0);
}

void line(SDL_Renderer* r, float x0, float y0, float x1, float y1, float t, SDL_Color c) {
    const float dx = x1 - x0, dy = y1 - y0, len = std::hypot(dx, dy);
    if (len < 0.01f) return;
    const float nx = -dy / len * t / 2, ny = dx / len * t / 2;
    SDL_Vertex v[6] = {{{x0 + nx, y0 + ny}, c, {0, 0}}, {{x1 + nx, y1 + ny}, c, {0, 0}}, {{x1 - nx, y1 - ny}, c, {0, 0}},
                       {{x0 + nx, y0 + ny}, c, {0, 0}}, {{x1 - nx, y1 - ny}, c, {0, 0}}, {{x0 - nx, y0 - ny}, c, {0, 0}}};
    SDL_RenderGeometry(r, nullptr, v, 6, nullptr, 0);
}

void hatch(SDL_Renderer* r, SDL_Rect rc, int s, SDL_Color c) {
    SDL_RenderSetClipRect(r, &rc);
    for (int k = -rc.h; k < rc.w; k += s)
        line(r, rc.x + k, rc.y + rc.h, rc.x + k + rc.h, rc.y, 2.0f, c);
    SDL_RenderSetClipRect(r, nullptr);
}

}  // namespace board
