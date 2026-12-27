/* Plays Bink films, version i, which is what Elite Force has: see bink.c */
#ifndef BINK_H
#define BINK_H

typedef struct bink_s bink_t;

typedef struct {
	int		width, height;
	int		numFrames;
	float	fps;
	int		rate, channels;		/* of the sound, 0 without */
} binkInfo_t;

/* Reads bytes at an offset in the file, returns how many */
typedef int (*binkRead_t)( void *file, int offset, void *buffer, int length );

bink_t		*Bink_Open( binkRead_t read, void *file, binkInfo_t *info );
void		Bink_Close( bink_t *b );

/* Decodes the next frame, returns 0 at the end or if the file is damaged */
int			Bink_NextFrame( bink_t *b );

/* The picture as RGBA, rowBytes apart */
void		Bink_GetPicture( const bink_t *b, unsigned char *rgba, int rowBytes );
const unsigned char *Bink_GetPlane( const bink_t *b, int plane, int *stride );

/* The sound that came with the frame: samples for each channel */
const short	*Bink_GetSound( const bink_t *b, int *samples );

#endif
