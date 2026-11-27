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
#include <libavutil/pixdesc.h>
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

static int to8(unsigned v, int depth)
{
    return depth >= 8 ? (int)(v >> (depth - 8)) : (int)(v * 255 / ((1u << depth) - 1));
}

// Every RGB, YUV, grey and palette format of up to 16 bits, any chroma subsampling
static bool readable(const AVPixFmtDescriptor *d)
{
    return d && d->nb_components > 0 && d->comp[0].depth <= 16 &&
           !(d->flags & (AV_PIX_FMT_FLAG_HWACCEL | AV_PIX_FMT_FLAG_BAYER | AV_PIX_FMT_FLAG_FLOAT));
}

static bool subsampled(const AVPixFmtDescriptor *d, int c)
{
    return !(d->flags & AV_PIX_FMT_FLAG_RGB) && d->nb_components >= 3 && (c == 1 || c == 2);
}

// Source row y as 8 bit RGB, BT.601, alpha over black. line holds 4 * width samples.
static void row(const AVFrame *f, const AVPixFmtDescriptor *d, int y, uint16_t *line, uint8_t *rgb)
{
    int w = f->width, nc = d->nb_components, sh[4] = { 0 };
    bool full = f->color_range == AVCOL_RANGE_JPEG || !strncmp(d->name, "yuvj", 4);
    bool pal = d->flags & AV_PIX_FMT_FLAG_PAL;

    for (int c = 0; c < nc; c++) {
        bool sub = subsampled(d, c);
        int n = sub ? AV_CEIL_RSHIFT(w, d->log2_chroma_w) : w;
        uint16_t *l = line + c * w;

        sh[c] = sub ? d->log2_chroma_w : 0;
        av_read_image_line2(l, (const uint8_t **)f->data, f->linesize, d, 0,
                            sub ? y >> d->log2_chroma_h : y, c, n, 0, 2);
        if (!pal)
            for (int i = 0; i < n; i++)
                l[i] = (uint16_t)to8(l[i], d->comp[c].depth);
    }
    for (int x = 0; x < w; x++, rgb += 3) {
        int v[4] = { 0 }, r, g, b, a = 255;

        for (int c = 0; c < nc; c++)
            v[c] = line[c * w + (x >> sh[c])];
        if (pal) {
            uint32_t p = ((const uint32_t *)f->data[1])[line[x]];

            a = (int)(p >> 24), r = (int)(p >> 16 & 0xff), g = (int)(p >> 8 & 0xff), b = (int)(p & 0xff);
        } else if (d->flags & AV_PIX_FMT_FLAG_RGB) {
            r = v[0], g = v[1], b = v[2];
        } else if (nc < 3) {
            r = g = b = v[0];
        } else {
            int Y = v[0], U = v[1] - 128, V = v[2] - 128;

            if (!full) {
                Y = (Y - 16) * 255 / 219;
                U = U * 255 / 224;
                V = V * 255 / 224;
            }
            r = clamp8(Y + (1436 * V) / 1024);
            g = clamp8(Y - (352 * U + 731 * V) / 1024);
            b = clamp8(Y + (1815 * U) / 1024);
        }
        if ((d->flags & AV_PIX_FMT_FLAG_ALPHA) && !pal)
            a = v[nc - 1];
        rgb[0] = (uint8_t)(r * a / 255);
        rgb[1] = (uint8_t)(g * a / 255);
        rgb[2] = (uint8_t)(b * a / 255);
    }
}

// Box filter the whole frame down (or up) to w x h, RGB565 little endian
static uint8_t *scale(const AVFrame *f, int w, int h)
{
    const AVPixFmtDescriptor *d = av_pix_fmt_desc_get(f->format);
    uint16_t *line = NULL, *out = NULL;
    uint8_t *rgb = NULL;
    uint32_t *sum = NULL;

    if (w <= 0 || h <= 0 || !readable(d))
        return NULL;
    line = malloc((size_t)f->width * 4 * sizeof(*line));
    rgb = malloc((size_t)f->width * 3);
    sum = malloc((size_t)w * 4 * sizeof(*sum));
    out = malloc((size_t)w * (size_t)h * 2);
    if (!line || !rgb || !sum || !out) {
        free(out);
        out = NULL;
        goto done;
    }
    for (int dy = 0; dy < h; dy++) {
        int ya = (int)((long)dy * f->height / h), yb = (int)((long)(dy + 1) * f->height / h);

        if (yb <= ya)
            yb = ya + 1;
        memset(sum, 0, (size_t)w * 4 * sizeof(*sum));
        for (int y = ya; y < yb; y++) {
            row(f, d, y, line, rgb);
            for (int dx = 0; dx < w; dx++) {
                int xa = (int)((long)dx * f->width / w), xb = (int)((long)(dx + 1) * f->width / w);
                uint32_t *s = sum + dx * 4;

                if (xb <= xa)
                    xb = xa + 1;
                for (int x = xa; x < xb; x++) {
                    s[0] += rgb[x * 3];
                    s[1] += rgb[x * 3 + 1];
                    s[2] += rgb[x * 3 + 2];
                    s[3]++;
                }
            }
        }
        for (int dx = 0; dx < w; dx++) {
            const uint32_t *s = sum + dx * 4;
            unsigned r = s[0] / s[3], g = s[1] / s[3], b = s[2] / s[3];

            out[dy * w + dx] = (uint16_t)((r >> 3) << 11 | (g >> 2) << 5 | (b >> 3));
        }
    }
done:
    free(line);
    free(rgb);
    free(sum);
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
    if (ctx)
        ctx->err_recognition |= AV_EF_EXPLODE;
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
