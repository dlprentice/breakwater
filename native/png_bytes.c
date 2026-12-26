#include <png.h>
#include <stdint.h>
#include <string.h>

typedef struct { const uint8_t *data; size_t left; } Input;

static void decode(png_structp png, png_bytep out, size_t size) {
    Input *in = png_get_io_ptr(png);
    if (size > in->left) png_error(png, "Incomplete PNG data");
    memcpy(out, in->data, size);
    in->data += size;
    in->left -= size;
}

// Decode the stored samples without applying gamma. glTF assigns the transfer
// function to the slot. One image may serve as both colour and linear data.
int bw_png_bytes(const uint8_t *data, size_t n, uint32_t w, uint32_t h, uint8_t *out) {
    png_structp png = png_create_read_struct(PNG_LIBPNG_VER_STRING, NULL, NULL, NULL);
    if (!png) return 0;
    png_infop info = png_create_info_struct(png);
    if (!info || setjmp(png_jmpbuf(png))) {
        png_destroy_read_struct(&png, &info, NULL);
        return 0;
    }
    Input in = {data,n};
    png_set_read_fn(png, &in, decode);
    png_read_info(png, info);
    if (png_get_image_width(png, info)!=w || png_get_image_height(png, info)!=h)
        png_error(png, "Unexpected PNG size");
    int color=png_get_color_type(png,info), depth=png_get_bit_depth(png,info);
    if (depth==16) png_set_strip_16(png);
    if (color==PNG_COLOR_TYPE_PALETTE) png_set_palette_to_rgb(png);
    if (color==PNG_COLOR_TYPE_GRAY && depth<8) png_set_expand_gray_1_2_4_to_8(png);
    if (png_get_valid(png,info,PNG_INFO_tRNS)) png_set_tRNS_to_alpha(png);
    else if (!(color & PNG_COLOR_MASK_ALPHA)) png_set_add_alpha(png,255,PNG_FILLER_AFTER);
    if (color==PNG_COLOR_TYPE_GRAY || color==PNG_COLOR_TYPE_GRAY_ALPHA) png_set_gray_to_rgb(png);
    int passes=png_set_interlace_handling(png);
    png_read_update_info(png, info);
    if (png_get_rowbytes(png,info)!=4*w) png_error(png,"Expected four channels");
    for (int p=0;p<passes;++p)
        for (uint32_t y=0;y<h;++y)
            png_read_row(png,out+4*(size_t)y*w,NULL);
    png_read_end(png,NULL);
    png_destroy_read_struct(&png,&info,NULL);
    return 1;
}
