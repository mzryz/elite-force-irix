/*
===========================================================================
The single player campaign: hosting the game.  See sp_local.h.

The game library holds both the game and the client game.  This stands in for
the server and the network between them: it has the world that entities are
linked into, runs the game 20 times a second, hands the client game a snapshot
of each step, and keeps the saved games.

Based on the bridge of VoyagerSP-Android.
===========================================================================
*/

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <time.h>
#include "ef_compat.h"
#include "q_shared.h"
#include "g_public.h"
#include "tr_types.h"
#include "cg_public.h"			// cgameImport_t, snapshot_t
#include "vmachine.h"			// cgameExport_t
#include "sp_local.h"

// These have C++ names in the game's headers
#define Com_Printf	Use_SP_ComPrintf_or_SP_Log
#define Com_Error	Use_SP_ComError

// The engine
extern "C" {
	int			Sys_Milliseconds( void );
	int			Cmd_Argc( void );
	char		*Cmd_Argv( int arg );
	void		Cmd_ArgsBuffer( char *buffer, int bufferLength );
	void		Cmd_TokenizeString( const char *text );
	void		Cmd_AddCommand( const char *name, void (*function)( void ) );
	void		Cbuf_AddText( const char *text );
	void		CL_SetUserCmdValue( int userCmdValue, float sensitivityScale );
	unsigned	Com_BlockChecksum( const void *buffer, int length );

	int			FS_Seek( fileHandle_t f, long offset, int origin );
	int			FS_FOpenFileWrite_HomeData( const char *qpath );
	void		FS_BaseDir_Rename_HomeData( const char *from, const char *to, qboolean safe );
	const char	*FS_GetCurrentGameDir( void );
	long		FS_FOpenFileRead( const char *qpath, fileHandle_t *file, qboolean uniqueFILE );
	int			FS_FOpenFileByMode( const char *qpath, fileHandle_t *f, fsMode_t mode );
	int			FS_Read( void *buffer, int len, fileHandle_t f );
	int			FS_Write( const void *buffer, int len, fileHandle_t f );
	void		FS_FCloseFile( fileHandle_t f );
	long		FS_ReadFile( const char *qpath, void **buffer );
	void		FS_FreeFile( void *buffer );
	int			FS_GetFileList( const char *path, const char *ext, char *listbuf, int bufsize );

	cvar_t		*Cvar_Get( const char *name, const char *value, int flags );
	void		Cvar_Set( const char *name, const char *value );
	int			Cvar_Flags( const char *name );
	int			Cvar_VariableIntegerValue( const char *name );
	void		Cvar_VariableStringBuffer( const char *name, char *buf, int bufsize );
	char		*Cvar_InfoString_Big( int bit );
	void		Cvar_Register( vmCvar_t *vmCvar, const char *varName, const char *defaultValue, int flags );
	void		Cvar_Update( vmCvar_t *vmCvar );

	void		CM_LoadMap( const char *name, qboolean clientload, int *checksum );
	char		*CM_EntityString( void );
	int			CM_NumInlineModels( void );
	int			CM_InlineModel( int index );
	void		CM_ModelBounds( int model, vec3_t mins, vec3_t maxs );
	int			CM_PointContents( const vec3_t p, int model );
	int			CM_TransformedPointContents( const vec3_t p, int model, const vec3_t origin, const vec3_t angles );
	void		CM_BoxTrace( trace_t *results, const vec3_t start, const vec3_t end,
					const vec3_t mins, const vec3_t maxs, int model, int brushmask, int capsule );
	void		CM_TransformedBoxTrace( trace_t *results, const vec3_t start, const vec3_t end,
					const vec3_t mins, const vec3_t maxs, int model, int brushmask,
					const vec3_t origin, const vec3_t angles, int capsule );
	int			CM_TempBoxModel( const vec3_t mins, const vec3_t maxs, int capsule );
	int			CM_PointLeafnum( const vec3_t p );
	int			CM_LeafArea( int leafnum );
	int			CM_LeafCluster( int leafnum );
	unsigned char *CM_ClusterPVS( int cluster );
	qboolean	CM_AreasConnected( int area1, int area2 );
	void		CM_AdjustAreaPortalState( int area1, int area2, qboolean open );
	int			CM_BoxLeafnums( const vec3_t mins, const vec3_t maxs, int *list, int listsize, int *lastLeaf );
}

#define ENGINE_CVAR_NONEXISTENT	( (int)0x80000000 )

#define FRAME_MSEC		50			// one step of the game
#define MAX_CATCHUP		5			// steps in one frame, before it slows down instead
#define SNAPSHOTS		4			// a power of 2
#define SERVER_COMMANDS	256			// a power of 2
#define CS_SIZE			1024		// longest configstring

typedef game_export_t *(*getGameAPI_t)( game_import_t * );
typedef int (*gameSyscall_t)( int arg, ... );
typedef void (*dllEntry_t)( gameSyscall_t );
typedef int (*vmMain_t)( int command, int, int, int, int, int, int, int, int );

// These survive from map to map
static void				*g_module;
static vmMain_t			g_vmMain;
static game_export_t	*ge;
static fileHandle_t		g_saveFile;
static struct {
	char			name[64];
	unsigned char	*data;
	int				size, used;
	int				picture;		// where it goes in data
	qboolean		making, ready;
} g_newSave;
static unsigned char	g_picture[256 * 256 * 4];
static qboolean			g_wantPicture;
char					sp_saveComment[SP_COMMENT_SIZE];

// These don't: see SP_ResetLevel
static struct level_s {
	char			map[64];
	qboolean		active;				// the client game has been started
	int				time;
	int				residual;			// not simulated yet
	qboolean		paused;
	qboolean		autosavePending;
	qboolean		transition;			// one has already been asked for

	// the world
	gentity_t		*linked[MAX_GENTITIES];
	int				numLinked;
	int				linkSlot[MAX_GENTITIES];	// + 1, or 0 when it isn't linked
	int				area[MAX_GENTITIES][2];		// that a brush model is in, -1 if none
	qboolean		portalOpen[MAX_GENTITIES];

	// for the client game
	int				snapshotNum;		// the latest
	int				firstTime;
	int				cmdNum;
	int				weapon;
	usercmd_t		cmd;
	int				serverCommandNum;	// the latest
	int				voiceEnd[MAX_GENTITIES];
	snapshot_t		snapshots[SNAPSHOTS];
	char			serverCommands[SERVER_COMMANDS][CS_SIZE];
} lv;

static char				g_configstrings[MAX_CONFIGSTRINGS][CS_SIZE];
static gameState_t		g_gameState;
static int				g_soundOverride[MAX_GENTITIES];

// The picture in the saved game that's being loaded
static unsigned char	g_loadShot[256 * 256 * 4];
static qboolean			g_loadShotValid;

static int CG_Call( int command, int arg0 = 0, int arg1 = 0 )
{
	return g_vmMain( command, arg0, arg1, 0, 0, 0, 0, 0, 0 );
}

static gentity_t *EntityNum( int num )
{
	return (gentity_t *)( (byte *) ge->gentities + ge->gentitySize * num );
}

static int NumOfEntity( const gentity_t *ent )
{
	return ( (byte *) ent - (byte *) ge->gentities ) / ge->gentitySize;
}

static void CopyString( char *dest, const char *src, int size )
{
	strncpy( dest, src ? src : "", size - 1 );
	dest[size - 1] = 0;
}

/*
===============================================================================

THE WORLD

===============================================================================
*/

static qboolean BoxesTouch( const vec3_t mins1, const vec3_t maxs1, const vec3_t mins2, const vec3_t maxs2 )
{
	return (qboolean)( mins1[0] <= maxs2[0] && maxs1[0] >= mins2[0]
		&& mins1[1] <= maxs2[1] && maxs1[1] >= mins2[1]
		&& mins1[2] <= maxs2[2] && maxs1[2] >= mins2[2] );
}

static void W_UnlinkEntity( gentity_t *ent )
{
	int num = NumOfEntity( ent );
	int slot = lv.linkSlot[num];

	ent->linked = qfalse;
	if ( !slot ) {
		return;
	}
	lv.linkSlot[num] = 0;
	lv.numLinked--;
	if ( slot - 1 != lv.numLinked ) {
		gentity_t *last = lv.linked[lv.numLinked];

		lv.linked[slot - 1] = last;
		lv.linkSlot[NumOfEntity( last )] = slot;
	}
}

// See SV_LinkEntity
static void W_LinkEntity( gentity_t *ent )
{
	int		num = NumOfEntity( ent );
	int		i;

	if ( ent->bmodel && ( ent->currentAngles[0] || ent->currentAngles[1] || ent->currentAngles[2] ) ) {
		// expand for rotation
		float radius = 0;

		for ( i = 0; i < 3; i++ ) {
			float a = (float) fabs( ent->mins[i] );
			float b = (float) fabs( ent->maxs[i] );
			float c = a > b ? a : b;

			radius += c * c;
		}
		radius = (float) sqrt( radius );
		for ( i = 0; i < 3; i++ ) {
			ent->absmin[i] = ent->currentOrigin[i] - radius - 1;
			ent->absmax[i] = ent->currentOrigin[i] + radius + 1;
		}
	} else {
		for ( i = 0; i < 3; i++ ) {
			ent->absmin[i] = ent->currentOrigin[i] + ent->mins[i] - 1;
			ent->absmax[i] = ent->currentOrigin[i] + ent->maxs[i] + 1;
		}
	}

	if ( ent->bmodel ) {
		// doors are in the two areas that they separate
		int leafs[128], lastLeaf;
		int count = CM_BoxLeafnums( ent->absmin, ent->absmax, leafs, 128, &lastLeaf );

		lv.area[num][0] = lv.area[num][1] = -1;
		for ( i = 0; i < count; i++ ) {
			int area = CM_LeafArea( leafs[i] );

			if ( area == -1 ) {
				continue;
			}
			if ( lv.area[num][0] != -1 && lv.area[num][0] != area ) {
				lv.area[num][1] = area;
			} else {
				lv.area[num][0] = area;
			}
		}
	}

	// what the client game takes it for
	if ( ent->bmodel ) {
		ent->s.solid = SOLID_BMODEL;
	} else if ( ent->contents & ( CONTENTS_SOLID | CONTENTS_BODY ) ) {
		int x = (int) ent->maxs[0];
		int zd = (int) -ent->mins[2];
		int zu = (int)( ent->maxs[2] + 32 );

		x = x < 1 ? 1 : x > 255 ? 255 : x;
		zd = zd < 1 ? 1 : zd > 255 ? 255 : zd;
		zu = zu < 1 ? 1 : zu > 255 ? 255 : zu;
		ent->s.solid = ( zu << 16 ) | ( zd << 8 ) | x;
	} else {
		ent->s.solid = 0;
	}

	ent->linked = qtrue;
	if ( !lv.linkSlot[num] ) {
		lv.linked[lv.numLinked++] = ent;
		lv.linkSlot[num] = lv.numLinked;
	}
}

// Of a linked entity, or 0 if it can't be hit
static int ClipHandle( const gentity_t *ent )
{
	if ( !ent->bmodel ) {
		return CM_TempBoxModel( ent->mins, ent->maxs, 0 );
	}
	return ent->s.modelindex > 0 ? CM_InlineModel( ent->s.modelindex ) : 0;
}

// See SV_Trace
static void W_Trace( trace_t *results, const vec3_t start, const vec3_t mins, const vec3_t maxs,
	const vec3_t end, int passEntityNum, int contentmask )
{
	vec3_t		boxmins, boxmaxs;
	gentity_t	*pass = NULL, *passOwner = NULL;
	int			i;

	if ( !mins ) {
		mins = vec3_origin;
	}
	if ( !maxs ) {
		maxs = vec3_origin;
	}

	CM_BoxTrace( results, start, end, mins, maxs, 0, contentmask, 0 );
	results->entityNum = results->fraction != 1.0f ? ENTITYNUM_WORLD : ENTITYNUM_NONE;
	if ( results->fraction == 0 ) {
		return;
	}

	for ( i = 0; i < 3; i++ ) {
		boxmins[i] = ( start[i] < end[i] ? start[i] : end[i] ) + mins[i] - 1;
		boxmaxs[i] = ( start[i] > end[i] ? start[i] : end[i] ) + maxs[i] + 1;
	}

	// don't hit what belongs together, like a shooter and the projectile
	if ( passEntityNum >= 0 && passEntityNum < ge->num_entities ) {
		pass = EntityNum( passEntityNum );
		passOwner = pass->owner;
	}

	for ( i = 0; i < lv.numLinked; i++ ) {
		gentity_t	*ent = lv.linked[i];
		trace_t		tr;
		int			handle;

		if ( !( ent->contents & contentmask ) || !BoxesTouch( ent->absmin, ent->absmax, boxmins, boxmaxs ) ) {
			continue;
		}
		if ( pass && ( ent == pass || ent == passOwner || ent->owner == pass
			|| ( passOwner && ent->owner == passOwner ) ) ) {
			continue;
		}
		handle = ClipHandle( ent );
		if ( !handle ) {
			continue;
		}
		CM_TransformedBoxTrace( &tr, start, end, mins, maxs, handle, contentmask,
			ent->currentOrigin, ent->bmodel ? ent->currentAngles : vec3_origin, 0 );
		if ( tr.allsolid ) {
			results->allsolid = qtrue;
		}
		if ( tr.startsolid ) {
			results->startsolid = qtrue;
		}
		if ( tr.fraction < results->fraction ) {
			qboolean startsolid = results->startsolid;

			*results = tr;
			results->entityNum = NumOfEntity( ent );
			if ( startsolid ) {
				results->startsolid = qtrue;
			}
		}
	}
}

static void W_TimedTrace( trace_t *results, const vec3_t start, const vec3_t mins, const vec3_t maxs,
	const vec3_t end, int passEntityNum, int contentmask )
{
	double clock = SP_Clock();

	W_Trace( results, start, mins, maxs, end, passEntityNum, contentmask );
	SP_AddTime( SPT_TRACES, clock, 1 );
}

static int W_PointContents( const vec3_t p, int passEntityNum )
{
	int contents = CM_PointContents( p, 0 );

	for ( int i = 0; i < lv.numLinked; i++ ) {
		gentity_t *ent = lv.linked[i];

		if ( ent->bmodel && ent->s.modelindex > 0 && BoxesTouch( p, p, ent->absmin, ent->absmax )
			&& NumOfEntity( ent ) != passEntityNum ) {
			contents |= CM_TransformedPointContents( p, CM_InlineModel( ent->s.modelindex ),
				ent->currentOrigin, ent->currentAngles );
		}
	}
	return contents;
}

static qboolean W_InPVSIgnorePortals( const vec3_t p1, const vec3_t p2 )
{
	byte	*mask = CM_ClusterPVS( CM_LeafCluster( CM_PointLeafnum( p1 ) ) );
	int		cluster = CM_LeafCluster( CM_PointLeafnum( p2 ) );

	return (qboolean)( cluster >= 0 && ( mask[cluster >> 3] & ( 1 << ( cluster & 7 ) ) ) );
}

static qboolean W_InPVS( const vec3_t p1, const vec3_t p2 )
{
	return (qboolean)( W_InPVSIgnorePortals( p1, p2 )
		&& CM_AreasConnected( CM_LeafArea( CM_PointLeafnum( p1 ) ), CM_LeafArea( CM_PointLeafnum( p2 ) ) ) );
}

static void W_SetBrushModel( gentity_t *ent, const char *name )
{
	if ( !name || name[0] != '*' ) {
		ent->bmodel = qfalse;
		return;
	}
	ent->s.modelindex = atoi( name + 1 );
	CM_ModelBounds( CM_InlineModel( ent->s.modelindex ), ent->mins, ent->maxs );
	ent->bmodel = qtrue;
	ent->contents = -1;		// we don't know exactly what is in the brushes
	W_LinkEntity( ent );
}

static int W_EntitiesInBox( const vec3_t mins, const vec3_t maxs, gentity_t **list, int maxcount )
{
	int count = 0;

	for ( int i = 0; i < lv.numLinked && count < maxcount; i++ ) {
		if ( BoxesTouch( lv.linked[i]->absmin, lv.linked[i]->absmax, mins, maxs ) ) {
			list[count++] = lv.linked[i];
		}
	}
	return count;
}

static qboolean W_EntityContact( const vec3_t mins, const vec3_t maxs, const gentity_t *ent )
{
	trace_t	tr;
	int		handle;

	if ( !BoxesTouch( ent->absmin, ent->absmax, mins, maxs ) ) {
		return qfalse;
	}
	handle = ClipHandle( ent );
	if ( !handle ) {
		return qfalse;
	}
	CM_TransformedBoxTrace( &tr, vec3_origin, vec3_origin, mins, maxs, handle, -1,
		ent->currentOrigin, ent->bmodel ? ent->currentAngles : vec3_origin, 0 );
	return tr.startsolid;
}

static void W_AdjustAreaPortalState( gentity_t *ent, qboolean open )
{
	int num = NumOfEntity( ent );

	// the collision code counts, so don't tell it the same thing twice
	if ( lv.area[num][1] != -1 && lv.portalOpen[num] != open ) {
		lv.portalOpen[num] = open;
		CM_AdjustAreaPortalState( lv.area[num][0], lv.area[num][1], open );
	}
}

static qboolean W_AreasConnected( int area1, int area2 )
{
	return CM_AreasConnected( area1, area2 );
}

/*
===============================================================================

SAVED GAMES

Like the original's, a file is a row of chunks: what it is, the length, a
checksum, the data and a magic number.  All of it is in the byte order of this
machine, so an Octane can't read a PC's.

A new one is made in memory.  It's written after the next frame, when there is
a picture of the scene to go into it.

===============================================================================
*/

#define SAVE_MAGIC	0x1234abcdU
#define SAVE_CHUNK( a, b, c, d )	( ( (unsigned)(a) << 24 ) | ( (b) << 16 ) | ( (c) << 8 ) | (d) )

static void CloseSave( void )
{
	if ( g_saveFile ) {
		FS_FCloseFile( g_saveFile );
		g_saveFile = 0;
	}
}

static void SaveError( const char *what, unsigned id )
{
	CloseSave();
	SP_ComError( ERR_DROP, "Can't load this saved game: %s (%c%c%c%c)", what,
		id >> 24, ( id >> 16 ) & 255, ( id >> 8 ) & 255, id & 255 );
}

static qboolean I_AppendToSaveGame( unsigned long chunk, void *data, int length )
{
	unsigned		header[3], magic = SAVE_MAGIC;
	const int		size = g_newSave.used + sizeof( header ) + length + sizeof( magic );
	unsigned char	*to;

	if ( !g_newSave.making ) {
		return qfalse;
	}
	if ( size > g_newSave.size ) {
		to = (unsigned char *) realloc( g_newSave.data, size * 2 );
		if ( !to ) {
			SP_ComError( ERR_DROP, "Not enough memory to save the game" );
		}
		g_newSave.data = to;
		g_newSave.size = size * 2;
	}
	to = g_newSave.data + g_newSave.used;
	header[0] = (unsigned) chunk;
	header[1] = length;
	header[2] = Com_BlockChecksum( data, length );
	memcpy( to, header, sizeof( header ) );
	if ( length > 0 ) {
		memcpy( to + sizeof( header ), data, length );
	}
	memcpy( to + sizeof( header ) + length, &magic, sizeof( magic ) );
	g_newSave.used = size;
	return qtrue;
}

// With a length of 0, data is a buffer for a string of up to maxLength
static int ReadChunk( unsigned chunk, void *data, int length, int maxLength, void **allocated, qboolean optional )
{
	unsigned	header[3], magic = 0;
	int			got;
	void		*buffer = data;

	if ( !g_saveFile ) {
		return 0;
	}
	got = FS_Read( header, sizeof( header ), g_saveFile );
	if ( got != sizeof( header ) || header[0] != chunk ) {
		if ( optional ) {
			FS_Seek( g_saveFile, -got, FS_SEEK_CUR );
			return 0;
		}
		SaveError( "something is missing", chunk );
	}
	if ( header[1] > 0x1000000 || ( data && length && header[1] != (unsigned) length )
		|| ( data && !length && header[1] > (unsigned) maxLength ) ) {
		SaveError( "it has another size", chunk );
	}
	if ( !data ) {
		buffer = malloc( header[1] ? header[1] : 1 );
	}
	FS_Read( buffer, header[1], g_saveFile );
	FS_Read( &magic, sizeof( magic ), g_saveFile );
	if ( magic != SAVE_MAGIC || Com_BlockChecksum( buffer, header[1] ) != header[2] ) {
		SaveError( "it's damaged", chunk );
	}
	if ( !data ) {
		if ( allocated ) {
			*allocated = buffer;
		} else {
			free( buffer );
		}
	}
	return header[1];
}

static int I_ReadFromSaveGame( unsigned long chunk, void *data, int length, void **allocated )
{
	return ReadChunk( (unsigned) chunk, data, length, 0x1000000, allocated, qfalse );
}

static int I_ReadFromSaveGameOptional( unsigned long chunk, void *data, int length, void **allocated )
{
	return ReadChunk( (unsigned) chunk, data, length, 0x1000000, allocated, qtrue );
}

static void ReadString( unsigned chunk, char *buffer, int size )
{
	buffer[0] = 0;
	ReadChunk( chunk, buffer, 0, size, NULL, qfalse );
	buffer[size - 1] = 0;
}

static void WriteString( unsigned chunk, const char *string )
{
	I_AppendToSaveGame( chunk, (void *) string, strlen( string ) + 1 );
}

// What the player takes along to another map
static void CarriedCvar( int num, char *name )
{
	if ( num == 0 ) {
		strcpy( name, "playersave" );
	} else if ( num <= 4 ) {
		sprintf( name, "playerammo%d", num - 1 );
	} else {
		sprintf( name, "borgadapt%d", num - 5 );
	}
}
#define NUM_CARRIED	( 1 + 4 + 32 )

static unsigned CarriedChunk( int num )
{
	return num == 0 ? SAVE_CHUNK( 'C', 'V', 'S', 'V' ) : num <= 4 ? SAVE_CHUNK( 'A', 'M', 'M', 'O' )
		: SAVE_CHUNK( 'A', 'D', 'P', 'T' );
}

static void StoreSave( void )
{
	char			path[128], current[128];
	unsigned		sum;
	fileHandle_t	f;
	qboolean		written;

	if ( !g_newSave.ready ) {
		return;
	}
	g_newSave.ready = qfalse;
	sum = Com_BlockChecksum( g_picture, sizeof( g_picture ) );
	memcpy( g_newSave.data + g_newSave.picture, g_picture, sizeof( g_picture ) );
	memcpy( g_newSave.data + g_newSave.picture - 4, &sum, 4 );

	// a full disk leaves the last one alone
	f = FS_FOpenFileWrite_HomeData( "saves/current.sav" );
	written = (qboolean)( f && FS_Write( g_newSave.data, g_newSave.used, f ) == g_newSave.used );
	if ( f ) {
		FS_FCloseFile( f );
	}
	if ( !written ) {
		SP_ComPrintf()( "Can't write the saved game %s\n", g_newSave.name );
		return;
	}
	snprintf( path, sizeof( path ), "%s/saves/%s.sav", FS_GetCurrentGameDir(), g_newSave.name );
	snprintf( current, sizeof( current ), "%s/saves/current.sav", FS_GetCurrentGameDir() );
	FS_BaseDir_Rename_HomeData( current, path, qfalse );
}

// While a menu covers the game there's the picture from just before it
extern "C" void SP_WantPicture( void )
{
	g_wantPicture = qtrue;
}

static void TakePicture( void )
{
	if ( g_wantPicture || ( g_newSave.ready && !SP_MenuPaused() ) ) {
		g_wantPicture = qfalse;
		SPR_ReadPicture( g_picture );
	}
	StoreSave();
}

/*
A full one has everything in the map.  An entry save has only the player and
what the scripts remember: it's made on arrival, and starts the map again.
*/
static void WriteSave( const char *name, qboolean entry )
{
	static char	text[CS_SIZE];
	char	comment[SP_COMMENT_SIZE], map[1024];
	int		i, count, number, zero = 0;

	StoreSave();		// if there's still another
	g_newSave.used = 0;
	g_newSave.making = qtrue;
	CopyString( g_newSave.name, name, sizeof( g_newSave.name ) );

	// The menu wants the description, the time, the date and the map
	time_t		now = time( NULL );
	struct tm	*local = localtime( &now );

	memset( comment, 0, sizeof( comment ) );
	if ( !strcmp( name, "auto" ) ) {
		snprintf( comment, 63, "Autosave - %s", lv.map );
	} else {
		CopyString( comment, sp_saveComment[0] ? sp_saveComment : lv.map, 63 );
	}
	strftime( comment + 64, 9, "%H:%M:%S", local );
	strftime( comment + 73, 9, "%m/%d/%y", local );
	CopyString( comment + 84, lv.map, sizeof( comment ) - 84 );
	sp_saveComment[0] = 0;
	I_AppendToSaveGame( SAVE_CHUNK( 'C', 'O', 'M', 'M' ), comment, sizeof( comment ) );

	I_AppendToSaveGame( SAVE_CHUNK( 'S', 'H', 'O', 'T' ), g_picture, sizeof( g_picture ) );
	g_newSave.picture = g_newSave.used - sizeof( g_picture ) - 4;

	memset( map, 0, sizeof( map ) );
	CopyString( map, lv.map, sizeof( map ) );
	I_AppendToSaveGame( SAVE_CHUNK( 'M', 'P', 'C', 'M' ), map, sizeof( map ) );

	// The game marks its cvars that belong in here as userinfo
	const char *info = Cvar_InfoString_Big( CVAR_USERINFO );

	for ( i = count = 0; info[i]; i++ ) {
		count += info[i] == '\\';
	}
	count /= 2;
	I_AppendToSaveGame( SAVE_CHUNK( 'C', 'V', 'C', 'N' ), &count, sizeof( count ) );
	for ( i = 0; i < count * 2; i++ ) {
		int length = 0;

		for ( info++; *info && *info != '\\'; info++ ) {
			if ( length < 255 ) {
				text[length++] = *info;
			}
		}
		text[length] = 0;
		WriteString( i & 1 ? SAVE_CHUNK( 'V', 'A', 'L', 'U' ) : SAVE_CHUNK( 'C', 'V', 'A', 'R' ), text );
	}

	number = entry;
	I_AppendToSaveGame( SAVE_CHUNK( 'G', 'A', 'M', 'E' ), &number, sizeof( number ) );
	if ( entry ) {
		for ( i = 0; i < NUM_CARRIED; i++ ) {
			char cvar[32];

			CarriedCvar( i, cvar );
			Cvar_VariableStringBuffer( cvar, text, sizeof( text ) );
			WriteString( CarriedChunk( i ), text );
		}
	}
	I_AppendToSaveGame( SAVE_CHUNK( 'T', 'I', 'M', 'E' ), &lv.time, sizeof( lv.time ) );
	I_AppendToSaveGame( SAVE_CHUNK( 'T', 'I', 'M', 'R' ), &zero, sizeof( zero ) );

	// The entities refer to models and sounds by their number in here
	for ( i = count = 0; i < MAX_CONFIGSTRINGS; i++ ) {
		count += i != CS_SYSTEMINFO && g_configstrings[i][0];
	}
	I_AppendToSaveGame( SAVE_CHUNK( 'C', 'S', 'C', 'N' ), &count, sizeof( count ) );
	for ( i = 0; i < MAX_CONFIGSTRINGS; i++ ) {
		if ( i != CS_SYSTEMINFO && g_configstrings[i][0] ) {
			I_AppendToSaveGame( SAVE_CHUNK( 'C', 'S', 'I', 'N' ), &i, sizeof( i ) );
			WriteString( SAVE_CHUNK( 'C', 'S', 'D', 'A' ), g_configstrings[i] );
		}
	}

	ge->WriteLevel( entry );
	g_newSave.making = qfalse;
	g_newSave.ready = qtrue;
	SP_Log( "Saving %s: map %s, time %d%s\n", name, lv.map, lv.time, entry ? ", on entry" : "" );
}

extern "C" int SP_AllowedToSave( void )
{
	return ge && lv.active && ge->GameAllowedToSaveHere();
}

extern "C" void SP_SaveGame( const char *name )
{
	if ( !lv.active ) {
		SP_ComPrintf()( "There is no game to save\n" );
	} else if ( SP_AllowedToSave() ) {
		if ( !strcmp( name, "auto" ) ) {
			lv.autosavePending = qfalse;
		}
		WriteSave( name, qfalse );
	} else if ( !strcmp( name, "auto" ) ) {
		lv.autosavePending = qtrue;		// after the cutscene
	} else {
		SP_ComPrintf()( "Can't save during a cutscene\n" );
	}
}

/*
===============================================================================

THE GAME'S SIDE OF THE INTERFACE

===============================================================================
*/

static int I_FS_ReadFile( const char *name, void **buffer )
{
	return FS_ReadFile( name, buffer );
}

static void *I_Malloc( int bytes )
{
	return malloc( bytes );
}

static void I_Free( void *memory )
{
	free( memory );
}

static void I_WriteCam( const char *text )
{
	fileHandle_t f = 0;

	FS_FOpenFileByMode( "cameras.map", &f, FS_APPEND );
	if ( f ) {
		FS_Write( text, strlen( text ), f );
		FS_FCloseFile( f );
	}
}

static void I_DropClient( int num, const char *reason )
{
	SP_ComError( ERR_DROP, "%s", reason );
}

static void I_SendServerCommand( int num, const char *fmt, ... )
{
	va_list ap;

	lv.serverCommandNum++;
	va_start( ap, fmt );
	vsnprintf( lv.serverCommands[lv.serverCommandNum & ( SERVER_COMMANDS - 1 )], CS_SIZE, fmt, ap );
	va_end( ap );
}

static void I_SetConfigstring( int num, const char *string )
{
	if ( num < 0 || num >= MAX_CONFIGSTRINGS ) {
		SP_ComError( ERR_DROP, "SetConfigstring: bad index %d", num );
	}
	CopyString( g_configstrings[num], string, CS_SIZE );
	// the client game gets all of them at its start
	if ( lv.active ) {
		I_SendServerCommand( 0, "cs %i \"%s\"", num, g_configstrings[num] );
	}
}

static void I_GetConfigstring( int num, char *buffer, int size )
{
	if ( num < 0 || num >= MAX_CONFIGSTRINGS ) {
		SP_ComError( ERR_DROP, "GetConfigstring: bad index %d", num );
	}
	CopyString( buffer, g_configstrings[num], size );
}

static void I_GetUserinfo( int num, char *buffer, int size )
{
	static const char *const	names[] = { "headModel", "torsoModel", "legsModel" };
	static const char *const	standard[] = { "munro/default", "hazard/default", "hazard/default" };
	char						model[3][MAX_QPATH];

	for ( int i = 0; i < 3; i++ ) {
		Cvar_VariableStringBuffer( names[i], model[i], sizeof( model[i] ) );
		if ( !model[i][0] ) {
			strcpy( model[i], standard[i] );
		}
	}
	snprintf( buffer, size, "\\name\\Munro\\headModel\\%s\\torsoModel\\%s\\legsModel\\%s\\sex\\m\\hc\\200",
		model[0], model[1], model[2] );
}

static void I_SetUserinfo( int num, const char *buffer )
{
}

static void I_GetServerinfo( char *buffer, int size )
{
	CopyString( buffer, g_configstrings[CS_SERVERINFO], size );
}

/*
The game waits for a line of dialog for as long as its speaker's entry isn't 0.
Meanwhile it's the shape of the mouth, from 1 to 8, that the original took from
the loudness of the voice.
*/
static void UpdateVoices( void )
{
	for ( int i = 0; i < MAX_GENTITIES; i++ ) {
		if ( lv.voiceEnd[i] > lv.time ) {
			unsigned shape = lv.time / 80 + i * 131;

			shape = shape * 1103515245 + 12345;
			g_soundOverride[i] = 1 + ( ( shape >> 16 ) & 7 );
		} else {
			g_soundOverride[i] = 0;
		}
	}
}

/*
===============================================================================

AMBIENT SOUND

The sets in sound/sound.txt: a loop, with other sounds at random moments.

===============================================================================
*/

#define AS_MAX_SETS      512
#define AS_MAX_SUBWAVES  9
struct as_set_t {
	char name[64];
	int  type;                       // 0 general, 1 local, 2 bmodel
	int  tbwMin, tbwMax;             // seconds
	int  volMin, volMax;             // 0..255
	int  radius;
	int  looped;                     // sfxHandle, 0 = none
	int  subWaves[AS_MAX_SUBWAVES];
	int  numSubWaves;
	int  nextWave;                   // realtime ms of next general-set subwave
};
static as_set_t s_asSets[AS_MAX_SETS];
static int      s_asNumSets = 0;
static const float s_asZero[3] = {0,0,0};

// Local string helpers — the engine's q_shared funcs are C-linkage and not visible to this C++ TU.
static int  AS_lc(int c){ return (c>='A'&&c<='Z') ? c+32 : c; }
static int  AS_stricmp(const char* a, const char* b){
	for(;;){ int ca=AS_lc((unsigned char)*a), cb=AS_lc((unsigned char)*b); if(ca!=cb) return ca-cb; if(!ca) return 0; a++; b++; }
}
static void AS_strcpy(char* d, const char* s, int n){ if(n<=0) return; int i=0; for(; i<n-1 && s[i]; i++) d[i]=s[i]; d[i]=0; }
// Self-contained tokenizer (avoids C/C++ linkage mismatch vs the engine's C COM_Parse).
// allowNL=false returns "" at end of line (for the subWaves "<prefix> <name>... EOL" grammar).
// Handles // and /* */ comments, "quoted" set names, and standalone { } tokens.
static char* AS_Tok(char** dp, bool allowNL){
	static char tok[256];
	char* p = *dp; tok[0] = 0;
	if(!p){ return tok; }
	for(;;){
		while(*p && (unsigned char)*p <= ' '){
			if(*p=='\n' && !allowNL){ *dp=p; return tok; }
			p++;
		}
		if(!*p){ *dp=p; return tok; }
		if(p[0]=='/' && p[1]=='/'){ while(*p && *p!='\n') p++; continue; }
		if(p[0]=='/' && p[1]=='*'){ p+=2; while(*p && !(p[0]=='*'&&p[1]=='/')) p++; if(*p) p+=2; continue; }
		break;
	}
	int n=0;
	if(*p=='"'){
		p++;
		while(*p && *p!='"'){ if(n<255) tok[n++]=*p; p++; }
		if(*p=='"') p++;
	} else if(*p=='{' || *p=='}'){
		tok[n++]=*p++;
	} else {
		while(*p && (unsigned char)*p > ' ' && *p!='{' && *p!='}' && *p!='"'){ if(n<255) tok[n++]=*p; p++; }
	}
	tok[n]=0; *dp=p; return tok;
}
static as_set_t* AS_FindSet(const char* name){
	if(!name || !name[0]) return NULL;
	for(int i=0;i<s_asNumSets;i++)
		if(!AS_stricmp(s_asSets[i].name, name)) return &s_asSets[i];
	return NULL;
}
static int AS_RandInterval(const as_set_t* s){
	int span = s->tbwMax - s->tbwMin;
	int secs = s->tbwMin + (span>0 ? (rand()%(span+1)) : 0);
	return secs*1000;
}
static int AS_RandVolume(const as_set_t* s){   // 0-255; retail picks a random subwave volume in [volMin,volMax]
	int span = s->volMax - s->volMin;
	return s->volMin + (span>0 ? (rand()%(span+1)) : 0);
}
static void AS_ParseSets(void){
	s_asNumSets = 0;
	void* buf = NULL;
	int len = (int)FS_ReadFile("sound/sound.txt", &buf);
	if(len <= 0 || !buf){
		SP_Log("AS_ParseSets: Couldn't load ambient sound sets from sound/sound.txt\n");
		return;
	}
	char* p = (char*)buf;
	for(;;){
		const char* tok = AS_Tok(&p,true);
		if(!tok[0]) break;                               // EOF
		int type = -1;
		if(!AS_stricmp(tok,"generalSet"))     type = 0;
		else if(!AS_stricmp(tok,"localSet"))  type = 1;
		else if(!AS_stricmp(tok,"bmodelSet")) type = 2;
		if(type < 0) continue;                           // skip stray token
		char setName[64];
		AS_strcpy(setName, AS_Tok(&p,true), sizeof(setName));
		if(AS_Tok(&p,true)[0] != '{') continue;            // expect '{'
		if(AS_FindSet(setName) || s_asNumSets >= AS_MAX_SETS){
			int depth = 1;                               // dup/full: consume the block
			while(depth){ const char* t=AS_Tok(&p,true); if(!t[0])break; if(t[0]=='{')depth++; else if(t[0]=='}')depth--; }
			continue;
		}
		as_set_t* s = &s_asSets[s_asNumSets++];
		memset(s, 0, sizeof(*s));
		AS_strcpy(s->name, setName, sizeof(s->name));
		s->type=type; s->tbwMin=10; s->tbwMax=25; s->volMin=255; s->volMax=255; s->radius=250;
		for(;;){
			tok = AS_Tok(&p,true);
			if(!tok[0] || tok[0]=='}') break;
			if(!AS_stricmp(tok,"loopedWave")){
				char path[256]; snprintf(path,sizeof(path),"sound/%s.wav",AS_Tok(&p,true));
				s->looped = SPS_RegisterSound(path);
				if(s->looped < 1) SP_Log("AS_ParseSets: Unable to load ambient sound \"%s\"\n", path);
			} else if(!AS_stricmp(tok,"subWaves")){
				char prefix[128]; AS_strcpy(prefix, AS_Tok(&p,false), sizeof(prefix));
				const char* wn;
				while((wn=AS_Tok(&p,false))[0]){
					if(s->numSubWaves >= AS_MAX_SUBWAVES){ SP_Log("AS_ParseSets: Too many subwaves on set \"%s\"\n", s->name); break; }
					char path[256]; snprintf(path,sizeof(path),"sound/%s/%s.wav",prefix,wn);
					s->subWaves[s->numSubWaves++] = SPS_RegisterSound(path);
				}
			} else if(!AS_stricmp(tok,"volRange")){
				s->volMin = atoi(AS_Tok(&p,false)); s->volMax = atoi(AS_Tok(&p,false));
				if(s->volMin > s->volMax){ int t=s->volMin; s->volMin=s->volMax; s->volMax=t; }
			} else if(!AS_stricmp(tok,"timeBetweenWaves")){
				s->tbwMin = atoi(AS_Tok(&p,false)); s->tbwMax = atoi(AS_Tok(&p,false));
				if(s->tbwMin > s->tbwMax){ int t=s->tbwMin; s->tbwMin=s->tbwMax; s->tbwMax=t; }
			} else if(!AS_stricmp(tok,"radius")){
				s->radius = atoi(AS_Tok(&p,false));
			} else {
				SP_Log("AS_ParseSets: Unknown ambient set keyword \"%s\"\n", tok);
			}
		}
	}
	FS_FreeFile(buf);
	SP_Log("AS_ParseFile: Parsed %d ambient set(s)\n", s_asNumSets);
}
static void AS_UpdateSet(const char* name, const float* origin){
	as_set_t* s = AS_FindSet(name);
	if(!s) return;
	if(s->looped > 0)
		SPS_AddLoopingSound(MAX_GENTITIES-1, origin, s_asZero, s->looped);   // bed on ENTITYNUM_NONE
	if(s->numSubWaves > 0){
		int now = Sys_Milliseconds();
		if(s->nextWave == 0)        s->nextWave = now + AS_RandInterval(s);     // delay first blip
		else if(now >= s->nextWave){
			int h = s->subWaves[rand()%s->numSubWaves];
			if(h > 0) SPS_StartSoundVolume(NULL, 0, 0 /*CHAN_AUTO*/, h, AS_RandVolume(s));   // non-positional, volRange
			s->nextWave = now + AS_RandInterval(s);
		}
	}
}
static int AS_AddLocalSet(const char* name, const float* origin, int entID, int setTime){
	int now = Sys_Milliseconds();
	as_set_t* s = AS_FindSet(name);
	if(!s) return now;                                                          // retail: "retry next frame"
	if(s->looped > 0 && entID>=0 && entID<MAX_GENTITIES)
		SPS_AddLoopingSound(entID, origin, s_asZero, s->looped);
	if(s->numSubWaves > 0 && now >= setTime){
		int h = s->subWaves[rand()%s->numSubWaves];
		if(h > 0) SPS_StartSoundVolume(origin, entID, 0 /*CHAN_AUTO*/, h, AS_RandVolume(s));   // positional, volRange
		return now + AS_RandInterval(s);
	}
	return setTime;
}
static int AS_GetBModelSound(const char* name, int stage){
	as_set_t* s = AS_FindSet(name);
	if(s && stage>=0 && stage < s->numSubWaves && s->subWaves[stage] > 0) return s->subWaves[stage];
	return -1;                                                                  // sentinel: no sound (door early-out; never a stale 0 handle)
}

/*
===============================================================================

THE CLIENT GAME'S SIDE OF THE INTERFACE

===============================================================================
*/

// A command that the client game has registered.  Some are the game's.
static void ClientGameCommand( void )
{
	if ( lv.active && !CG_Call( CG_CONSOLE_COMMAND ) ) {
		ge->ClientCommand( 0 );
	}
}

// A command that nothing in the engine knows
extern "C" int SP_GameCommand( void )
{
	return lv.active && ( CG_Call( CG_CONSOLE_COMMAND ) || ge->ConsoleCommand() );
}

static void GetGlconfig( glconfig_t *config )
{
	memset( config, 0, sizeof( *config ) );
	strcpy( config->renderer_string, "OpenGL" );
	SPR_GetVidSize( &config->vidWidth, &config->vidHeight );
	config->windowAspect = (float) config->vidWidth / config->vidHeight;
	config->colorBits = 24;
	config->depthBits = 24;
	config->maxActiveTextures = 2;
}

#define PTR( n )	( (void *) args[n] )
#define STR( n )	( (const char *) args[n] )
#define INT( n )	( (int) args[n] )
#define FLT( n )	( *(float *) &args[n] )
#define VEC( n )	( (float *) args[n] )

static int CG_Syscall( int command, ... )
{
	intptr_t	args[12];
	va_list		ap;
	int			i;

	va_start( ap, command );
	for ( i = 0; i < 12; i++ ) {
		args[i] = va_arg( ap, intptr_t );
	}
	va_end( ap );

	switch ( command ) {
	case CG_PRINT:
		SP_ComPrintf()( "%s", STR( 0 ) );
		return 0;
	case CG_ERROR:
		SP_ComError( ERR_DROP, "%s", STR( 0 ) );
		return 0;
	case CG_MILLISECONDS:
		return Sys_Milliseconds();
	case CG_CVAR_REGISTER:
		Cvar_Register( (vmCvar_t *) PTR( 0 ), STR( 1 ), STR( 2 ), INT( 3 ) );
		return 0;
	case CG_CVAR_UPDATE:
		Cvar_Update( (vmCvar_t *) PTR( 0 ) );
		return 0;
	case CG_CVAR_SET:
		Cvar_Set( STR( 0 ), STR( 1 ) );
		return 0;
	case CG_ARGC:
		return Cmd_Argc();
	case CG_ARGV:
		CopyString( (char *) PTR( 1 ), Cmd_Argv( INT( 0 ) ), INT( 2 ) );
		return 0;
	case CG_ARGS:
		Cmd_ArgsBuffer( (char *) PTR( 0 ), INT( 1 ) );
		return 0;
	case CG_FS_FOPENFILE:
		return FS_FOpenFileByMode( STR( 0 ), (fileHandle_t *) PTR( 1 ), (fsMode_t) INT( 2 ) );
	case CG_FS_READ:
		return FS_Read( PTR( 0 ), INT( 1 ), INT( 2 ) );
	case CG_FS_WRITE:
		return FS_Write( PTR( 0 ), INT( 1 ), INT( 2 ) );
	case CG_FS_FCLOSEFILE:
		FS_FCloseFile( INT( 0 ) );
		return 0;
	case CG_SENDCONSOLECOMMAND:
		Cbuf_AddText( STR( 0 ) );
		return 0;
	case CG_ADDCOMMAND:
		Cmd_AddCommand( STR( 0 ), ClientGameCommand );
		return 0;
	case CG_SENDCLIENTCOMMAND:
		if ( lv.active ) {
			Cmd_TokenizeString( STR( 0 ) );
			ge->ClientCommand( 0 );
		}
		return 0;
	case CG_UPDATESCREEN:
		SP_PumpLoadScreen();
		return 0;

	case CG_CM_LOADMAP:
		return 0;		// it's the same one
	case CG_CM_NUMINLINEMODELS:
		return CM_NumInlineModels();
	case CG_CM_INLINEMODEL:
		return CM_InlineModel( INT( 0 ) );
	case CG_CM_TEMPBOXMODEL:
		return CM_TempBoxModel( VEC( 0 ), VEC( 1 ), 0 );
	case CG_CM_POINTCONTENTS:
		return CM_PointContents( VEC( 0 ), INT( 1 ) );
	case CG_CM_TRANSFORMEDPOINTCONTENTS:
		return CM_TransformedPointContents( VEC( 0 ), INT( 1 ), VEC( 2 ), VEC( 3 ) );
	case CG_CM_BOXTRACE:
		CM_BoxTrace( (trace_t *) PTR( 0 ), VEC( 1 ), VEC( 2 ), VEC( 3 ), VEC( 4 ), INT( 5 ), INT( 6 ), 0 );
		return 0;
	case CG_CM_TRANSFORMEDBOXTRACE:
		CM_TransformedBoxTrace( (trace_t *) PTR( 0 ), VEC( 1 ), VEC( 2 ), VEC( 3 ), VEC( 4 ), INT( 5 ), INT( 6 ),
			VEC( 7 ), VEC( 8 ), 0 );
		return 0;
	case CG_CM_MARKFRAGMENTS:
		return SPR_MarkFragments( INT( 0 ), PTR( 1 ), VEC( 2 ), INT( 3 ), VEC( 4 ), INT( 5 ), PTR( 6 ) );

	case CG_GETGLCONFIG:
		GetGlconfig( (glconfig_t *) PTR( 0 ) );
		return 0;
	case CG_GETGAMESTATE:
		memcpy( PTR( 0 ), &g_gameState, sizeof( g_gameState ) );
		return 0;
	case CG_GETCURRENTSNAPSHOTNUMBER:
		*(int *) PTR( 0 ) = lv.snapshotNum;
		*(int *) PTR( 1 ) = lv.snapshots[lv.snapshotNum & ( SNAPSHOTS - 1 )].serverTime;
		return 0;
	case CG_GETSNAPSHOT:
		if ( INT( 0 ) < 1 || INT( 0 ) > lv.snapshotNum || INT( 0 ) <= lv.snapshotNum - SNAPSHOTS ) {
			return qfalse;
		}
		memcpy( PTR( 1 ), &lv.snapshots[INT( 0 ) & ( SNAPSHOTS - 1 )], sizeof( snapshot_t ) );
		return qtrue;
	case CG_GETSERVERCOMMAND:
		if ( INT( 0 ) < 1 || INT( 0 ) > lv.serverCommandNum || INT( 0 ) <= lv.serverCommandNum - SERVER_COMMANDS ) {
			return qfalse;
		}
		Cmd_TokenizeString( lv.serverCommands[INT( 0 ) & ( SERVER_COMMANDS - 1 )] );
		return qtrue;
	case CG_GETCURRENTCMDNUMBER:
		return lv.cmdNum;
	case CG_GETUSERCMD:
		*(usercmd_t *) PTR( 1 ) = lv.cmd;
		return qtrue;
	case CG_SETUSERCMDVALUE:
		lv.weapon = INT( 0 );
		CL_SetUserCmdValue( INT( 0 ), FLT( 1 ) );
		return 0;
	case CG_MEMORY_REMAINING:
		return 0x4000000;

	case CG_R_LOADWORLDMAP:
		SPR_LoadWorld( STR( 0 ) );
		return 0;
	case CG_R_REGISTERMODEL:
		return SPR_RegisterModel( STR( 0 ) );
	case CG_R_REGISTERSKIN:
		return SPR_RegisterSkin( STR( 0 ) );
	case CG_R_REGISTERSHADER:
		return SPR_RegisterShader( STR( 0 ) );
	case CG_R_REGISTERSHADERNOMIP:
		return SPR_RegisterShaderNoMip( STR( 0 ) );
	case CG_R_CLEARSCENE:
		SPR_ClearScene();
		return 0;
	case CG_R_ADDREFENTITYTOSCENE:
		SPR_AddRefEntity( PTR( 0 ), sizeof( refEntity_t ) );
		return 0;
	case CG_R_ADDPOLYTOSCENE:
		SPR_AddPoly( INT( 0 ), INT( 1 ), PTR( 2 ) );
		return 0;
	case CG_R_ADDLIGHTTOSCENE:
		SPR_AddLight( VEC( 0 ), FLT( 1 ), FLT( 2 ), FLT( 3 ), FLT( 4 ) );
		return 0;
	case CG_R_GETLIGHTING:
		SPR_GetLighting( VEC( 0 ), VEC( 1 ), VEC( 2 ), VEC( 3 ) );
		return 0;
	case CG_R_RENDERSCENE:
		SPR_RenderScene( PTR( 0 ), sizeof( refdef_t ) );
		return 0;
	case CG_R_SETCOLOR:
		SPR_SetColor( VEC( 0 ) );
		return 0;
	case CG_R_DRAWSTRETCHPIC:
		SPR_DrawStretchPic( FLT( 0 ), FLT( 1 ), FLT( 2 ), FLT( 3 ), FLT( 4 ), FLT( 5 ), FLT( 6 ), FLT( 7 ), INT( 8 ) );
		return 0;
	case CG_R_DRAWROTATEPIC:		// our renderer can't rotate
		SPR_DrawStretchPic( FLT( 0 ), FLT( 1 ), FLT( 2 ), FLT( 3 ), FLT( 4 ), FLT( 5 ), FLT( 6 ), FLT( 7 ), INT( 9 ) );
		return 0;
	case CG_R_DRAWSCREENSHOT:		// of the saved game that's being loaded
		if ( g_loadShotValid ) {
			SPR_DrawStretchRaw( (int) FLT( 0 ), (int) FLT( 1 ), (int) FLT( 2 ), (int) FLT( 3 ), 256, 256, g_loadShot );
		}
		return 0;
	case CG_R_MODELBOUNDS:
		SPR_ModelBounds( INT( 0 ), VEC( 1 ), VEC( 2 ) );
		return 0;
	case CG_R_LERPTAG:
		return SPR_LerpTag( PTR( 0 ), INT( 1 ), INT( 2 ), INT( 3 ), FLT( 4 ), STR( 5 ) );

	case CG_S_REGISTERSOUND:
		return SPS_RegisterSound( STR( 0 ) );
	case CG_S_STARTSOUND:
		SPS_StartSound( VEC( 0 ), INT( 1 ), INT( 2 ), INT( 3 ) );
		if ( ( INT( 2 ) == CHAN_VOICE || INT( 2 ) == CHAN_VOICE_ATTEN ) && INT( 1 ) >= 0 && INT( 1 ) < MAX_GENTITIES ) {
			lv.voiceEnd[INT( 1 )] = lv.time + SPS_Duration( INT( 3 ) );
			g_soundOverride[INT( 1 )] = 1;
		}
		return 0;
	case CG_S_STARTLOCALSOUND:
		SPS_StartLocalSound( INT( 0 ), INT( 1 ) );
		return 0;
	case CG_S_CLEARLOOPINGSOUNDS:
		SPS_ClearLoopingSounds();
		return 0;
	case CG_S_ADDLOOPINGSOUND:
		SPS_AddLoopingSound( INT( 0 ), VEC( 1 ), VEC( 2 ), INT( 3 ) );
		return 0;
	case CG_S_UPDATEENTITYPOSITION:
		SPS_UpdateEntityPosition( INT( 0 ), VEC( 1 ) );
		return 0;
	case CG_S_RESPATIALIZE:
		SPS_Respatialize( INT( 0 ), VEC( 1 ), (float (*)[3]) PTR( 2 ), INT( 3 ) );
		return 0;
	case CG_S_STARTBACKGROUNDTRACK:
		SPS_StartBackgroundTrack( STR( 0 ), STR( 1 ) );
		return 0;
	case CG_S_GETSAMPLELENGTH:
		return SPS_Duration( INT( 0 ) );
	case CG_AS_PARSESETS:
		AS_ParseSets();
		return 0;
	case CG_S_UPDATEAMBIENTSET:
		AS_UpdateSet( STR( 0 ), VEC( 1 ) );
		return 0;
	case CG_S_ADDLOCALSET:
		return AS_AddLocalSet( STR( 0 ), VEC( 2 ), INT( 3 ), INT( 4 ) );
	case CG_AS_GETBMODELSOUND:
		return AS_GetBModelSound( STR( 0 ), INT( 1 ) );

	default:	// CG_AS_ADDENTRY, CG_R_SCISSOR and force feedback: nothing to do
		return 0;
	}
}

/*
===============================================================================

STARTING A LEVEL

===============================================================================
*/

extern "C" int SP_InGame( void )
{
	return lv.active;
}

extern "C" void SP_UnloadGame( void )
{
	StoreSave();
	if ( g_module ) {
		if ( lv.active ) {
			CG_Call( CG_SHUTDOWN );
			lv.active = qfalse;
			ge->Shutdown();
		}
		SP_CloseModule( g_module );
	}
	lv.active = qfalse;
	lv.numLinked = 0;
	g_module = NULL;
	g_vmMain = NULL;
	ge = NULL;
}

// The game counts on its variables being 0 for every map
static void LoadGame( void )
{
	static game_import_t	gi;
	getGameAPI_t			getGameAPI;
	dllEntry_t				dllEntry;

	SP_UnloadGame();
	g_module = SP_OpenModule( "efgame" );
	if ( !g_module ) {
		SP_ComError( ERR_DROP, "The campaign's game library, efgame.so, is missing" );
	}
	getGameAPI = (getGameAPI_t) SP_ModuleSymbol( g_module, "GetGameAPI" );
	dllEntry = (dllEntry_t) SP_ModuleSymbol( g_module, "dllEntry" );
	g_vmMain = (vmMain_t) SP_ModuleSymbol( g_module, "vmMain" );
	if ( !getGameAPI || !dllEntry || !g_vmMain ) {
		SP_ComError( ERR_DROP, "efgame.so isn't the campaign's game library" );
	}

	memset( &gi, 0, sizeof( gi ) );
	gi.Printf = SP_ComPrintf();
	gi.WriteCam = I_WriteCam;
	gi.Error = SP_ComError;
	gi.Milliseconds = Sys_Milliseconds;
	gi.cvar = Cvar_Get;
	gi.cvar_set = Cvar_Set;
	gi.Cvar_VariableIntegerValue = Cvar_VariableIntegerValue;
	gi.Cvar_VariableStringBuffer = Cvar_VariableStringBuffer;
	gi.argc = Cmd_Argc;
	gi.argv = Cmd_Argv;
	gi.FS_FOpenFile = FS_FOpenFileByMode;
	gi.FS_Read = FS_Read;
	gi.FS_Write = FS_Write;
	gi.FS_FCloseFile = FS_FCloseFile;
	gi.FS_ReadFile = I_FS_ReadFile;
	gi.FS_FreeFile = FS_FreeFile;
	gi.FS_GetFileList = FS_GetFileList;
	gi.AppendToSaveGame = I_AppendToSaveGame;
	gi.ReadFromSaveGame = I_ReadFromSaveGame;
	gi.ReadFromSaveGameOptional = I_ReadFromSaveGameOptional;
	gi.SendConsoleCommand = Cbuf_AddText;
	gi.DropClient = I_DropClient;
	gi.SendServerCommand = I_SendServerCommand;
	gi.SetConfigstring = I_SetConfigstring;
	gi.GetConfigstring = I_GetConfigstring;
	gi.GetUserinfo = I_GetUserinfo;
	gi.SetUserinfo = I_SetUserinfo;
	gi.GetServerinfo = I_GetServerinfo;
	gi.SetBrushModel = W_SetBrushModel;
	gi.trace = W_TimedTrace;
	gi.pointcontents = W_PointContents;
	gi.inPVS = W_InPVS;
	gi.inPVSIgnorePortals = W_InPVSIgnorePortals;
	gi.AdjustAreaPortalState = W_AdjustAreaPortalState;
	gi.AreasConnected = W_AreasConnected;
	gi.linkentity = W_LinkEntity;
	gi.unlinkentity = W_UnlinkEntity;
	gi.EntitiesInBox = W_EntitiesInBox;
	gi.EntityContact = W_EntityContact;
	gi.S_Override = g_soundOverride;
	gi.Malloc = I_Malloc;
	gi.Free = I_Free;

	ge = getGameAPI( &gi );
	if ( ge->apiversion != GAME_API_VERSION ) {
		SP_ComError( ERR_DROP, "efgame.so has version %d instead of %d", ge->apiversion, GAME_API_VERSION );
	}
	dllEntry( CG_Syscall );
	SP_GameIsLoaded();
}

static void BuildGameState( void )
{
	memset( &g_gameState, 0, sizeof( g_gameState ) );
	g_gameState.dataCount = 1;		// an empty string for all that aren't there
	for ( int i = 0; i < MAX_CONFIGSTRINGS; i++ ) {
		int length = strlen( g_configstrings[i] ) + 1;

		if ( length == 1 ) {
			continue;
		}
		if ( g_gameState.dataCount + length > MAX_GAMESTATE_CHARS ) {
			SP_ComError( ERR_DROP, "MAX_GAMESTATE_CHARS exceeded" );
		}
		g_gameState.stringOffsets[i] = g_gameState.dataCount;
		memcpy( g_gameState.stringData + g_gameState.dataCount, g_configstrings[i], length );
		g_gameState.dataCount += length;
	}
}

static void BuildSnapshot( void )
{
	snapshot_t	*snap = &lv.snapshots[( lv.snapshotNum + 1 ) & ( SNAPSHOTS - 1 )];
	gentity_t	*player = EntityNum( 0 );

	snap->snapFlags = 0;
	snap->ping = 0;
	memset( snap->areamask, 0, sizeof( snap->areamask ) );
	snap->serverTime = lv.time;
	snap->serverCommandSequence = lv.serverCommandNum;
	snap->cmdNum = lv.cmdNum;		// it has been carried out, so there's nothing to predict
	if ( player->client ) {
		memcpy( &snap->ps, player->client, sizeof( snap->ps ) );
	}

	snap->numEntities = 0;
	for ( int i = 0; i < ge->num_entities && snap->numEntities < MAX_ENTITIES_IN_SNAPSHOT; i++ ) {
		gentity_t *ent = EntityNum( i );

		if ( ent->inuse && !( ent->svFlags & SVF_NOCLIENT ) ) {
			snap->entities[snap->numEntities++] = ent->s;
		}
	}

	lv.snapshotNum++;
	if ( lv.snapshotNum == 1 ) {
		lv.firstTime = lv.time;
	}
}

static void RunGame( void )
{
	UpdateVoices();
	ge->RunFrame( lv.time );
	BuildSnapshot();
}

/*
eNO is a new game.  eAUTO starts the map afresh too, but with what the player
carries: with a saved game it's an entry save, without one it's another map.
eFULL needs a saved game, for everything in the map.
*/
static void StartLevel( const char *map, const char *spawn, SavedGameJustLoaded_e loaded, qboolean hub, int time )
{
	const qboolean	saved = (qboolean)( g_saveFile != 0 );
	int				checksum, now, i;

	SP_FlushEngine( map );

	memset( &lv, 0, sizeof( lv ) );
	memset( lv.area, -1, sizeof( lv.area ) );
	memset( g_soundOverride, 0, sizeof( g_soundOverride ) );
	CopyString( lv.map, map, sizeof( lv.map ) );
	lv.time = time;
	if ( loaded != eFULL ) {
		memset( g_configstrings, 0, sizeof( g_configstrings ) );
	}
	snprintf( g_configstrings[CS_SERVERINFO], CS_SIZE, "\\mapname\\%s\\sv_maxclients\\1", map );

	char bsp[MAX_QPATH + 10];
	snprintf( bsp, sizeof( bsp ), "maps/%s.bsp", map );
	CM_LoadMap( bsp, qfalse, &checksum );

	LoadGame();
	now = Sys_Milliseconds();
	ge->Init( map, spawn, checksum, CM_EntityString(), lv.time, now, now, loaded, hub );

	const char *denied = ge->ClientConnect( 0, (qboolean)( loaded == eNO ), loaded );
	if ( denied ) {
		SP_ComError( ERR_DROP, "%s", denied );
	}
	if ( saved ) {
		ge->ReadLevel( (qboolean)( loaded == eAUTO ), hub );
		CloseSave();
	}
	lv.cmd.serverTime = lv.time;
	ge->ClientBegin( 0, &lv.cmd, loaded );

	RunGame();
	BuildGameState();
	CG_Call( CG_INIT );
	lv.active = qtrue;
	SP_EndLoad();

	SP_Log( "%s: %d entities, %d linked, player at %.0f %.0f %.0f\n", map, ge->num_entities, lv.numLinked,
		EntityNum( 0 )->currentOrigin[0], EntityNum( 0 )->currentOrigin[1], EntityNum( 0 )->currentOrigin[2] );

	// where to go back to after dying; not for the holodeck and the brig
	if ( !saved && map[0] != '_' ) {
		WriteSave( "auto", qtrue );
	}
}

extern "C" void SP_NewGame( const char *map )
{
	for ( int i = 0; i < NUM_CARRIED; i++ ) {
		char cvar[32];

		CarriedCvar( i, cvar );
		Cvar_Set( cvar, "" );
	}
	CloseSave();
	g_loadShotValid = qfalse;
	StartLevel( map, "", eNO, qfalse, 1000 );
}

extern "C" void SP_Transition( const char *map, const char *spawn, int hub )
{
	// The game has put what the player carries into cvars.  It asks on every
	// frame, so several of these can be waiting for us.
	if ( lv.time - lv.firstTime < 2 * FRAME_MSEC && !strcmp( map, lv.map ) ) {
		return;
	}
	CloseSave();
	g_loadShotValid = qfalse;
	StartLevel( map, spawn, eAUTO, (qboolean) hub, 1000 );
}

extern "C" void SP_LoadSave( const char *name )
{
	char	path[128], map[1024], cvar[256], value[256];
	int		i, count, num, entry, time, timer;

	CloseSave();
	StoreSave();
	snprintf( path, sizeof( path ), "saves/%s.sav", name );
	FS_FOpenFileRead( path, &g_saveFile, qtrue );
	if ( !g_saveFile ) {
		SP_ComPrintf()( "There is no saved game %s\n", name );
		return;
	}

	ReadChunk( SAVE_CHUNK( 'C', 'O', 'M', 'M' ), NULL, 0, 0, NULL, qfalse );
	ReadChunk( SAVE_CHUNK( 'S', 'H', 'O', 'T' ), g_loadShot, sizeof( g_loadShot ), 0, NULL, qfalse );
	g_loadShotValid = qtrue;
	ReadChunk( SAVE_CHUNK( 'M', 'P', 'C', 'M' ), map, sizeof( map ), 0, NULL, qfalse );
	map[MAX_QPATH - 12] = 0;

	ReadChunk( SAVE_CHUNK( 'C', 'V', 'C', 'N' ), &count, sizeof( count ), 0, NULL, qfalse );
	for ( i = 0; i < count; i++ ) {
		ReadString( SAVE_CHUNK( 'C', 'V', 'A', 'R' ), cvar, sizeof( cvar ) );
		ReadString( SAVE_CHUNK( 'V', 'A', 'L', 'U' ), value, sizeof( value ) );
		// the engine's own aren't part of the game
		if ( strncmp( cvar, "cl_", 3 ) && ( Cvar_Flags( cvar ) == ENGINE_CVAR_NONEXISTENT
			|| ( Cvar_Flags( cvar ) & CVAR_USERINFO ) ) ) {
			Cvar_Set( cvar, value );
		}
	}

	ReadChunk( SAVE_CHUNK( 'G', 'A', 'M', 'E' ), &entry, sizeof( entry ), 0, NULL, qfalse );
	if ( entry ) {
		for ( i = 0; i < NUM_CARRIED; i++ ) {
			static char carried[CS_SIZE];

			CarriedCvar( i, cvar );
			ReadString( CarriedChunk( i ), carried, sizeof( carried ) );
			Cvar_Set( cvar, carried );
		}
	}
	ReadChunk( SAVE_CHUNK( 'T', 'I', 'M', 'E' ), &time, sizeof( time ), 0, NULL, qfalse );
	ReadChunk( SAVE_CHUNK( 'T', 'I', 'M', 'R' ), &timer, sizeof( timer ), 0, NULL, qfalse );

	memset( g_configstrings, 0, sizeof( g_configstrings ) );
	ReadChunk( SAVE_CHUNK( 'C', 'S', 'C', 'N' ), &count, sizeof( count ), 0, NULL, qfalse );
	for ( i = 0; i < count; i++ ) {
		ReadChunk( SAVE_CHUNK( 'C', 'S', 'I', 'N' ), &num, sizeof( num ), 0, NULL, qfalse );
		if ( num < 0 || num >= MAX_CONFIGSTRINGS ) {
			SaveError( "it's damaged", SAVE_CHUNK( 'C', 'S', 'I', 'N' ) );
		}
		ReadString( SAVE_CHUNK( 'C', 'S', 'D', 'A' ), g_configstrings[num], CS_SIZE );
	}

	// the rest is for the game to read
	StartLevel( map, "", entry ? eAUTO : eFULL, qfalse, entry ? 1000 : time );
}

/*
===============================================================================

RUNNING

===============================================================================
*/

// The game's own loading screen, while it starts
extern "C" void SP_DrawLoadFrame( void )
{
	if ( g_vmMain ) {
		CG_Call( CG_DRAW_ACTIVE_FRAME, lv.time, 0 );
	}
}

extern "C" void SP_DrawFrame( int stereo )
{
	int elapsed = SP_FrameTime();
	int time;

	if ( !lv.active ) {
		return;
	}

	if ( SP_MenuPaused() ) {
		if ( !lv.paused ) {
			lv.paused = qtrue;
			SPS_Pause();
		}
	} else {
		if ( lv.paused ) {
			lv.paused = qfalse;
			SPS_Resume();
		}

		lv.residual += elapsed;
		if ( lv.residual > MAX_CATCHUP * FRAME_MSEC ) {
			lv.residual = MAX_CATCHUP * FRAME_MSEC;
		}
		if ( lv.residual >= FRAME_MSEC ) {
			int				angles[3], buttons;
			signed char		forward, right, up;

			SP_GetUserCmd( angles, &forward, &right, &up, &buttons );
			lv.cmd.angles[0] = angles[0];
			lv.cmd.angles[1] = angles[1];
			lv.cmd.angles[2] = angles[2];
			lv.cmd.forwardmove = forward;
			lv.cmd.rightmove = right;
			lv.cmd.upmove = up;
			lv.cmd.buttons = buttons;
			lv.cmd.weapon = lv.weapon;
		}
		while ( lv.residual >= FRAME_MSEC ) {
			lv.residual -= FRAME_MSEC;
			lv.time += FRAME_MSEC;
			lv.cmdNum++;
			lv.cmd.serverTime = lv.time;
			{
				double clock = SP_Clock();

				ge->ClientThink( 0, &lv.cmd );
				RunGame();
				SP_AddTime( SPT_GAME, clock, 1 );
			}
		}

		if ( lv.autosavePending && SP_AllowedToSave() ) {
			SP_SaveGame( "auto" );
		}
	}

	// Stay behind the latest snapshot, to have two to interpolate between
	time = lv.time - FRAME_MSEC + lv.residual;
	if ( time < lv.firstTime ) {
		time = lv.firstTime;
	}
	double clock = SP_Clock();
	CG_Call( CG_DRAW_ACTIVE_FRAME, time, stereo );
	SP_AddTime( SPT_CGAME, clock, 1 );
	if ( lv.paused ) {
		SPS_ClearLoopingSounds();
	}
	TakePicture();
}
