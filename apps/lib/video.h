/* Video files for apps (apps/lib/video.c): MPEG-1 (.mpg) with MP2 sound, via pl_mpeg. */
#ifndef MATRIX_VIDEO_H
#define MATRIX_VIDEO_H

void heap_init(void *memory, unsigned int bytes);   /* malloc's memory (apps/lib/malloc.c) */
void *malloc(unsigned long n);
void free(void *p);
void *realloc(void *p, unsigned long n);

int vid_open(const char *path);         /* 1 = it's a video we can play */
void vid_close(void);
int vid_width(void);
int vid_height(void);
int vid_duration_ms(void);
int vid_fps_x100(void);                 /* frames a second x 100 */
int vid_has_audio(void);
int vid_samplerate(void);

/* The next picture, as 0xAARRGGBB pixels (width x height) in out. 1 = got one;
   *ms = when it should be shown. draw = 0 skips turning it into pixels. */
int vid_next_frame(unsigned int *out, int *ms, int draw);

/* The next 1152 stereo frames of sound (16-bit L,R). 1 = got them; *ms = when they start. */
int vid_next_audio(short *out, int *ms);

void vid_seek_ms(int ms);               /* jump (to the picture before) */
int vid_ended(void);

#endif
