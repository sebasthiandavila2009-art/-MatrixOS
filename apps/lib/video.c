/*
 * Video decoding for apps: pl_mpeg (phoboslab/pl_mpeg, MIT, see the
 * licence at the top of pl_mpeg/pl_mpeg.h) reads MPEG-1 video with MP2
 * sound. The file is read from the disk in pieces as it plays, so it can
 * be as big as the disk allows. Built with the x87 maths unit on.
 */
typedef __SIZE_TYPE__ size_t;
void *malloc(unsigned long n);
void free(void *p);
void *realloc(void *p, unsigned long n);

#define PLM_NO_STDIO
#define PLM_MALLOC(sz) malloc(sz)
#define PLM_FREE(p) free(p)
#define PLM_REALLOC(p, sz) realloc(p, sz)
#define PL_MPEG_IMPLEMENTATION
#include "pl_mpeg/pl_mpeg.h"
#include "video.h"

#include "../matrix.h"

static plm_t *plm = 0;
static plm_buffer_t *source = 0;
static char file_path[200];
static size_t file_pos;

static void load(plm_buffer_t *self, void *user)
{
    (void)user;
    if (self->discard_read_bytes)
        plm_buffer_discard_read_bytes(self);

    size_t room = self->capacity - self->length;
    int n = file_read_at(file_path, self->bytes + self->length, (int)room, (unsigned int)file_pos);
    if (n <= 0)
    {
        self->has_ended = TRUE;
        return;
    }
    self->length += (size_t)n;
    file_pos += (size_t)n;
}

static void seek(plm_buffer_t *self, size_t offset, void *user)
{
    (void)self;
    (void)user;
    file_pos = offset;
}

static size_t tell(plm_buffer_t *self, void *user)
{
    (void)self;
    (void)user;
    return file_pos;
}

void vid_close(void)
{
    if (plm)
        plm_destroy(plm);
    plm = 0;
    source = 0;
}

int vid_open(const char *path)
{
    vid_close();

    int size = file_info(path);
    if (size <= 0)
        return 0;

    int k = 0;
    for (; path[k] && k < (int)sizeof(file_path) - 1; k++)
        file_path[k] = path[k];
    file_path[k] = 0;
    file_pos = 0;

    source = plm_buffer_create_with_callbacks(load, seek, tell, (size_t)size, 0);
    if (!source)
        return 0;
    plm = plm_create_with_buffer(source, TRUE);
    if (!plm)
        return 0;

    if (!plm_probe(plm, 5000 * 1024) || !plm_get_num_video_streams(plm))
    {
        vid_close();
        return 0;
    }

    plm_set_loop(plm, FALSE);
    plm_set_audio_enabled(plm, plm_get_num_audio_streams(plm) > 0);
    return 1;
}

int vid_width(void) { return plm ? plm_get_width(plm) : 0; }
int vid_height(void) { return plm ? plm_get_height(plm) : 0; }
int vid_duration_ms(void) { return plm ? (int)(plm_get_duration(plm) * 1000.0) : 0; }
int vid_fps_x100(void) { return plm ? (int)(plm_get_framerate(plm) * 100.0) : 0; }
int vid_has_audio(void) { return plm && plm_get_num_audio_streams(plm) > 0; }
int vid_samplerate(void) { return plm ? plm_get_samplerate(plm) : 0; }
int vid_ended(void) { return !plm || plm_has_ended(plm); }

int vid_next_frame(unsigned int *out, int *ms, int draw)
{
    if (!plm)
        return 0;
    plm_frame_t *f = plm_decode_video(plm);
    if (!f)
        return 0;
    *ms = (int)(f->time * 1000.0);
    if (draw)
        plm_frame_to_bgra(f, (uint8_t *)out, (int)f->width * 4);    /* = 0xAARRGGBB in memory */
    return 1;
}

int vid_next_audio(short *out, int *ms)
{
    if (!plm || !vid_has_audio())
        return 0;
    plm_samples_t *s = plm_decode_audio(plm);
    if (!s)
        return 0;
    *ms = (int)(s->time * 1000.0);
    for (int i = 0; i < PLM_AUDIO_SAMPLES_PER_FRAME * 2; i++)
    {
        float v = s->interleaved[i] * 32767.0f;
        if (v > 32767.0f) v = 32767.0f;
        if (v < -32768.0f) v = -32768.0f;
        out[i] = (short)v;
    }
    return 1;
}

void vid_seek_ms(int ms)
{
    if (plm)
        plm_seek(plm, ms / 1000.0, FALSE);
}
