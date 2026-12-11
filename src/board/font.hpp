// Text for the board: stb_truetype rasterising Red Hat Display/Text (OFL)
// into SDL textures, cached per string, size and colour.
#pragma once

#include <SDL.h>

#include <map>
#include <string>
#include <vector>

namespace board {

class Font {
public:
    ~Font();
    bool load(const std::string& path);
    // Draws text with its top-left at (x, y). Returns the width drawn.
    int draw(SDL_Renderer* r, const std::string& s, float px, SDL_Color c, int x, int y);
    int width(const std::string& s, float px);
    int line_height(float px) const;
    void clear_cache();

private:
    struct Entry {
        SDL_Texture* tex;
        int w, h;
    };
    std::vector<unsigned char> data_;
    void* info_ = nullptr;  // stbtt_fontinfo
    std::map<std::string, Entry> cache_;
};

}  // namespace board
