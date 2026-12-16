#pragma once
/*
 * Image.hpp - decoded image (CPU side). Uses stb_image internally.
 *
 * WHAT IT IS
 *   A plain picture in RAM: width, height, and the pixels. It never talks to
 *   the GPU. You upload it to Sokol yourself (see "Upload" below).
 *
 * QUICK START
 *   Image img = Image::FromFile("assets/wall.png");
 *   if (!img.Ok()) { // file missing or not a valid image }
 *
 *   // pixels are ALWAYS RGBA, 8 bits per channel (4 bytes per pixel),
 *   // no matter what the source file was (jpg, png, 3-channel, grayscale...)
 *   img.width, img.height, img.rgba.data(), img.rgba.size()
 *
 *   // image already in memory (for example inside a .glb or a pak file)
 *   Image img2 = Image::FromMemory(bytes, byteCount);
 *
 * SRGB OR NOT?
 *   Color pictures (albedo, UI, sprites)        -> srgb = true  (default)
 *   Data pictures (normal, roughness, masks)    -> srgb = false
 *   Pick wrong and colors look washed out or too dark.
 *
 * UPLOAD (Sokol)
 *   sg_image_desc d{};
 *   d.width  = img.width;
 *   d.height = img.height;
 *   d.pixel_format = img.srgb ? SG_PIXELFORMAT_SRGB8A8 : SG_PIXELFORMAT_RGBA8;
 *   d.data.mip_levels[0] = { img.rgba.data(), img.rgba.size() };
 *   sg_image tex = sg_make_image(&d);
 *   // After this the GPU has its own copy, so you can let `img` go out of scope.
 *
 * NOTES
 *   - Supported formats are whatever stb_image supports (png, jpg, bmp, tga, gif, ...).
 *   - Do NOT call stbi_set_flip_vertically_on_load. glTF and stb already agree
 *     on where "up" is.
 *   - Mipmaps are not generated. Sokol does not do it for you either.
 *   - Safe to call from a worker thread (no global state used here).
 */
#include <cstdint>
#include <vector>

struct Image {
    int  width  = 0;
    int  height = 0;

    /** true = color data (use an SRGB8A8 texture), false = raw numbers (RGBA8). */
    bool srgb = true;

    /** Pixels, row by row, top row first. Size is always width * height * 4. */
    std::vector<uint8_t> rgba;

    /** True if the image decoded correctly and has pixels. Check this after loading. */
    bool Ok() const noexcept { return width > 0 && !rgba.empty(); }

    /** Size of the pixel data in bytes. */
    size_t Bytes() const noexcept { return rgba.size(); }

    /**
     * Load and decode an image file.
     * @param path  file path, for example "assets/wall.png"
     * @param srgb  true for color images, false for normal/roughness-type data
     * @return      an Image. If loading failed, Ok() is false and width/height are 0.
     */
    static Image FromFile(const char* path, bool srgb = true);

    /**
     * Decode an image that is already in memory (the whole png/jpg file, not raw pixels).
     * The bytes are only read during the call, so you can free them afterwards.
     * @param data  pointer to the encoded file bytes
     * @param size  number of bytes
     * @param srgb  true for color images, false for data images
     * @return      an Image. If decoding failed, Ok() is false.
     */
    static Image FromMemory(const void* data, size_t size, bool srgb = true);
};
