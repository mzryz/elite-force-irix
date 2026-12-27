// The game's data files (.IBI, .rof, .nav, .sqd) are little endian, and the
// numbers in the scripts aren't aligned.  Going through single bytes works on
// any machine.
#ifndef EF_ENDIAN_H
#define EF_ENDIAN_H

#include <string.h>

// What the 4 bytes at p mean, as a native integer
inline unsigned int EF_LE32( const void *p )
{
	const unsigned char *b = (const unsigned char *) p;
	return b[0] | ( b[1] << 8 ) | ( b[2] << 16 ) | ( (unsigned int) b[3] << 24 );
}

// Convert ints or floats in place.  The same operation goes both ways.
inline void EF_ConvertLE32( void *data, int count )
{
	unsigned char *b = (unsigned char *) data;

	for ( ; count > 0; count--, b += 4 )
	{
		unsigned int v = EF_LE32( b );
		memcpy( b, &v, 4 );
	}
}

#endif
