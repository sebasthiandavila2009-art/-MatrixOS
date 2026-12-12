/* MatrixOS app library: TrueType fonts (see ttf.c). */
#ifndef TTF_H
#define TTF_H

struct ttf_font;

struct ttf_glyph
{
    int w, h;                   /* the bitmap */
    int left, top;              /* where it goes from the pen (top: from the baseline, negative = above) */
    int advance;                /* how far the pen moves, in 1/64 pixels */
    unsigned char *alpha;       /* w x h coverage (0 = none), malloc'd */
};

struct ttf_font *ttf_open(const unsigned char *data, unsigned int len);    /* data must stay */
void ttf_close(struct ttf_font *f);
void ttf_metrics(const struct ttf_font *f, int px, int *ascent, int *descent, int *gap);
int ttf_advance(const struct ttf_font *f, int codepoint, int px);           /* 1/64 pixels */
int ttf_glyph(const struct ttf_font *f, int codepoint, int px, struct ttf_glyph *out);

#endif
