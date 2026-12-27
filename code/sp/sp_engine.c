/*
===========================================================================
The single player campaign: the part that needs the engine's headers.
See sp_local.h.
===========================================================================
*/

#include <sys/time.h>
#include "../client/client.h"
#include "../sys/sys_loadlib.h"
#include "sp_local.h"
#include "sp_public.h"

static qboolean	sp_loading;
static qboolean	sp_loadPumping;
static char		sp_loadMap[MAX_QPATH];

/*
===============================================================================

MESSAGES AND LIBRARIES

===============================================================================
*/

spPrint_t SP_ComPrintf( void ) {
	return Com_Printf;
}

void SP_Log( const char *fmt, ... ) {
	char	text[MAXPRINTMSG];
	va_list	ap;

	if ( !com_developer || !com_developer->integer ) {
		return;
	}
	va_start( ap, fmt );
	Q_vsnprintf( text, sizeof( text ), fmt, ap );
	va_end( ap );
	Com_Printf( "%s", text );
}

void SP_ComError( int level, const char *fmt, ... ) {
	char	text[MAXPRINTMSG];
	va_list	ap;

	va_start( ap, fmt );
	Q_vsnprintf( text, sizeof( text ), fmt, ap );
	va_end( ap );
	Com_Error( level, "%s", text );
}

void *SP_OpenModule( const char *name ) {
	void	*search = NULL, *module;
	char	path[MAX_OSPATH];

	while ( FS_FindVM( &search, path, sizeof( path ), name, qtrue ) == VMI_NATIVE ) {
		module = Sys_LoadLibrary( path );
		if ( module ) {
			Com_DPrintf( "Loaded %s\n", path );
			return module;
		}
		Com_Printf( S_COLOR_YELLOW "Can't load %s: %s\n", path, Sys_LibraryError() );
	}
	return NULL;
}

void *SP_ModuleSymbol( void *module, const char *name ) {
	return Sys_LoadFunction( module, name );
}

void SP_CloseModule( void *module ) {
	Sys_UnloadLibrary( module );
}

/*
===============================================================================

RENDERER

===============================================================================
*/

void SPR_ClearScene( void ) {
	re.ClearScene();
}

/*
Both kinds of refEntity_t begin alike, up to and including shaderTime.  From
there the campaign has the light's direction, a radius and a rotation, where
Holomatch has a union with details for its extra entity types.
*/
void SPR_AddRefEntity( const void *ent, int size ) {
	static const refEntityType_t types[] = {
		RT_MODEL, RT_MODEL /* poly */, RT_SPRITE, RT_BEAM,
		RT_RAIL_CORE, RT_RAIL_RINGS, RT_LIGHTNING, RT_PORTALSURFACE
	};
	const int	common = (int)offsetof( refEntity_t, data );
	refEntity_t	e;
	int			type = *(const int *)ent;

	if ( size < common + 5 * (int)sizeof( float ) || type < 0 || type >= ARRAY_LEN( types ) ) {
		return;
	}
	Com_Memset( &e, 0, sizeof( e ) );
	Com_Memcpy( &e, ent, common );
	e.reType = types[type];
	if ( e.reType == RT_SPRITE ) {
		const float *extra = (const float *)( (const byte *)ent + common );

		e.data.sprite.radius = extra[3];
		e.data.sprite.rotation = extra[4];
	}
	re.AddRefEntityToScene( &e );
}

void SPR_AddPoly( int hShader, int numVerts, const void *verts ) {
	re.AddPolyToScene( hShader, numVerts, verts, 1 );
}

void SPR_AddLight( const float *org, float intensity, float r, float g, float b ) {
	re.AddLightToScene( org, intensity, r, g, b );
}

void SPR_RenderScene( const void *refdef, int size ) {
	refdef_t rd;

	Com_Memset( &rd, 0, sizeof( rd ) );
	Com_Memcpy( &rd, refdef, MIN( size, (int)sizeof( rd ) ) );
	re.RenderScene( &rd );
}

void SPR_SetColor( const float *rgba ) {
	re.SetColor( rgba );
}

/* A negative size mirrors the picture */
void SPR_DrawStretchPic( float x, float y, float w, float h, float s1, float t1, float s2, float t2, int hShader ) {
	float t;

	if ( w < 0 ) {
		x += w; w = -w;
		t = s1; s1 = s2; s2 = t;
	}
	if ( h < 0 ) {
		y += h; h = -h;
		t = t1; t1 = t2; t2 = t;
	}
	re.DrawStretchPic( x, y, w, h, s1, t1, s2, t2, hShader );
}

void SPR_DrawStretchRaw( int x, int y, int w, int h, int cols, int rows, const unsigned char *data ) {
	re.DrawStretchRaw( x, y, w, h, cols, rows, data, 0, qtrue );
}

int SPR_RegisterModel( const char *name ) {
	return re.RegisterModel( name );
}

int SPR_RegisterSkin( const char *name ) {
	return re.RegisterSkin( name );
}

int SPR_RegisterShader( const char *name ) {
	return re.RegisterShader( name );
}

int SPR_RegisterShaderNoMip( const char *name ) {
	return re.RegisterShaderNoMip( name );
}

void SPR_LoadWorld( const char *name ) {
	re.LoadWorld( name );
}

void SPR_ModelBounds( int model, float *mins, float *maxs ) {
	re.ModelBounds( model, mins, maxs );
}

int SPR_LerpTag( void *tag, int model, int startFrame, int endFrame, float frac, const char *tagName ) {
	return re.LerpTag( tag, model, startFrame, endFrame, frac, tagName );
}

void SPR_GetLighting( const float *origin, float *ambient, float *directed, float *lightDir ) {
	vec3_t point;

	VectorCopy( origin, point );
	re.LightForPoint( point, ambient, directed, lightDir );
}

int SPR_MarkFragments( int numPoints, const void *points, const float *projection, int maxPoints,
		float *pointBuffer, int maxFragments, void *fragmentBuffer ) {
	return re.MarkFragments( numPoints, points, projection, maxPoints, pointBuffer, maxFragments, fragmentBuffer );
}

void SPR_GetVidSize( int *w, int *h ) {
	*w = cls.glconfig.vidWidth;
	*h = cls.glconfig.vidHeight;
}

void SPR_ReadPicture( unsigned char *rgba ) {
	re.ReadThumbnail( rgba, 256 );
}

/*
===============================================================================

SOUND

===============================================================================
*/

static char	sp_music[2][MAX_QPATH];

int SPS_RegisterSound( const char *name ) {
	return S_RegisterSound( name, qfalse );
}

void SPS_StartSound( const float *origin, int entnum, int entchannel, int sfx ) {
	S_StartSound( (vec_t *)origin, entnum, entchannel, sfx );
}

void SPS_StartSoundVolume( const float *origin, int entnum, int entchannel, int sfx, int volume ) {
	S_StartSoundVolume( (vec_t *)origin, entnum, entchannel, sfx, volume );
}

void SPS_StartLocalSound( int sfx, int channel ) {
	S_StartLocalSound( sfx, channel );
}

void SPS_ClearLoopingSounds( void ) {
	S_ClearLoopingSounds( qtrue );
}

void SPS_AddLoopingSound( int entnum, const float *origin, const float *velocity, int sfx ) {
	S_AddLoopingSound( entnum, origin, velocity, sfx );
}

void SPS_UpdateEntityPosition( int entnum, const float *origin ) {
	S_UpdateEntityPosition( entnum, origin );
}

void SPS_Respatialize( int entnum, const float *origin, float (*axis)[3], int inwater ) {
	S_Respatialize( entnum, origin, axis, inwater );
}

void SPS_StartBackgroundTrack( const char *intro, const char *loop ) {
	Q_strncpyz( sp_music[0], intro ? intro : "", sizeof( sp_music[0] ) );
	Q_strncpyz( sp_music[1], loop && loop[0] ? loop : sp_music[0], sizeof( sp_music[1] ) );
	S_StartBackgroundTrack( intro, loop );
}

void SPS_Pause( void ) {
	S_StopAllSounds();
}

void SPS_Resume( void ) {
	if ( sp_music[1][0] ) {
		S_StartBackgroundTrack( sp_music[1], sp_music[1] );
	}
}

int SPS_Duration( int sfx ) {
	int duration = S_SoundDuration( sfx );

	return duration > 0 ? duration : 2500;
}

/*
===============================================================================

CLIENT

===============================================================================
*/

/*
The game looks at the controls 20 times a second.  On a faster frame rate a
quick tap would fall in between, so keep what was pressed until it's asked for.
*/
static int			sp_buttons;
static signed char	sp_upmove;

static void SP_RememberControls( void ) {
	const usercmd_t *cmd = &cl.cmds[cl.cmdNumber & CMD_MASK];

	sp_buttons |= cmd->buttons;
	if ( cmd->upmove ) {
		sp_upmove = cmd->upmove;
	}
}

void SP_GetUserCmd( int *angles, signed char *forward, signed char *right, signed char *up, int *buttons ) {
	const usercmd_t *cmd = &cl.cmds[cl.cmdNumber & CMD_MASK];

	angles[0] = cmd->angles[0];
	angles[1] = cmd->angles[1];
	angles[2] = cmd->angles[2];
	*forward = cmd->forwardmove;
	*right = cmd->rightmove;
	*up = sp_upmove;
	*buttons = ( sp_buttons & 0xff ) | ( ( sp_buttons & BUTTON_ANY ) ? 256 : 0 );
	sp_buttons = 0;
	sp_upmove = 0;
}

int SP_ClientState( void ) {
	return clc.state;
}

int SP_MenuPaused( void ) {
	return ( Key_GetCatcher() & ( KEYCATCH_UI | KEYCATCH_CONSOLE ) ) || cl_paused->integer;
}

int SP_FrameTime( void ) {
	static int lastFrame = -1;

	if ( cls.framecount == lastFrame ) {
		return 0;
	}
	lastFrame = cls.framecount;
	return cls.frametime;
}

/*
===============================================================================

LOADING

===============================================================================
*/

/*
sp_speeds 1 writes a line each second: how long the frames took, and how much
of that went into the game and the client game.  The rest is mostly drawing.
*/
void Sys_ProfileStart( void );		/* code/irix/profile.c */

static cvar_t	*sp_speeds;
static double	sp_times[SPT_NUMTIMES];
static int		sp_counts[SPT_NUMTIMES];

static double SP_Now( void ) {
	struct timeval tv;

	gettimeofday( &tv, NULL );
	return tv.tv_sec * 1000.0 + tv.tv_usec / 1000.0;
}

double SP_Clock( void ) {
	return sp_speeds->integer ? SP_Now() : 0;
}

void SP_AddTime( int which, double since, int count ) {
	if ( sp_speeds->integer && since ) {
		sp_times[which] += SP_Now() - since;
		sp_counts[which] += count;
	}
}

static void SP_ShowSpeeds( void ) {
	static double	start, last, worst;
	static int		frames;
	double			now = SP_Clock();

	if ( !now ) {
		start = 0;
		return;
	}
	if ( start ) {
		frames++;
		if ( now - last > worst ) {
			worst = now - last;
		}
	}
	last = now;
	if ( !start || now - start >= 1000 ) {
		if ( frames ) {
			Com_Printf( "[skipnotify]%4.1f fps, frame %5.1f ms (worst %3.0f): game %5.1f in %i steps of %4.1f, cgame %5.1f, %i traces %5.1f\n",
				frames * 1000 / ( now - start ), ( now - start ) / frames, worst,
				sp_times[SPT_GAME] / frames, sp_counts[SPT_GAME],
				sp_counts[SPT_GAME] ? sp_times[SPT_GAME] / sp_counts[SPT_GAME] : 0,
				sp_times[SPT_CGAME] / frames, sp_counts[SPT_TRACES] / frames, sp_times[SPT_TRACES] / frames );
		}
		start = now;
		worst = 0;
		frames = 0;
		Com_Memset( sp_times, 0, sizeof( sp_times ) );
		Com_Memset( sp_counts, 0, sizeof( sp_counts ) );
	}
}

/* What the engine calls instead of a Holomatch cgame */
static intptr_t QDECL SP_CgameMain( int command, int arg0, int arg1, int arg2, int arg3, int arg4, int arg5,
		int arg6, int arg7, int arg8, int arg9, int arg10, int arg11 ) {
	switch ( command ) {
	case CG_SHUTDOWN:
		SP_CloseFilm();
		SP_UnloadGame();
		sp_loading = qfalse;
		sp_music[0][0] = sp_music[1][0] = 0;
		return 0;
	case CG_CONSOLE_COMMAND:
		return SP_GameCommand();
	case CG_DRAW_ACTIVE_FRAME:
		SP_RememberControls();
		SP_ShowSpeeds();
		SP_DrawFrame( arg1 );
		return 0;
	default:	/* CG_CROSSHAIR_PLAYER and CG_LAST_ATTACKER: nobody to chat with */
		return -1;
	}
}

/*
Unloads the last map and everything on the hunk with it, then starts the
renderer, the sound and the menus again: the way to a new map in Holomatch.
*/
void SP_FlushEngine( const char *map ) {
	SP_CloseFilm();
	S_StopAllSounds();
	CL_ClearState();
	CL_FlushMemory();

	Q_strncpyz( sp_loadMap, map, sizeof( sp_loadMap ) );
	Com_sprintf( cl.mapname, sizeof( cl.mapname ), "maps/%s.bsp", map );
	clc.state = CA_LOADING;
	Key_SetCatcher( 0 );
	Con_Close();
	Cvar_Set( "cl_paused", "0" );
	sp_buttons = sp_upmove = 0;
	sp_loading = qtrue;
	SCR_UpdateScreen();
}

/* From here on the engine unloads it, also when there's an error */
void SP_GameIsLoaded( void ) {
	cgvm = VM_CreateBuiltin( "cgame", SP_CgameMain );
	cls.cgameStarted = qtrue;
}

void SP_EndLoad( void ) {
	sp_loading = qfalse;
	clc.state = CA_ACTIVE;
	re.EndRegistration();
	if ( !Sys_LowPhysicalMemory() ) {
		Com_TouchMemory();
	}
	Con_ClearNotify();
}

/* The game draws its own loading screen, as soon as it's able to */
void SP_PumpLoadScreen( void ) {
	if ( sp_loading && !sp_loadPumping ) {
		sp_loadPumping = qtrue;
		SCR_UpdateScreen();
		sp_loadPumping = qfalse;
	}
}

qboolean SP_DrawScreen( void ) {
	const int	w = cls.glconfig.vidWidth, h = cls.glconfig.vidHeight;
	qhandle_t	picture;

	if ( SP_DrawFilm() ) {
		return qtrue;
	}
	if ( !sp_loading ) {
		sp_loadPumping = qfalse;	// an error may have interrupted it
		return qfalse;
	}
	if ( sp_loadPumping ) {
		SP_DrawLoadFrame();
		return qtrue;
	}

	picture = re.RegisterShaderNoMip( va( "levelshots/%s.tga", sp_loadMap ) );
	if ( picture ) {
		re.SetColor( NULL );
		re.DrawStretchPic( 0, 0, w, h, 0, 0, 1, 1, picture );
		picture = re.RegisterShaderNoMip( "levelShotDetail" );
		if ( picture ) {
			re.DrawStretchPic( 0, 0, w, h, 0, 0, 2.5f, 2.0f, picture );
		}
	} else {
		re.SetColor( g_color_table[0] );
		re.DrawStretchPic( 0, 0, w, h, 0, 0, 0, 0, cls.whiteShader );
		re.SetColor( NULL );
	}
	return qtrue;
}

/*
===============================================================================

MENUS

===============================================================================
*/

/* What the engine calls instead of the Holomatch menus */
static intptr_t QDECL SP_UIMain( int command, int arg0, int arg1, int arg2, int arg3, int arg4, int arg5,
		int arg6, int arg7, int arg8, int arg9, int arg10, int arg11 ) {
	switch ( command ) {
	case UI_SHUTDOWN:
		SPUI_Shutdown();
		break;
	case UI_KEY_EVENT:
		if ( arg1 ) {
			SPUI_KeyEvent( arg0 );
		}
		break;
	case UI_MOUSE_EVENT:
		SPUI_MouseEvent( arg0, arg1 );
		break;
	case UI_REFRESH:
		SPUI_Refresh( arg0 );
		break;
	case UI_IS_FULLSCREEN:
		return SPUI_IsFullscreen();
	case UI_SET_ACTIVE_MENU:
		if ( arg0 == UIMENU_MAIN ) {
			SPUI_SetActiveMenu( "main" );
		} else if ( arg0 == UIMENU_INGAME ) {
			SPUI_SetActiveMenu( "ingame" );
		} else if ( arg0 == UIMENU_NONE ) {
			SPUI_SetActiveMenu( NULL );
		}
		break;
	case UI_CONSOLE_COMMAND:
		return SPUI_ConsoleCommand();
	case UI_DRAW_CONNECT_SCREEN:
		SPUI_DrawConnect();
		break;
	default:
		break;
	}
	return 0;
}

vm_t *SP_InitUI( void ) {
	if ( !SPUI_Load() ) {
		return NULL;
	}
	return VM_CreateBuiltin( "ui", SP_UIMain );
}

/*
===============================================================================

COMMANDS

===============================================================================
*/

static qboolean SP_MapExists( const char *map ) {
	const char *path = va( "maps/%s.bsp", map );

	if ( strlen( map ) < sizeof( sp_loadMap ) - 10 && FS_ReadFile( path, NULL ) > 0 ) {
		return qtrue;
	}
	Com_Printf( "Can't find map %s\n", path );
	return qfalse;
}

static void SP_Map_f( void ) {
	char map[MAX_QPATH];

	if ( Cmd_Argc() < 2 ) {
		Com_Printf( "Usage: %s <map>\n", Cmd_Argv( 0 ) );
		return;
	}
	// loading a map uses Cmd_Argv for other things
	Q_strncpyz( map, Cmd_Argv( 1 ), sizeof( map ) );
	if ( SP_MapExists( map ) ) {
		SP_NewGame( map );
	}
}

/* "maptransition" goes on to the next map, "loadtransition" to another deck */
static void SP_Transition_f( void ) {
	char		map[MAX_QPATH], spawn[MAX_QPATH];
	qboolean	hub = !Q_stricmp( Cmd_Argv( 0 ), "loadtransition" );

	Q_strncpyz( map, Cmd_Argv( 1 ), sizeof( map ) );
	Q_strncpyz( spawn, Cmd_Argv( 2 ), sizeof( spawn ) );
	// it's sent again on every frame until the map changes
	if ( SP_InGame() && SP_MapExists( map ) ) {
		SP_Transition( map, spawn, hub );
	}
}

static qboolean SP_SaveName( char *name, int size ) {
	int len;

	Q_strncpyz( name, Cmd_Argc() > 1 ? Cmd_Argv( 1 ) : "quik", size );
	len = strlen( name );
	if ( len && name[len - 1] == '*' ) {
		name[len - 1] = 0;		// "auto*" and "quik*"
	}
	if ( !name[0] || strstr( name, ".." ) || strchr( name, '\\' ) || strchr( name, ':' ) || name[0] == '/' ) {
		Com_Printf( "Not a good name for a saved game\n" );
		return qfalse;
	}
	return qtrue;
}

static void SP_Save_f( void ) {
	char name[MAX_QPATH - 12];

	if ( SP_SaveName( name, sizeof( name ) ) ) {
		SP_SaveGame( name );
	}
}

static void SP_Load_f( void ) {
	char name[MAX_QPATH - 12];

	if ( !Q_stricmp( Cmd_Argv( 1 ), "*respawn" ) ) {
		SP_LoadSave( "auto" );
	} else if ( SP_SaveName( name, sizeof( name ) ) ) {
		SP_LoadSave( name );
	}
}

static void SP_Wipe_f( void ) {
	char name[MAX_QPATH - 12];

	if ( Cmd_Argc() < 2 ) {
		Com_Printf( "Usage: wipe <saved game>\n" );
	} else if ( SP_SaveName( name, sizeof( name ) ) ) {
		if ( !Q_stricmp( name, "auto" ) || !Q_stricmp( name, "exitholodeck" ) ) {
			Com_Printf( "Can't wipe %s\n", name );
		} else {
			FS_Remove_HomeData( va( "saves/%s.sav", name ) );
		}
	}
}

void SP_Init( void ) {
	Cmd_RemoveCommand( "cinematic" );
	Cmd_AddCommand( "cinematic", SP_PlayFilm_f );
	Cmd_AddCommand( "inGameCinematic", SP_PlayFilm_f );
	Cmd_RemoveCommand( "map" );
	Cmd_AddCommand( "map", SP_Map_f );
	Cmd_RemoveCommand( "devmap" );
	Cmd_AddCommand( "devmap", SP_Map_f );
	Cmd_AddCommand( "maptransition", SP_Transition_f );
	Cmd_AddCommand( "loadtransition", SP_Transition_f );
	Cmd_AddCommand( "save", SP_Save_f );
	Cmd_AddCommand( "load", SP_Load_f );
	Cmd_AddCommand( "wipe", SP_Wipe_f );
	Cmd_AddCommand( "profile", Sys_ProfileStart );
	sp_speeds = Cvar_Get( "sp_speeds", "0", 0 );
}
