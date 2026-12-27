/*
===========================================================================
The single player campaign.

Raven's campaign game is C++ and has interfaces of its own: the game and the
client game share one library (efgame.so) that wants a table of engine
functions, and the menus are another one (efui.so).  Neither knows about the
virtual machines, the network or the server that Holomatch goes through.

  sp_bridge.cpp     hosts the game: collision world, snapshots, saved games
  sp_ui_bridge.cpp  hosts the menus
  sp_engine.c       everything that needs the engine's own headers

The game's headers and the engine's declare the same names differently, so
only plain types go between them, and this file is all they have in common.

Based on the bridge of VoyagerSP-Android.
===========================================================================
*/
#ifndef SP_LOCAL_H
#define SP_LOCAL_H

#ifdef __cplusplus
extern "C" {
#endif

/* The menus' and the game's descriptions of a saved game */
#define SP_COMMENT_SIZE	128

/*
 * sp_engine.c, for the game's side
 */
typedef void (*spPrint_t)( const char *fmt, ... );

spPrint_t	SP_ComPrintf( void );
void		SP_Log( const char *fmt, ... );			/* with developer 1 */
void		SP_ComError( int level, const char *fmt, ... );
void		*SP_OpenModule( const char *name );
void		*SP_ModuleSymbol( void *module, const char *name );
void		SP_CloseModule( void *module );

void		SP_FlushEngine( const char *map );		/* a clean engine for the next map */
void		SP_GameIsLoaded( void );				/* its shutdown is now up to the engine */
void		SP_EndLoad( void );						/* the map is running */
void		SP_PumpLoadScreen( void );
int			SP_MenuPaused( void );
int			SP_FrameTime( void );					/* 0 for a second eye */

void		SPR_ClearScene( void );
void		SPR_AddRefEntity( const void *ent, int size );
void		SPR_AddPoly( int hShader, int numVerts, const void *verts );
void		SPR_AddLight( const float *org, float intensity, float r, float g, float b );
void		SPR_RenderScene( const void *refdef, int size );
void		SPR_SetColor( const float *rgba );
void		SPR_DrawStretchPic( float x, float y, float w, float h, float s1, float t1, float s2, float t2, int hShader );
void		SPR_DrawStretchRaw( int x, int y, int w, int h, int cols, int rows, const unsigned char *data );
int			SPR_RegisterModel( const char *name );
int			SPR_RegisterSkin( const char *name );
int			SPR_RegisterShader( const char *name );
int			SPR_RegisterShaderNoMip( const char *name );
void		SPR_LoadWorld( const char *name );
void		SPR_ModelBounds( int model, float *mins, float *maxs );
int			SPR_LerpTag( void *tag, int model, int startFrame, int endFrame, float frac, const char *tagName );
void		SPR_GetLighting( const float *origin, float *ambient, float *directed, float *lightDir );
int			SPR_MarkFragments( int numPoints, const void *points, const float *projection, int maxPoints,
				float *pointBuffer, int maxFragments, void *fragmentBuffer );
void		SPR_GetVidSize( int *w, int *h );
/* what sp_speeds adds up: each is a stretch of the frame, except for the counts */
enum { SPT_GAME, SPT_CGAME, SPT_TRACES, SPT_NUMTIMES };
double		SP_Clock( void );						/* milliseconds, 0 unless sp_speeds is on */
void		SP_AddTime( int which, double since, int count );
void		SPR_ReadPicture( unsigned char *rgba );	/* 256 x 256 of the frame, from the bottom up */

int			SPS_RegisterSound( const char *name );
void		SPS_StartSound( const float *origin, int entnum, int entchannel, int sfx );
void		SPS_StartSoundVolume( const float *origin, int entnum, int entchannel, int sfx, int volume );
void		SPS_StartLocalSound( int sfx, int channel );
void		SPS_ClearLoopingSounds( void );
void		SPS_AddLoopingSound( int entnum, const float *origin, const float *velocity, int sfx );
void		SPS_UpdateEntityPosition( int entnum, const float *origin );
void		SPS_Respatialize( int entnum, const float *origin, float (*axis)[3], int inwater );
void		SPS_StartBackgroundTrack( const char *intro, const char *loop );
void		SPS_Pause( void );
void		SPS_Resume( void );
int			SPS_Duration( int sfx );				/* milliseconds */

/* the player's controls, everything pressed since the last call included */
void		SP_GetUserCmd( int *angles, signed char *forward, signed char *right, signed char *up, int *buttons );
int			SP_ClientState( void );

/*
 * sp_bridge.cpp, for the engine
 */
void		SP_NewGame( const char *map );
void		SP_Transition( const char *map, const char *spawn, int hub );
void		SP_SaveGame( const char *name );
void		SP_LoadSave( const char *name );
int			SP_AllowedToSave( void );
void		SP_WantPicture( void );					/* a menu is about to cover the game */
int			SP_InGame( void );
void		SP_UnloadGame( void );
void		SP_DrawFrame( int stereo );
void		SP_DrawLoadFrame( void );
int			SP_GameCommand( void );
extern char	sp_saveComment[SP_COMMENT_SIZE];		/* typed in the menu */

/*
 * sp_ui_bridge.cpp, for the engine
 */
int			SPUI_Load( void );
void		SPUI_Shutdown( void );
void		SPUI_Refresh( int realtime );
void		SPUI_KeyEvent( int key );
void		SPUI_MouseEvent( int dx, int dy );
int			SPUI_IsFullscreen( void );
void		SPUI_SetActiveMenu( const char *name );	/* "main", "ingame" or NULL */
int			SPUI_ConsoleCommand( void );
void		SPUI_DrawConnect( void );

#ifdef __cplusplus
}
#endif

#endif
