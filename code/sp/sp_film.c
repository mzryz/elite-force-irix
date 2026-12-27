/*
===========================================================================
The single player campaign: its films.  See sp_local.h.

"cinematic <film>" plays one between maps, and goes on with the nextmap cvar.
"inGameCinematic <film>" is what the scripts use: the game stands still behind
it.  Any key skips a film.
===========================================================================
*/

#include "../client/client.h"
#include "sp_local.h"
#include "sp_public.h"
#include "bink.h"

#define FILM_SIZE	512		/* of the texture: they are 512 x 384 */
#define FADE_MSEC	1000
#define SOUND_AHEAD	10000	/* samples; the engine has room for 16384 */

extern int	s_soundtime;
extern int	s_rawend[];

static struct {
	bink_t			*bink;
	binkInfo_t		info;
	fileHandle_t	file;
	int				length;
	char			name[MAX_QPATH];
	qboolean		inGame;
	qboolean		fadeIn, fadeOut;
	int				start;			/* cls.realtime, 0 until it's on the screen */
	int				frame;			/* decoded so far */
	int				end;			/* time of the last frame */
	int				lastDraw;		/* framecount, for stereo */
	qboolean		dirty;
	short			*sound;			/* decoded, not handed over yet */
	int				soundSize, soundCount;	/* samples */
	byte			*picture;
	int				rows;
} film;

static int SP_ReadFilm( void *unused, int offset, void *buffer, int length ) {
	if ( offset < 0 || length < 0 || offset > film.length ) {
		return 0;
	}
	if ( FS_FTell( film.file ) != offset ) {
		FS_Seek( film.file, offset, FS_SEEK_SET );
	}
	return FS_Read( buffer, MIN( length, film.length - offset ), film.file );
}

void SP_CloseFilm( void ) {
	Bink_Close( film.bink );
	if ( film.file ) {
		FS_FCloseFile( film.file );
	}
	free( film.sound );
	free( film.picture );
	Com_Memset( &film, 0, sizeof( film ) );
}

/* And on with what comes after it */
static void SP_EndFilm( void ) {
	const qboolean	inGame = film.inGame;
	char			next[MAX_STRING_CHARS];

	SP_CloseFilm();
	S_StopAllSounds();
	if ( inGame ) {
		SPS_Resume();
		return;
	}
	Cvar_VariableStringBuffer( "nextmap", next, sizeof( next ) );
	if ( next[0] ) {
		Cvar_Set( "nextmap", "" );
		Cbuf_AddText( va( "%s\n", next ) );
	}
}

static void SP_KeepSound( void ) {
	int			samples, channels = film.info.channels;
	const short	*sound = Bink_GetSound( film.bink, &samples );

	if ( !samples ) {
		return;
	}
	if ( film.soundCount + samples > film.soundSize ) {
		short *bigger = realloc( film.sound, ( film.soundCount + samples ) * 2 * channels * sizeof( short ) );

		if ( !bigger ) {
			return;
		}
		film.sound = bigger;
		film.soundSize = ( film.soundCount + samples ) * 2;
	}
	Com_Memcpy( film.sound + film.soundCount * channels, sound, samples * channels * sizeof( short ) );
	film.soundCount += samples;
}

/* The films have a good part of a second in advance, more than the engine takes */
static void SP_FeedSound( void ) {
	int channels = film.info.channels, room, count;

	if ( !film.soundCount ) {
		return;
	}
	if ( s_rawend[0] < s_soundtime ) {
		s_rawend[0] = s_soundtime;
	}
	/* in samples of the engine, so this is careful if they are at a lower rate */
	room = SOUND_AHEAD - ( s_rawend[0] - s_soundtime );
	if ( room <= 0 ) {
		return;
	}
	if ( film.info.rate < 44100 ) {
		room /= 2;
	}
	count = MIN( room, film.soundCount );
	S_RawSamples( 0, count, film.info.rate, 2, channels, (const byte *)film.sound, 1.0f, -1 );
	film.soundCount -= count;
	memmove( film.sound, film.sound + count * channels, film.soundCount * channels * sizeof( short ) );
}

void SP_PlayFilm_f( void ) {
	qboolean	inGame = !Q_stricmp( Cmd_Argv( 0 ), "inGameCinematic" );
	char		name[MAX_QPATH];

	if ( Cmd_Argc() < 2 ) {
		Com_Printf( "Usage: %s <film>\n", Cmd_Argv( 0 ) );
		return;
	}
	Com_sprintf( name, sizeof( name ), "video/%s", Cmd_Argv( 1 ) );
	COM_DefaultExtension( name, sizeof( name ), ".bik" );

	SP_CloseFilm();
	film.inGame = inGame;
	film.fadeIn = Cvar_VariableIntegerValue( "cl_VidFadeUp" ) != 0;
	film.fadeOut = Cvar_VariableIntegerValue( "cl_VidFadeDown" ) != 0;
	Q_strncpyz( film.name, name, sizeof( film.name ) );
	/* skipping a cutscene ends here: the film can be skipped on its own */
	if ( inGame && Cvar_VariableIntegerValue( "skippingCinematic" ) ) {
		Cvar_Set( "skippingCinematic", "0" );
		Cvar_Set( "timescale", "1" );
	}

	film.length = FS_FOpenFileRead( name, &film.file, qtrue );
	if ( film.file ) {
		film.bink = Bink_Open( SP_ReadFilm, NULL, &film.info );
	}
	if ( film.bink && film.info.width <= FILM_SIZE && film.info.height <= FILM_SIZE ) {
		film.rows = film.info.width > 256 || film.info.height > 256 ? FILM_SIZE : 256;
		film.picture = calloc( film.rows * film.rows, 4 );
	}
	if ( !film.picture ) {
		Com_Printf( "Can't play %s\n", name );
		SP_EndFilm();
		return;
	}

	S_StopAllSounds();
	Con_Close();
	if ( !inGame ) {
		Key_SetCatcher( Key_GetCatcher() & ~KEYCATCH_UI );
	}
	Com_DPrintf( "Playing %s: %d x %d, %d frames\n", name, film.info.width, film.info.height, film.info.numFrames );
}

qboolean SP_FilmKey( int key ) {
	/* not the wheel, and not in the first moment: a key may still be down */
	if ( !film.bink || key == K_CONSOLE || key == K_MWHEELUP || key == K_MWHEELDOWN ) {
		return qfalse;
	}
	if ( film.start && cls.realtime - film.start > 500 ) {
		SP_EndFilm();
	}
	return qtrue;
}

static void SP_FadeFilm( float light ) {
	vec4_t black = { 0, 0, 0, 0 };

	if ( light < 1 ) {
		black[3] = 1 - MAX( light, 0 );
		SCR_FillRect( 0, 0, SCREEN_WIDTH, SCREEN_HEIGHT, black );
	}
}

qboolean SP_DrawFilm( void ) {
	const int	w = cls.glconfig.vidWidth, h = cls.glconfig.vidHeight;
	int			wanted, time, i, filmW, filmH;

	if ( !film.bink ) {
		return qfalse;
	}
	if ( !film.start ) {
		film.start = MAX( cls.realtime, 1 );
	}
	time = cls.realtime - film.start;

	if ( cls.framecount != film.lastDraw ) {
		film.lastDraw = cls.framecount;
		wanted = MIN( (int)( time * film.info.fps / 1000 ) + 1, film.info.numFrames );
		if ( wanted - film.frame > 8 ) {
			/* something held us up: go on from here instead of hurrying after it */
			film.start += ( wanted - film.frame - 1 ) * 1000 / film.info.fps;
			wanted = film.frame + 1;
		}
		while ( film.frame < wanted ) {
			if ( !Bink_NextFrame( film.bink ) ) {
				Com_Printf( "%s is damaged\n", film.name );
				SP_EndFilm();
				return qtrue;
			}
			film.frame++;
			film.dirty = qtrue;
			SP_KeepSound();
		}
		SP_FeedSound();
		if ( film.dirty ) {
			film.dirty = qfalse;
			Bink_GetPicture( film.bink, film.picture, film.rows * 4 );
			/* no black from below when it's magnified */
			for ( i = film.info.height; i < MIN( film.info.height + 2, film.rows ); i++ ) {
				Com_Memcpy( film.picture + i * film.rows * 4,
					film.picture + ( film.info.height - 1 ) * film.rows * 4, film.rows * 4 );
			}
		}
	}

	/* the whole width or height, and never out of shape */
	filmW = w;
	filmH = w * film.info.height / film.info.width;
	if ( filmH > h + 4 ) {
		filmH = h;
		filmW = h * film.info.width / film.info.height;
	}
	re.SetColor( g_color_table[0] );
	re.DrawStretchPic( 0, 0, w, h, 0, 0, 0, 0, cls.whiteShader );
	re.SetColor( NULL );
	/* the texture is higher than the film: the rest falls off the screen */
	re.DrawStretchRaw( ( w - filmW ) / 2, ( h - filmH ) / 2, filmW * film.rows / film.info.width,
		filmH * film.rows / film.info.height, film.rows, film.rows, film.picture, 0, qtrue );

	if ( film.fadeIn ) {
		SP_FadeFilm( (float)time / FADE_MSEC );
	}
	if ( film.frame >= film.info.numFrames ) {
		if ( !film.end ) {
			film.end = cls.realtime;
		}
		time = cls.realtime - film.end;
		if ( film.fadeOut ) {
			SP_FadeFilm( 1 - (float)time / FADE_MSEC );
		}
		if ( time >= ( film.fadeOut ? FADE_MSEC : 1000 / film.info.fps ) ) {
			SP_EndFilm();
		}
	}
	return qtrue;
}
