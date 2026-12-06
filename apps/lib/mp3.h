/* MP3 decoding (apps/lib/mp3.c, minimp3). */
#ifndef MATRIX_MP3_H
#define MATRIX_MP3_H

#define MP3_MAX_SAMPLES (1152 * 2)      /* per frame, both channels */

void mp3_reset(void);                   /* before a new file, or after jumping */

/*
 * Decode the next frame from data (pcm may be 0 to just measure it).
 * Returns samples per channel (0 = skipped junk or needs more data);
 * frame_bytes = how far to move on (0 = nothing more found).
 */
int mp3_frame(const unsigned char *data, int length, short *pcm, int *frame_bytes, int *rate, int *channels);

#endif
