#include "cover.h"

void cover_fit(int sw, int sh, int box, int *w, int *h)
{
    int side = sw > sh ? sw : sh;

    *w = *h = 0;
    if (sw <= 0 || sh <= 0 || box <= 0)
        return;
    // Rounded, never 0 for very thin images
    *w = (int)(((long)sw * box + side / 2) / side);
    *h = (int)(((long)sh * box + side / 2) / side);
    if (*w < 1)
        *w = 1;
    if (*h < 1)
        *h = 1;
}

#if SP_UI_AVCODEC

#include <libavcodec/avcodec.h>
#include <libavutil/pixfmt.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

// libavcodec handles progressive and Exif JPEGs and every PNG flavour, LVGL's tjpgd
// does not. The image has no libswscale, so the scaling is done here.

static enum AVCodecID codec_of(const uint8_t *d, size_t n)
{
    static const uint8_t png[8] = { 0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n' };

    if (n > 3 && d[0] == 0xFF && d[1] == 0xD8)
        return AV_CODEC_ID_MJPEG;
    if (n > sizeof(png) && !memcmp(d, png, sizeof(png)))
        return AV_CODEC_ID_PNG;
    return AV_CODEC_ID_NONE;
}

static int clamp8(int v)
{
    return v < 0 ? 0 : v > 255 ? 255 : v;
}

// One source pixel as RGB, BT.601. JPEG (yuvj) is full range, plain yuv is limited range.
static int pixel(const AVFrame *f, int x, int y, int *r, int *g, int *b)
{
    const uint8_t *p;
    int Y, U, V, sx = 0, sy = 0;
    bool full = true;

    switch (f->format) {
    case AV_PIX_FMT_YUV420P:
        full = false;
        /* fall through */
    case AV_PIX_FMT_YUVJ420P:
        sx = sy = 1;
        break;
    case AV_PIX_FMT_YUV422P:
        full = false;
        /* fall through */
    case AV_PIX_FMT_YUVJ422P:
        sx = 1;
        break;
    case AV_PIX_FMT_YUV444P:
        full = false;
        /* fall through */
    case AV_PIX_FMT_YUVJ444P:
        break;
    case AV_PIX_FMT_GRAY8:
        *r = *g = *b = f->data[0][y * f->linesize[0] + x];
        return 0;
    case AV_PIX_FMT_YA8:
        p = f->data[0] + y * f->linesize[0] + x * 2;
        *r = *g = *b = p[0] * p[1] / 255; // over black
        return 0;
    case AV_PIX_FMT_RGB24:
        p = f->data[0] + y * f->linesize[0] + x * 3;
        *r = p[0], *g = p[1], *b = p[2];
        return 0;
    case AV_PIX_FMT_RGBA:
        p = f->data[0] + y * f->linesize[0] + x * 4;
        *r = p[0] * p[3] / 255, *g = p[1] * p[3] / 255, *b = p[2] * p[3] / 255;
        return 0;
    case AV_PIX_FMT_PAL8: {
        uint32_t c = ((const uint32_t *)f->data[1])[f->data[0][y * f->linesize[0] + x]];
        int a = (int)(c >> 24);

        *r = (int)((c >> 16) & 0xff) * a / 255;
        *g = (int)((c >> 8) & 0xff) * a / 255;
        *b = (int)(c & 0xff) * a / 255;
        return 0;
    }
    default:
        return -1;
    }
    Y = f->data[0][y * f->linesize[0] + x];
    U = f->data[1][(y >> sy) * f->linesize[1] + (x >> sx)] - 128;
    V = f->data[2][(y >> sy) * f->linesize[2] + (x >> sx)] - 128;
    if (!full) {
        Y = (Y - 16) * 255 / 219;
        U = U * 255 / 224;
        V = V * 255 / 224;
    }
    *r = clamp8(Y + (1436 * V) / 1024);
    *g = clamp8(Y - (352 * U + 731 * V) / 1024);
    *b = clamp8(Y + (1815 * U) / 1024);
    return 0;
}

// Box filter the whole frame down (or up) to w x h, RGB565 little endian
static uint8_t *scale(const AVFrame *f, int w, int h)
{
    uint16_t *out;
    int r, g, b;

    if (w <= 0 || h <= 0 || pixel(f, 0, 0, &r, &g, &b) < 0)
        return NULL;
    out = malloc((size_t)w * (size_t)h * 2);
    if (!out)
        return NULL;
    for (int dy = 0; dy < h; dy++) {
        int ya = (int)((long)dy * f->height / h), yb = (int)((long)(dy + 1) * f->height / h);

        if (yb <= ya)
            yb = ya + 1;
        for (int dx = 0; dx < w; dx++) {
            int xa = (int)((long)dx * f->width / w), xb = (int)((long)(dx + 1) * f->width / w);
            long sr = 0, sg = 0, sb = 0, cnt = 0;

            if (xb <= xa)
                xb = xa + 1;
            for (int y = ya; y < yb; y++)
                for (int x = xa; x < xb; x++, cnt++) {
                    pixel(f, x, y, &r, &g, &b);
                    sr += r, sg += g, sb += b;
                }
            r = (int)(sr / cnt), g = (int)(sg / cnt), b = (int)(sb / cnt);
            out[dy * w + dx] = (uint16_t)((r >> 3) << 11 | (g >> 2) << 5 | (b >> 3));
        }
    }
    return (uint8_t *)out;
}

uint8_t *cover_decode(const uint8_t *data, size_t len, int box, int *w, int *h)
{
    enum AVCodecID id = codec_of(data, len);
    const AVCodec *codec = id != AV_CODEC_ID_NONE ? avcodec_find_decoder(id) : NULL;
    AVCodecContext *ctx = NULL;
    AVPacket *pkt = NULL;
    AVFrame *frame = NULL;
    uint8_t *buf, *out = NULL;
    int ret;

    *w = *h = 0;
    if (!codec)
        return NULL;
    ctx = avcodec_alloc_context3(codec);
    pkt = av_packet_alloc();
    frame = av_frame_alloc();
    if (!ctx || !pkt || !frame || avcodec_open2(ctx, codec, NULL) < 0)
        goto done;
    // Decoders read up to AV_INPUT_BUFFER_PADDING_SIZE past the end, it must be zeroed
    buf = av_malloc(len + AV_INPUT_BUFFER_PADDING_SIZE);
    if (!buf)
        goto done;
    memcpy(buf, data, len);
    memset(buf + len, 0, AV_INPUT_BUFFER_PADDING_SIZE);
    if (av_packet_from_data(pkt, buf, (int)len) < 0) {
        av_free(buf);
        goto done;
    }
    if (avcodec_send_packet(ctx, pkt) < 0)
        goto done;
    ret = avcodec_receive_frame(ctx, frame);
    if (ret == AVERROR(EAGAIN)) {
        // A single image: flush to get it out
        avcodec_send_packet(ctx, NULL);
        ret = avcodec_receive_frame(ctx, frame);
    }
    if (ret == 0) {
        cover_fit(frame->width, frame->height, box, w, h);
        out = scale(frame, *w, *h);
        if (!out)
            *w = *h = 0;
    }
done:
    av_frame_free(&frame);
    av_packet_free(&pkt);
    avcodec_free_context(&ctx);
    return out;
}

#else

uint8_t *cover_decode(const uint8_t *data, size_t len, int box, int *w, int *h)
{
    (void)data;
    (void)len;
    (void)box;
    *w = *h = 0;
    return NULL;
}

#endif
