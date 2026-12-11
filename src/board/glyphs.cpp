#define STB_TRUETYPE_IMPLEMENTATION
#include "stb_truetype.h"

#include "font.hpp"

#include <cmath>
#include <fstream>
#include <iterator>

namespace board {

namespace {
// Minimal UTF-8 decode: the board only uses Latin text plus a few symbols.
std::vector<int> codepoints(const std::string& s) {
    std::vector<int> out;
    for (size_t i = 0; i < s.size();) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        int cp = c, n = 1;
        if (c >= 0xF0) { cp = c & 0x07; n = 4; }
        else if (c >= 0xE0) { cp = c & 0x0F; n = 3; }
        else if (c >= 0xC0) { cp = c & 0x1F; n = 2; }
        for (int k = 1; k < n && i + k < s.size(); ++k) cp = (cp << 6) | (static_cast<unsigned char>(s[i + k]) & 0x3F);
        out.push_back(cp);
        i += n;
    }
    return out;
}
stbtt_fontinfo* F(void* p) { return static_cast<stbtt_fontinfo*>(p); }
}  // namespace

Font::~Font() {
    clear_cache();
    delete F(info_);
}

bool Font::load(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    data_.assign(std::istreambuf_iterator<char>(f), {});
    info_ = new stbtt_fontinfo;
    return stbtt_InitFont(F(info_), data_.data(), stbtt_GetFontOffsetForIndex(data_.data(), 0)) != 0;
}

void Font::clear_cache() {
    for (auto& kv : cache_) SDL_DestroyTexture(kv.second.tex);
    cache_.clear();
}

int Font::line_height(float px) const {
    int asc, desc, gap;
    stbtt_GetFontVMetrics(F(info_), &asc, &desc, &gap);
    const float sc = stbtt_ScaleForPixelHeight(F(info_), px);
    return static_cast<int>(std::ceil((asc - desc) * sc));
}

int Font::width(const std::string& s, float px) {
    const float sc = stbtt_ScaleForPixelHeight(F(info_), px);
    float x = 0;
    auto cps = codepoints(s);
    for (size_t i = 0; i < cps.size(); ++i) {
        int adv, lsb;
        stbtt_GetCodepointHMetrics(F(info_), cps[i], &adv, &lsb);
        x += adv * sc;
        if (i + 1 < cps.size()) x += sc * stbtt_GetCodepointKernAdvance(F(info_), cps[i], cps[i + 1]);
    }
    return static_cast<int>(std::ceil(x));
}

int Font::draw(SDL_Renderer* r, const std::string& s, float px, SDL_Color c, int x, int y) {
    if (s.empty()) return 0;
    char key[64];
    snprintf(key, sizeof key, "|%.1f|%02x%02x%02x%02x", px, c.r, c.g, c.b, c.a);
    const std::string k = s + key;
    auto it = cache_.find(k);
    if (it == cache_.end()) {
        if (cache_.size() > 600) clear_cache();
        const float sc = stbtt_ScaleForPixelHeight(F(info_), px);
        int asc, desc, gap;
        stbtt_GetFontVMetrics(F(info_), &asc, &desc, &gap);
        const int base = static_cast<int>(std::round(asc * sc));
        const int w = width(s, px) + 2, h = line_height(px) + 2;
        std::vector<unsigned char> alpha(static_cast<size_t>(w) * h, 0);
        float pen = 0;
        auto cps = codepoints(s);
        for (size_t i = 0; i < cps.size(); ++i) {
            int x0, y0, x1, y1;
            stbtt_GetCodepointBitmapBox(F(info_), cps[i], sc, sc, &x0, &y0, &x1, &y1);
            const int gw = x1 - x0, gh = y1 - y0;
            if (gw > 0 && gh > 0) {
                std::vector<unsigned char> g(static_cast<size_t>(gw) * gh);
                stbtt_MakeCodepointBitmap(F(info_), g.data(), gw, gh, gw, sc, sc, cps[i]);
                const int ox = static_cast<int>(std::round(pen)) + x0, oy = base + y0;
                for (int yy = 0; yy < gh; ++yy)
                    for (int xx = 0; xx < gw; ++xx) {
                        const int X = ox + xx, Y = oy + yy;
                        if (X < 0 || Y < 0 || X >= w || Y >= h) continue;
                        unsigned char& d = alpha[static_cast<size_t>(Y) * w + X];
                        d = static_cast<unsigned char>(std::min(255, d + g[static_cast<size_t>(yy) * gw + xx]));
                    }
            }
            int adv, lsb;
            stbtt_GetCodepointHMetrics(F(info_), cps[i], &adv, &lsb);
            pen += adv * sc;
            if (i + 1 < cps.size()) pen += sc * stbtt_GetCodepointKernAdvance(F(info_), cps[i], cps[i + 1]);
        }
        SDL_Surface* surf = SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_ARGB8888);
        auto* px32 = static_cast<uint32_t*>(surf->pixels);
        for (int yy = 0; yy < h; ++yy)
            for (int xx = 0; xx < w; ++xx) {
                const uint32_t a = alpha[static_cast<size_t>(yy) * w + xx] * c.a / 255;
                px32[yy * (surf->pitch / 4) + xx] = (a << 24) | (c.r << 16) | (c.g << 8) | c.b;
            }
        SDL_Texture* tex = SDL_CreateTextureFromSurface(r, surf);
        SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
        SDL_FreeSurface(surf);
        it = cache_.emplace(k, Entry{tex, w, h}).first;
    }
    SDL_Rect dst{x, y, it->second.w, it->second.h};
    SDL_RenderCopy(r, it->second.tex, nullptr, &dst);
    return it->second.w - 2;
}

}  // namespace board
