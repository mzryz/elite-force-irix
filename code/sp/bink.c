/*
===========================================================================
A decoder for Bink films, version i with RDFT sound.

This is a much reduced and reworked version of the decoder in FFmpeg 7.1
(libavcodec/bink.c, binkdsp.c, binkaudio.c and libavformat/bink.c), which is

  Copyright (c) 2009 Konstantin Shishkov
  Copyright (C) 2011 Peter Ross <pross@xvid.org>
  Copyright (c) 2007-2011 Peter Ross (pross@xvid.org)
  Copyright (c) 2009 Daniel Verkamp (daniel@drv.nu)

It is free software; you can redistribute it and/or modify it under the terms
of the GNU Lesser General Public License as published by the Free Software
Foundation; either version 2.1 of the License, or (at your option) any later
version.

It is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY;
without even the implied warranty of MERCHANTABILITY or FITNESS FOR A
PARTICULAR PURPOSE.  See the GNU Lesser General Public License for more details.
===========================================================================
*/

#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "bink.h"
#include "binkdata.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

typedef unsigned char	u8;

#define MIN( a, b )	( ( a ) < ( b ) ? ( a ) : ( b ) )
#define MAX( a, b )	( ( a ) > ( b ) ? ( a ) : ( b ) )

/*
===============================================================================

BITS, the lowest of a byte first.  Behind the end there are only zeros.

===============================================================================
*/

typedef struct {
	const u8	*start, *next, *end;
	unsigned	cache;
	int			bits;			/* in the cache */
} bits_t;

static void InitBits( bits_t *s, const u8 *data, int length ) {
	s->start = s->next = data;
	s->end = data + length;
	s->cache = 0;
	s->bits = 0;
}

static void FillBits( bits_t *s ) {
	do {
		if ( s->next < s->end ) {
			s->cache |= (unsigned)*s->next << s->bits;
		}
		s->next++;
		s->bits += 8;
	} while ( s->bits <= 24 );
}

/* up to 24 */
static unsigned GetBits( bits_t *s, int count ) {
	unsigned value;

	if ( s->bits < count ) {
		FillBits( s );
	}
	value = s->cache & ( ( 1u << count ) - 1 );
	s->cache >>= count;
	s->bits -= count;
	return value;
}

static int GetBit( bits_t *s ) {
	int value;

	if ( !s->bits ) {
		FillBits( s );
	}
	value = s->cache & 1;
	s->cache >>= 1;
	s->bits--;
	return value;
}

static int GetSigned( bits_t *s, int value ) {
	return GetBit( s ) ? -value : value;
}

static int BitsRead( const bits_t *s ) {
	return ( s->next - s->start ) * 8 - s->bits;
}

static int BitsLeft( const bits_t *s ) {
	return ( s->end - s->start ) * 8 - BitsRead( s );
}

static void AlignBits32( bits_t *s ) {
	int rest = -BitsRead( s ) & 31;

	if ( rest > 16 ) {
		GetBits( s, 16 );
		rest -= 16;
	}
	GetBits( s, rest );
}

/*
===============================================================================

THE FILM

===============================================================================
*/

enum {
	SRC_BLOCK_TYPES,		/* 8x8 */
	SRC_SUB_BLOCK_TYPES,	/* 16x16 */
	SRC_COLORS,
	SRC_PATTERN,
	SRC_X_OFF,
	SRC_Y_OFF,
	SRC_INTRA_DC,
	SRC_INTER_DC,
	SRC_RUN,
	NUM_SRC
};

enum {
	BLOCK_SKIP,
	BLOCK_SCALED,			/* 16x16 */
	BLOCK_MOTION,
	BLOCK_RUN,
	BLOCK_RESIDUE,
	BLOCK_INTRA,
	BLOCK_FILL,
	BLOCK_INTER,
	BLOCK_PATTERN,
	BLOCK_RAW
};

typedef struct {
	int		num;
	u8		syms[16];
} tree_t;

typedef struct {
	int		len;			/* bits in a count */
	tree_t	tree;
	u8		*data, *dataEnd;
	u8		*dec;			/* where to decode to, NULL when that's done */
	u8		*ptr;			/* where to take from */
} bundle_t;

typedef struct {
	u8		*data[3];
} picture_t;

#define MAX_AUDIO	8

struct bink_s {
	binkRead_t	read;
	void		*file;
	binkInfo_t	info;
	int			*offsets;		/* of the frames, and the end */
	int			numTracks;
	int			frame;
	u8			*packet;
	int			packetSize;

	/* the picture */
	int			stride[3];
	picture_t	pictures[2];
	int			current;
	bundle_t	bundles[NUM_SRC];
	tree_t		colorHigh[16];
	int			lastColor;

	/* the sound */
	int			frameLen, overlapLen;
	int			numBands, bands[26];
	float		quantTable[96];
	int			first;
	float		previous[256];
	float		*coeffs;		/* frameLen + 2 */
	float		*twiddle;		/* frameLen: cos and sin */
	unsigned short *reverse;
	short		*sound;
	int			soundSize, soundUsed;	/* in shorts */
};

typedef struct {
	u8		sym, len;
} huff_t;

static huff_t	huffs[16][128];
static int		huffsReady;
static u8		clampTable[256 * 3];

static void InitTables( void ) {
	int i, j, k;

	if ( huffsReady ) {
		return;
	}
	for ( i = 0; i < 16; i++ ) {
		for ( j = 0; j < 16; j++ ) {
			int length = bink_tree_lens[i][j];

			for ( k = bink_tree_bits[i][j]; k < 128; k += 1 << length ) {
				huffs[i][k].sym = j;
				huffs[i][k].len = length;
			}
		}
	}
	for ( i = 0; i < 256 * 3; i++ ) {
		clampTable[i] = i < 256 ? 0 : i < 512 ? i - 256 : 255;
	}
	huffsReady = 1;
}

static int GetHuff( bits_t *s, const tree_t *tree ) {
	const huff_t *h;

	if ( s->bits < 7 ) {
		FillBits( s );
	}
	h = &huffs[tree->num][s->cache & 127];
	s->cache >>= h->len;
	s->bits -= h->len;
	return tree->syms[h->sym];
}

/*
===============================================================================

BUNDLES: values of one kind, for a row of blocks or more

===============================================================================
*/

static int Log2( int value ) {
	int i = 0;

	while ( value >>= 1 ) {
		i++;
	}
	return i;
}

static void Merge( bits_t *s, u8 *dst, const u8 *src, int size ) {
	const u8	*src2 = src + size;
	int			size2 = size;

	do {
		if ( !GetBit( s ) ) {
			*dst++ = *src++;
			size--;
		} else {
			*dst++ = *src2++;
			size2--;
		}
	} while ( size && size2 );
	while ( size-- ) {
		*dst++ = *src++;
	}
	while ( size2-- ) {
		*dst++ = *src2++;
	}
}

static void ReadTree( bits_t *s, tree_t *tree ) {
	u8	tmp1[16], tmp2[16], *in = tmp1, *out = tmp2, *swap;
	int	i, t, len;

	tree->num = GetBits( s, 4 );
	if ( !tree->num ) {
		for ( i = 0; i < 16; i++ ) {
			tree->syms[i] = i;
		}
		return;
	}
	if ( GetBit( s ) ) {
		memset( tmp1, 0, sizeof( tmp1 ) );
		len = GetBits( s, 3 );
		for ( i = 0; i <= len; i++ ) {
			tree->syms[i] = GetBits( s, 4 );
			tmp1[tree->syms[i]] = 1;
		}
		for ( i = 0; i < 16 && len < 15; i++ ) {
			if ( !tmp1[i] ) {
				tree->syms[++len] = i;
			}
		}
		return;
	}
	len = GetBits( s, 2 );
	for ( i = 0; i < 16; i++ ) {
		in[i] = i;
	}
	for ( i = 0; i <= len; i++ ) {
		int size = 1 << i;

		for ( t = 0; t < 16; t += size << 1 ) {
			Merge( s, out + t, in + t, size );
		}
		swap = in;
		in = out;
		out = swap;
	}
	memcpy( tree->syms, in, 16 );
}

static void ReadBundle( bink_t *b, bits_t *s, int num ) {
	bundle_t	*bundle = &b->bundles[num];
	int			i;

	if ( num == SRC_COLORS ) {
		for ( i = 0; i < 16; i++ ) {
			ReadTree( s, &b->colorHigh[i] );
		}
		b->lastColor = 0;
	}
	if ( num != SRC_INTRA_DC && num != SRC_INTER_DC ) {
		ReadTree( s, &bundle->tree );
	}
	bundle->dec = bundle->ptr = bundle->data;
}

/* How many values to add, 0 if there are still some or no more will come */
static int BundleCount( bits_t *s, bundle_t *bundle ) {
	int count;

	if ( !bundle->dec || bundle->dec > bundle->ptr ) {
		return 0;
	}
	count = GetBits( s, bundle->len );
	if ( !count ) {
		bundle->dec = NULL;
	}
	return count;
}

static int ReadRuns( bits_t *s, bundle_t *bundle ) {
	int	count = BundleCount( s, bundle );
	u8	*end = bundle->dec + count;

	if ( !count ) {
		return 1;
	}
	if ( count > bundle->dataEnd - bundle->dec ) {
		return 0;
	}
	if ( GetBit( s ) ) {
		memset( bundle->dec, GetBits( s, 4 ), count );
		bundle->dec = end;
	} else {
		while ( bundle->dec < end ) {
			*bundle->dec++ = GetHuff( s, &bundle->tree );
		}
	}
	return 1;
}

static int ReadMotion( bits_t *s, bundle_t *bundle ) {
	int	count = BundleCount( s, bundle ), v;
	u8	*end = bundle->dec + count;

	if ( !count ) {
		return 1;
	}
	if ( count > bundle->dataEnd - bundle->dec ) {
		return 0;
	}
	if ( GetBit( s ) ) {
		v = GetBits( s, 4 );
		if ( v ) {
			v = GetSigned( s, v );
		}
		memset( bundle->dec, v, count );
		bundle->dec = end;
	} else {
		while ( bundle->dec < end ) {
			v = GetHuff( s, &bundle->tree );
			if ( v ) {
				v = GetSigned( s, v );
			}
			*bundle->dec++ = v;
		}
	}
	return 1;
}

static int ReadBlockTypes( bits_t *s, bundle_t *bundle ) {
	static const u8 runs[4] = { 4, 8, 12, 32 };
	int	count = BundleCount( s, bundle ), v, last = 0;
	u8	*end = bundle->dec + count;

	if ( !count ) {
		return 1;
	}
	if ( count > bundle->dataEnd - bundle->dec ) {
		return 0;
	}
	if ( GetBit( s ) ) {
		memset( bundle->dec, GetBits( s, 4 ), count );
		bundle->dec = end;
		return 1;
	}
	while ( bundle->dec < end ) {
		v = GetHuff( s, &bundle->tree );
		if ( v < 12 ) {
			last = v;
			*bundle->dec++ = v;
		} else {
			v = runs[v - 12];
			if ( end - bundle->dec < v ) {
				return 0;
			}
			memset( bundle->dec, last, v );
			bundle->dec += v;
		}
	}
	return 1;
}

static int ReadPatterns( bits_t *s, bundle_t *bundle ) {
	int	count = BundleCount( s, bundle ), v;
	u8	*end = bundle->dec + count;

	if ( !count ) {
		return 1;
	}
	if ( count > bundle->dataEnd - bundle->dec ) {
		return 0;
	}
	while ( bundle->dec < end ) {
		v = GetHuff( s, &bundle->tree );
		v |= GetHuff( s, &bundle->tree ) << 4;
		*bundle->dec++ = v;
	}
	return 1;
}

static int ReadColors( bink_t *b, bits_t *s, bundle_t *bundle ) {
	int	count = BundleCount( s, bundle ), v;
	u8	*end = bundle->dec + count;

	if ( !count ) {
		return 1;
	}
	if ( count > bundle->dataEnd - bundle->dec ) {
		return 0;
	}
	if ( GetBit( s ) ) {
		b->lastColor = GetHuff( s, &b->colorHigh[b->lastColor] );
		v = GetHuff( s, &bundle->tree );
		memset( bundle->dec, ( b->lastColor << 4 ) | v, count );
		bundle->dec = end;
	} else {
		while ( bundle->dec < end ) {
			b->lastColor = GetHuff( s, &b->colorHigh[b->lastColor] );
			v = GetHuff( s, &bundle->tree );
			*bundle->dec++ = ( b->lastColor << 4 ) | v;
		}
	}
	return 1;
}

static int ReadDCs( bits_t *s, bundle_t *bundle, int hasSign ) {
	int		count = BundleCount( s, bundle );
	int		i, j, size, v, delta;
	short	*dst = (short *)bundle->dec;

	if ( !count ) {
		return 1;
	}
	if ( count > (short *)bundle->dataEnd - dst ) {
		return 0;
	}
	v = GetBits( s, 11 - hasSign );
	if ( v && hasSign ) {
		v = GetSigned( s, v );
	}
	*dst++ = v;
	count--;
	for ( i = 0; i < count; i += 8 ) {
		size = GetBits( s, 4 );
		for ( j = MIN( count - i, 8 ); j > 0; j-- ) {
			if ( size ) {
				delta = GetBits( s, size );
				if ( delta ) {
					delta = GetSigned( s, delta );
				}
				v += delta;
			}
			*dst++ = v;
		}
	}
	bundle->dec = (u8 *)dst;
	return 1;
}

#define VALUE( num )	( *b->bundles[num].ptr++ )
#define OFFSET( num )	( (signed char)*b->bundles[num].ptr++ )

static int GetDC( bundle_t *bundle ) {
	int value = *(short *)bundle->ptr;

	bundle->ptr += 2;
	return value;
}

/*
===============================================================================

BLOCKS

===============================================================================
*/

static void ReadCoeffs( bits_t *s, int *block, const unsigned int (*quants)[64] ) {
	int	coefs[128], modes[128], indexes[64];
	int	start = 64, end = 64, pos, count = 0;
	int	bits, i, t, coef, mode;
	const unsigned int *quant;

	coefs[end] = 4;  modes[end++] = 0;
	coefs[end] = 24; modes[end++] = 0;
	coefs[end] = 44; modes[end++] = 0;
	coefs[end] = 1;  modes[end++] = 3;
	coefs[end] = 2;  modes[end++] = 3;
	coefs[end] = 3;  modes[end++] = 3;

#define READ_COEF( c ) \
	t = bits ? (int)( GetBits( s, bits ) | 1 << bits ) : 1; \
	block[bink_scan[c]] = GetSigned( s, t ); \
	indexes[count++] = c;

	for ( bits = (int)GetBits( s, 4 ) - 1; bits >= 0; bits-- ) {
		pos = start;
		while ( pos < end ) {
			if ( !( modes[pos] | coefs[pos] ) || !GetBit( s ) ) {
				pos++;
				continue;
			}
			coef = coefs[pos];
			mode = modes[pos];
			switch ( mode ) {
			case 0:
			case 2:
				if ( mode == 0 ) {
					coefs[pos] = coef + 4;
					modes[pos] = 1;
				} else {
					coefs[pos] = 0;
					modes[pos++] = 0;
				}
				for ( i = 0; i < 4; i++, coef++ ) {
					if ( GetBit( s ) ) {
						coefs[--start] = coef;
						modes[start] = 3;
					} else {
						READ_COEF( coef )
					}
				}
				break;
			case 1:
				modes[pos] = 2;
				for ( i = 0; i < 3; i++ ) {
					coef += 4;
					coefs[end] = coef;
					modes[end++] = 2;
				}
				break;
			case 3:
				READ_COEF( coef )
				coefs[pos] = 0;
				modes[pos++] = 0;
				break;
			}
		}
	}

	quant = quants[GetBits( s, 4 )];
	block[0] = (int)( block[0] * quant[0] ) >> 11;
	for ( i = 0; i < count; i++ ) {
		int *c = &block[bink_scan[indexes[i]]];

		*c = (int)( *c * quant[indexes[i]] ) >> 11;
	}
}

static void ReadResidue( bits_t *s, short *block, int masks ) {
	int	coefs[128], modes[128], nonzero[64];
	int	start = 64, end = 64, pos, count = 0;
	int	mask, i, coef, mode;

	coefs[end] = 4;  modes[end++] = 0;
	coefs[end] = 24; modes[end++] = 0;
	coefs[end] = 44; modes[end++] = 0;
	coefs[end] = 0;  modes[end++] = 2;

#define READ_RESIDUE( c ) \
	nonzero[count++] = bink_scan[c]; \
	block[bink_scan[c]] = GetSigned( s, mask );

	for ( mask = 1 << GetBits( s, 3 ); mask; mask >>= 1 ) {
		for ( i = 0; i < count; i++ ) {
			if ( !GetBit( s ) ) {
				continue;
			}
			if ( block[nonzero[i]] < 0 ) {
				block[nonzero[i]] -= mask;
			} else {
				block[nonzero[i]] += mask;
			}
			if ( --masks < 0 ) {
				return;
			}
		}
		pos = start;
		while ( pos < end ) {
			if ( !( coefs[pos] | modes[pos] ) || !GetBit( s ) ) {
				pos++;
				continue;
			}
			coef = coefs[pos];
			mode = modes[pos];
			switch ( mode ) {
			case 0:
			case 2:
				if ( mode == 0 ) {
					coefs[pos] = coef + 4;
					modes[pos] = 1;
				} else {
					coefs[pos] = 0;
					modes[pos++] = 0;
				}
				for ( i = 0; i < 4; i++, coef++ ) {
					if ( GetBit( s ) ) {
						coefs[--start] = coef;
						modes[start] = 3;
					} else {
						READ_RESIDUE( coef )
						if ( --masks < 0 ) {
							return;
						}
					}
				}
				break;
			case 1:
				modes[pos] = 2;
				for ( i = 0; i < 3; i++ ) {
					coef += 4;
					coefs[end] = coef;
					modes[end++] = 2;
				}
				break;
			case 3:
				READ_RESIDUE( coef )
				coefs[pos] = 0;
				modes[pos++] = 0;
				if ( --masks < 0 ) {
					return;
				}
				break;
			}
		}
	}
}

#define MUL( x, y )	( (int)( (unsigned)( x ) * ( y ) ) >> 11 )

/* s: the distance between inputs, d: between outputs */
#define TRANSFORM( dest, d, src, s, MUNGE ) { \
	const int a0 = src[0] + src[4 * s]; \
	const int a1 = src[0] - src[4 * s]; \
	const int a2 = src[2 * s] + src[6 * s]; \
	const int a3 = MUL( 2896, src[2 * s] - src[6 * s] ); \
	const int a4 = src[5 * s] + src[3 * s]; \
	const int a5 = src[5 * s] - src[3 * s]; \
	const int a6 = src[1 * s] + src[7 * s]; \
	const int a7 = src[1 * s] - src[7 * s]; \
	const int b0 = a4 + a6; \
	const int b1 = MUL( 3784, a5 + a7 ); \
	const int b2 = MUL( -5352, a5 ) - b0 + b1; \
	const int b3 = MUL( 2896, a6 - a4 ) - b2; \
	const int b4 = MUL( 2217, a7 ) + b3 - b1; \
	dest[0] = MUNGE( a0 + a2 + b0 ); \
	dest[1 * d] = MUNGE( a1 + a3 - a2 + b2 ); \
	dest[2 * d] = MUNGE( a1 - a3 + a2 + b3 ); \
	dest[3 * d] = MUNGE( a0 - a2 - b4 ); \
	dest[4 * d] = MUNGE( a0 - a2 + b4 ); \
	dest[5 * d] = MUNGE( a1 - a3 + a2 - b3 ); \
	dest[6 * d] = MUNGE( a1 + a3 - a2 - b2 ); \
	dest[7 * d] = MUNGE( a0 + a2 - b0 ); \
}
#define SAME( x )	( x )
#define ROUND( x )	( ( ( x ) + 0x7F ) >> 8 )

static void Columns( int *temp, const int *block ) {
	int i, j;

	for ( i = 0; i < 8; i++, temp++, block++ ) {
		if ( !( block[8] | block[16] | block[24] | block[32] | block[40] | block[48] | block[56] ) ) {
			for ( j = 0; j < 64; j += 8 ) {
				temp[j] = block[0];
			}
		} else {
			TRANSFORM( temp, 8, block, 8, SAME )
		}
	}
}

static void PutBlock( u8 *dst, int stride, const int *block ) {
	int temp[64], *t = temp, i;

	Columns( temp, block );
	for ( i = 0; i < 8; i++, dst += stride, t += 8 ) {
		TRANSFORM( dst, 1, t, 1, ROUND )
	}
}

static void AddBlock( u8 *dst, int stride, const int *block ) {
	int temp[64], row[8], *t = temp, i, j;

	Columns( temp, block );
	for ( i = 0; i < 8; i++, dst += stride, t += 8 ) {
		TRANSFORM( row, 1, t, 1, ROUND )
		for ( j = 0; j < 8; j++ ) {
			dst[j] += row[j];
		}
	}
}

static void CopyBlock( u8 *dst, const u8 *src, int stride ) {
	int i;

	for ( i = 0; i < 8; i++, dst += stride, src += stride ) {
		dst[0] = src[0]; dst[1] = src[1]; dst[2] = src[2]; dst[3] = src[3];
		dst[4] = src[4]; dst[5] = src[5]; dst[6] = src[6]; dst[7] = src[7];
	}
}

static void FillBlock( u8 *dst, int stride, int size, int value ) {
	int i;

	for ( i = 0; i < size; i++, dst += stride ) {
		memset( dst, value, size );
	}
}

/* Blocks that don't depend on the last picture */
static int ReadSimpleBlock( bink_t *b, bits_t *s, int type, u8 *dst, int stride ) {
	int			i, j, v, run, col[2], block[64];
	const u8	*scan;

	switch ( type ) {
	case BLOCK_RUN:
		scan = bink_patterns[GetBits( s, 4 )];
		i = 0;
		do {
			run = VALUE( SRC_RUN ) + 1;
			i += run;
			if ( i > 64 ) {
				return 0;
			}
			if ( GetBit( s ) ) {
				v = VALUE( SRC_COLORS );
				for ( j = 0; j < run; j++, scan++ ) {
					dst[( *scan & 7 ) + ( *scan >> 3 ) * stride] = v;
				}
			} else {
				for ( j = 0; j < run; j++, scan++ ) {
					dst[( *scan & 7 ) + ( *scan >> 3 ) * stride] = VALUE( SRC_COLORS );
				}
			}
		} while ( i < 63 );
		if ( i == 63 ) {
			dst[( *scan & 7 ) + ( *scan >> 3 ) * stride] = VALUE( SRC_COLORS );
		}
		return 1;
	case BLOCK_INTRA:
		memset( block, 0, sizeof( block ) );
		block[0] = GetDC( &b->bundles[SRC_INTRA_DC] );
		ReadCoeffs( s, block, bink_intra_quant );
		PutBlock( dst, stride, block );
		return 1;
	case BLOCK_PATTERN:
		col[0] = VALUE( SRC_COLORS );
		col[1] = VALUE( SRC_COLORS );
		for ( i = 0; i < 8; i++, dst += stride ) {
			v = VALUE( SRC_PATTERN );
			for ( j = 0; j < 8; j++, v >>= 1 ) {
				dst[j] = col[v & 1];
			}
		}
		return 1;
	case BLOCK_RAW:
		for ( i = 0; i < 8; i++, dst += stride ) {
			memcpy( dst, b->bundles[SRC_COLORS].ptr, 8 );
			b->bundles[SRC_COLORS].ptr += 8;
		}
		return 1;
	default:
		return 0;
	}
}

static int DecodePlane( bink_t *b, bits_t *s, int plane ) {
	const int	width = plane ? b->info.width >> 1 : b->info.width;
	const int	bw = plane ? ( b->info.width + 15 ) >> 4 : ( b->info.width + 7 ) >> 3;
	const int	bh = plane ? ( b->info.height + 15 ) >> 4 : ( b->info.height + 7 ) >> 3;
	const int	stride = b->stride[plane];
	const u8	*last = b->pictures[b->current ^ 1].data[plane];
	const u8	*lastEnd = last + ( bw - 1 + stride * ( bh - 1 ) ) * 8;
	const u8	*prev, *from;
	bundle_t	*bundles = b->bundles;
	u8			*dst;
	int			alignedWidth = ( MAX( width, 8 ) + 7 ) & ~7;
	int			i, j, bx, by, type, dc[64];
	short		residue[64];

	bundles[SRC_BLOCK_TYPES].len =
	bundles[SRC_INTRA_DC].len =
	bundles[SRC_INTER_DC].len =
	bundles[SRC_X_OFF].len =
	bundles[SRC_Y_OFF].len = Log2( ( alignedWidth >> 3 ) + 511 ) + 1;
	bundles[SRC_SUB_BLOCK_TYPES].len = Log2( ( alignedWidth >> 4 ) + 511 ) + 1;
	bundles[SRC_COLORS].len = Log2( bw * 64 + 511 ) + 1;
	bundles[SRC_PATTERN].len = Log2( ( bw << 3 ) + 511 ) + 1;
	bundles[SRC_RUN].len = Log2( bw * 48 + 511 ) + 1;

	for ( i = 0; i < NUM_SRC; i++ ) {
		ReadBundle( b, s, i );
	}

	for ( by = 0; by < bh; by++ ) {
		if ( BitsLeft( s ) < 0
			|| !ReadBlockTypes( s, &bundles[SRC_BLOCK_TYPES] )
			|| !ReadBlockTypes( s, &bundles[SRC_SUB_BLOCK_TYPES] )
			|| !ReadColors( b, s, &bundles[SRC_COLORS] )
			|| !ReadPatterns( s, &bundles[SRC_PATTERN] )
			|| !ReadMotion( s, &bundles[SRC_X_OFF] )
			|| !ReadMotion( s, &bundles[SRC_Y_OFF] )
			|| !ReadDCs( s, &bundles[SRC_INTRA_DC], 0 )
			|| !ReadDCs( s, &bundles[SRC_INTER_DC], 1 )
			|| !ReadRuns( s, &bundles[SRC_RUN] ) ) {
			return 0;
		}
		/* a row takes 64 values for a block at the most */
		for ( i = 0; i < NUM_SRC; i++ ) {
			if ( bundles[i].dataEnd - bundles[i].ptr < bw * 64 ) {
				return 0;
			}
		}

		dst = b->pictures[b->current].data[plane] + 8 * by * stride;
		prev = last + 8 * by * stride;
		for ( bx = 0; bx < bw; bx++, dst += 8, prev += 8 ) {
			type = VALUE( SRC_BLOCK_TYPES );

			switch ( type ) {
			case BLOCK_SKIP:
				CopyBlock( dst, prev, stride );
				break;

			case BLOCK_SCALED:
				/* on an odd row or column it has been drawn already */
				if ( !( ( by | bx ) & 1 ) ) {
					if ( bx + 1 >= bw || by + 1 >= bh ) {
						return 0;
					}
					type = VALUE( SRC_SUB_BLOCK_TYPES );
					if ( type == BLOCK_FILL ) {
						FillBlock( dst, stride, 16, VALUE( SRC_COLORS ) );
					} else {
						u8 small[64], *to = dst;

						if ( !ReadSimpleBlock( b, s, type, small, 8 ) ) {
							return 0;
						}
						for ( i = 0; i < 64; i += 8, to += 2 * stride ) {
							for ( j = 0; j < 8; j++ ) {
								to[2 * j] = to[2 * j + 1] = to[stride + 2 * j] = to[stride + 2 * j + 1] = small[i + j];
							}
						}
					}
				}
				bx++;
				dst += 8;
				prev += 8;
				break;

			case BLOCK_FILL:
				FillBlock( dst, stride, 8, VALUE( SRC_COLORS ) );
				break;

			case BLOCK_MOTION:
			case BLOCK_RESIDUE:
			case BLOCK_INTER:
				i = OFFSET( SRC_X_OFF );
				j = OFFSET( SRC_Y_OFF );
				from = prev + i + j * stride;
				if ( from < last || from > lastEnd ) {
					return 0;
				}
				CopyBlock( dst, from, stride );
				if ( type == BLOCK_RESIDUE ) {
					memset( residue, 0, sizeof( residue ) );
					ReadResidue( s, residue, GetBits( s, 7 ) );
					for ( i = 0; i < 8; i++ ) {
						for ( j = 0; j < 8; j++ ) {
							dst[i * stride + j] += residue[i * 8 + j];
						}
					}
				} else if ( type == BLOCK_INTER ) {
					memset( dc, 0, sizeof( dc ) );
					dc[0] = GetDC( &bundles[SRC_INTER_DC] );
					ReadCoeffs( s, dc, bink_inter_quant );
					AddBlock( dst, stride, dc );
				}
				break;

			default:
				if ( !ReadSimpleBlock( b, s, type, dst, stride ) ) {
					return 0;
				}
				break;
			}
		}
	}
	AlignBits32( s );
	return 1;
}

/*
===============================================================================

SOUND

===============================================================================
*/

static int InitSound( bink_t *b ) {
	static const int critical[25] = {
		100, 200, 300, 400, 510, 630, 770, 920, 1080, 1270, 1480, 1720, 2000,
		2320, 2700, 3150, 3700, 4400, 5300, 6400, 7700, 9500, 12000, 15500, 24500
	};
	int		bits = b->info.rate < 22050 ? 9 : b->info.rate < 44100 ? 10 : 11;
	int		half, i, j;
	float	root;

	/* both channels are in one transform */
	if ( b->info.channels == 2 ) {
		bits++;
	}
	half = ( b->info.rate * b->info.channels + 1 ) / 2;
	b->frameLen = 1 << bits;
	b->overlapLen = b->frameLen / 16;
	root = 2.0 / ( sqrt( b->frameLen ) * 32768.0 );
	for ( i = 0; i < 96; i++ ) {
		b->quantTable[i] = exp( i * 0.15289164787221953823 ) * root;
	}
	for ( b->numBands = 1; b->numBands < 25; b->numBands++ ) {
		if ( half <= critical[b->numBands - 1] ) {
			break;
		}
	}
	b->bands[0] = 2;
	for ( i = 1; i < b->numBands; i++ ) {
		b->bands[i] = (int)( (float)critical[i - 1] * b->frameLen / half ) & ~1;
	}
	b->bands[b->numBands] = b->frameLen;
	b->first = 1;

	b->coeffs = malloc( ( b->frameLen + 2 ) * sizeof( float ) );
	b->twiddle = malloc( b->frameLen * sizeof( float ) );
	b->reverse = malloc( b->frameLen / 2 * sizeof( short ) );
	if ( !b->coeffs || !b->twiddle || !b->reverse ) {
		return 0;
	}
	for ( i = 0; i < b->frameLen / 2; i++ ) {
		int r = 0;

		b->twiddle[2 * i] = cos( 2 * M_PI * i / b->frameLen );
		b->twiddle[2 * i + 1] = sin( 2 * M_PI * i / b->frameLen );
		for ( j = 0; j < bits - 1; j++ ) {
			r |= ( ( i >> j ) & 1 ) << ( bits - 2 - j );
		}
		b->reverse[i] = r;
	}
	return 1;
}

/*
From frequencies to samples, in place.  c has the real and the imaginary part
of frequencies 0 to n / 2; twiddle has the angles in steps of a full turn / n.
*/
static void InverseTransform( const bink_t *b, float *c ) {
	const int	n = b->frameLen, half = n / 2;
	const float	*w = b->twiddle;
	int			i, j, k, step;
	float		re, im;

	/* fold it into a complex transform of half the size */
	for ( i = 0; i <= half / 2; i++ ) {
		float *p = c + 2 * i, *q = c + 2 * ( half - i );
		float ar = p[0] + q[0], ai = p[1] - q[1];
		float br = p[0] - q[0], bi = p[1] + q[1];
		float cs = i == half ? -1 : w[2 * i], sn = w[2 * i + 1];
		float tr = -( br * sn + bi * cs ), ti = br * cs - bi * sn;

		p[0] = ar + tr;
		p[1] = ai + ti;
		q[0] = ar - tr;
		q[1] = ti - ai;
	}

	for ( i = 0; i < half; i++ ) {
		j = b->reverse[i];
		if ( i < j ) {
			re = c[2 * i]; c[2 * i] = c[2 * j]; c[2 * j] = re;
			im = c[2 * i + 1]; c[2 * i + 1] = c[2 * j + 1]; c[2 * j + 1] = im;
		}
	}
	for ( step = 1; step < half; step <<= 1 ) {
		for ( k = 0; k < step; k++ ) {
			const float cs = w[2 * ( half / step ) * k], sn = w[2 * ( half / step ) * k + 1];

			for ( i = k; i < half; i += 2 * step ) {
				float *p = c + 2 * i, *q = p + 2 * step;

				re = q[0] * cs - q[1] * sn;
				im = q[0] * sn + q[1] * cs;
				q[0] = p[0] - re;
				q[1] = p[1] - im;
				p[0] += re;
				p[1] += im;
			}
		}
	}
}

static float GetFloat( bits_t *s ) {
	int		power = GetBits( s, 5 );
	float	f = ldexp( (double)GetBits( s, 23 ), power - 23 );

	return GetBit( s ) ? -f : f;
}

static int DecodeSoundBlock( bink_t *b, bits_t *s ) {
	static const u8 runs[16] = { 2, 3, 4, 5, 6, 8, 9, 10, 11, 12, 13, 14, 15, 16, 32, 64 };
	const float	root = b->quantTable[0];
	const int	length = b->frameLen;
	float		*c = b->coeffs;
	float		quant[26], q;
	int			i, j, k, width, value, count;
	short		*out;

	if ( BitsLeft( s ) < 58 + b->numBands * 8 ) {
		return 0;
	}
	c[0] = GetFloat( s ) * root;
	c[length] = GetFloat( s ) * root;
	c[1] = c[length + 1] = 0;
	for ( i = 0; i < b->numBands; i++ ) {
		value = GetBits( s, 8 );
		quant[i] = b->quantTable[MIN( value, 95 )];
	}

	k = 0;
	q = quant[0];
	for ( i = 2; i < length; ) {
		j = GetBit( s ) ? i + runs[GetBits( s, 4 )] * 8 : i + 8;
		j = MIN( j, length );
		width = GetBits( s, 4 );
		if ( !width ) {
			memset( c + i, 0, ( j - i ) * sizeof( *c ) );
			i = j;
			while ( b->bands[k] < i ) {
				q = quant[k++];
			}
			continue;
		}
		for ( ; i < j; i++ ) {
			if ( b->bands[k] == i ) {
				q = quant[k++];
			}
			value = GetBits( s, width );
			if ( value ) {
				value = GetSigned( s, value );
			}
			/* the imaginary parts have the other sign */
			c[i] = i & 1 ? -q * value : q * value;
		}
	}
	InverseTransform( b, c );

	/* fade over from the last block */
	if ( !b->first ) {
		for ( i = 0; i < b->overlapLen; i++ ) {
			c[i] = ( b->previous[i] * ( b->overlapLen - i ) + c[i] * i ) / b->overlapLen;
		}
	}
	b->first = 0;
	count = length - b->overlapLen;
	memcpy( b->previous, c + count, b->overlapLen * sizeof( float ) );

	if ( b->soundUsed + count > b->soundSize ) {
		short *bigger = realloc( b->sound, ( b->soundUsed + count ) * 2 * sizeof( short ) );

		if ( !bigger ) {
			return 0;
		}
		b->sound = bigger;
		b->soundSize = ( b->soundUsed + count ) * 2;
	}
	out = b->sound + b->soundUsed;
	for ( i = 0; i < count; i++ ) {
		value = (int)( c[i] * 32768.0f * 0.5f );
		out[i] = value > 32767 ? 32767 : value < -32768 ? -32768 : value;
	}
	b->soundUsed += count;
	return 1;
}

/*
===============================================================================

THE FILE

===============================================================================
*/

static unsigned Read32( const u8 *p ) {
	return p[0] | p[1] << 8 | p[2] << 16 | (unsigned)p[3] << 24;
}

void Bink_Close( bink_t *b ) {
	if ( !b ) {
		return;
	}
	free( b->offsets );
	free( b->packet );
	free( b->pictures[0].data[0] );
	free( b->pictures[1].data[0] );
	free( b->bundles[0].data );
	free( b->coeffs );
	free( b->twiddle );
	free( b->reverse );
	free( b->sound );
	free( b );
}

bink_t *Bink_Open( binkRead_t read, void *file, binkInfo_t *info ) {
	u8		header[44], track[MAX_AUDIO * 12], *table = NULL;
	bink_t	*b;
	int		i, j, size, blocks, fileSize, biggest = 0;

	if ( read( file, 0, header, 44 ) != 44 || memcmp( header, "BIKi", 4 ) ) {
		return NULL;
	}
	b = calloc( 1, sizeof( *b ) );
	if ( !b ) {
		return NULL;
	}
	b->read = read;
	b->file = file;
	fileSize = Read32( header + 4 ) + 8;
	b->info.numFrames = Read32( header + 8 );
	b->info.width = Read32( header + 20 );
	b->info.height = Read32( header + 24 );
	if ( Read32( header + 32 ) ) {
		b->info.fps = (float)Read32( header + 28 ) / Read32( header + 32 );
	}
	b->numTracks = Read32( header + 40 );
	if ( b->info.numFrames < 1 || b->info.numFrames > 100000 || b->info.width < 16 || b->info.width > 1024
		|| b->info.height < 16 || b->info.height > 1024 || b->info.fps < 1 || b->info.fps > 100
		|| b->numTracks < 0 || b->numTracks > MAX_AUDIO
		|| ( Read32( header + 36 ) & 0x00100000 ) ) {		/* it has an alpha channel */
		goto fail;
	}

	/* a size, a format and a number for every track; we play the first */
	size = b->numTracks * 12;
	if ( read( file, 44, track, size ) != size ) {
		goto fail;
	}
	if ( b->numTracks ) {
		const u8	*format = track + b->numTracks * 4;
		int			flags = format[2] | format[3] << 8;

		b->info.rate = format[0] | format[1] << 8;
		b->info.channels = flags & 0x2000 ? 2 : 1;
		if ( flags & 0x1000 || b->info.rate < 8000 ) {
			b->info.rate = b->info.channels = 0;		/* the DCT kind */
		} else if ( !InitSound( b ) ) {
			goto fail;
		}
	}

	size = ( b->info.numFrames + 1 ) * 4;
	table = malloc( size );
	b->offsets = malloc( ( b->info.numFrames + 1 ) * sizeof( int ) );
	if ( !table || !b->offsets || read( file, 44 + b->numTracks * 12, table, size ) < size - 4 ) {
		goto fail;
	}
	for ( i = 0; i <= b->info.numFrames; i++ ) {
		b->offsets[i] = i < b->info.numFrames ? Read32( table + i * 4 ) & ~1 : fileSize;
		if ( i ) {
			if ( b->offsets[i] <= b->offsets[i - 1] || b->offsets[i] - b->offsets[i - 1] > 0x1000000 ) {
				goto fail;
			}
			biggest = MAX( biggest, b->offsets[i] - b->offsets[i - 1] );
		}
	}
	free( table );
	table = NULL;
	b->packet = malloc( biggest );
	b->packetSize = biggest;

	b->stride[0] = ( b->info.width + 15 ) & ~15;
	b->stride[1] = b->stride[2] = b->stride[0] / 2;
	size = b->stride[0] * ( ( b->info.height + 15 ) & ~15 );
	for ( i = 0; i < 2; i++ ) {
		u8 *data = malloc( size * 3 / 2 );

		if ( !data ) {
			goto fail;
		}
		memset( data, 0, size );
		memset( data + size, 128, size / 2 );
		b->pictures[i].data[0] = data;
		b->pictures[i].data[1] = data + size;
		b->pictures[i].data[2] = data + size + size / 4;
	}

	/* room for a row more than there is: see DecodePlane */
	blocks = ( ( b->info.width + 7 ) >> 3 ) * ( ( ( b->info.height + 7 ) >> 3 ) + 2 );
	b->bundles[0].data = calloc( blocks, 64 * NUM_SRC );
	if ( !b->packet || !b->bundles[0].data ) {
		goto fail;
	}
	for ( j = 0; j < NUM_SRC; j++ ) {
		b->bundles[j].data = b->bundles[0].data + j * blocks * 64;
		b->bundles[j].dataEnd = b->bundles[j].data + blocks * 64;
	}
	InitTables();
	*info = b->info;
	return b;

fail:
	free( table );
	Bink_Close( b );
	return NULL;
}

int Bink_NextFrame( bink_t *b ) {
	static const int	order[3] = { 0, 2, 1 };
	bits_t				s;
	int					i, size, length;
	const u8			*p, *end;

	b->soundUsed = 0;
	if ( b->frame >= b->info.numFrames ) {
		return 0;
	}
	size = b->offsets[b->frame + 1] - b->offsets[b->frame];
	if ( b->read( b->file, b->offsets[b->frame], b->packet, size ) != size ) {
		return 0;
	}
	b->frame++;
	p = b->packet;
	end = p + size;

	for ( i = 0; i < b->numTracks; i++ ) {
		if ( end - p < 4 ) {
			return 0;
		}
		length = Read32( p );
		p += 4;
		if ( length < 0 || length > end - p ) {
			return 0;
		}
		if ( i == 0 && b->info.rate && length > 4 ) {
			InitBits( &s, p + 4, length - 4 );
			while ( BitsLeft( &s ) > 0 && DecodeSoundBlock( b, &s ) ) {
				AlignBits32( &s );
			}
		}
		p += length;
	}

	if ( end - p < 4 ) {
		return 0;
	}
	b->current ^= 1;
	InitBits( &s, p + 4, end - p - 4 );
	for ( i = 0; i < 3; i++ ) {
		if ( !DecodePlane( b, &s, order[i] ) ) {
			return 0;
		}
	}
	return 1;
}

const short *Bink_GetSound( const bink_t *b, int *samples ) {
	*samples = b->info.channels ? b->soundUsed / b->info.channels : 0;
	return b->sound;
}

const unsigned char *Bink_GetPlane( const bink_t *b, int plane, int *stride ) {
	*stride = b->stride[plane];
	return b->pictures[b->current].data[plane];
}

void Bink_GetPicture( const bink_t *b, unsigned char *rgba, int rowBytes ) {
	static int	ready, yTable[256], rv[256], gu[256], gv[256], bu[256];
	const u8	*data[3];
	const u8	*clamp = clampTable + 256;
	int			x, y;

	if ( !ready ) {
		ready = 1;
		for ( x = 0; x < 256; x++ ) {
			yTable[x] = 76309 * ( x - 16 ) + 32768;
			rv[x] = 104597 * ( x - 128 );
			gu[x] = -25675 * ( x - 128 );
			gv[x] = -53279 * ( x - 128 );
			bu[x] = 132201 * ( x - 128 );
		}
	}
	for ( x = 0; x < 3; x++ ) {
		data[x] = b->pictures[b->current].data[x];
	}
	for ( y = 0; y < b->info.height; y++ ) {
		const u8	*py = data[0] + y * b->stride[0];
		const u8	*pu = data[1] + ( y >> 1 ) * b->stride[1];
		const u8	*pv = data[2] + ( y >> 1 ) * b->stride[2];
		u8			*out = rgba + y * rowBytes;

		for ( x = 0; x < b->info.width; x += 2, py += 2, pu++, pv++, out += 8 ) {
			const int	r = rv[*pv], g = gu[*pu] + gv[*pv], bl = bu[*pu];
			int			luma = yTable[py[0]];

			out[0] = clamp[( luma + r ) >> 16];
			out[1] = clamp[( luma + g ) >> 16];
			out[2] = clamp[( luma + bl ) >> 16];
			out[3] = 255;
			luma = yTable[py[1]];
			out[4] = clamp[( luma + r ) >> 16];
			out[5] = clamp[( luma + g ) >> 16];
			out[6] = clamp[( luma + bl ) >> 16];
			out[7] = 255;
		}
	}
}
