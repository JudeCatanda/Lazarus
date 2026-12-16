#include <stb_image.h>
#include "Images.hpp"

static Image Wrap(stbi_uc* px, int w, int h, bool srgb) {
    Image img;
    if (!px) return img;
    img.width = w; img.height = h; img.srgb = srgb;
    img.rgba.assign(px, px + (size_t)w * h * 4);
    stbi_image_free(px);
    return img;
}

Image Image::FromFile(const char* path, bool srgb) {
    int w = 0, h = 0, n = 0;
    stbi_uc* px = stbi_load(path, &w, &h, &n, 4);
    return Wrap(px, w, h, srgb);
}

Image Image::FromMemory(const void* data, size_t size, bool srgb) {
    int w = 0, h = 0, n = 0;
    stbi_uc* px = stbi_load_from_memory((const stbi_uc*)data, (int)size, &w, &h, &n, 4);
    return Wrap(px, w, h, srgb);
}
