/*
===========================================================================
The single player campaign: hosting the menus.  See sp_local.h.

Based on the bridge of VoyagerSP-Android.
===========================================================================
*/

#include <stdio.h>
#include <string.h>
#include "ef_compat.h"
#include "q_shared.h"
#include "tr_types.h"
#include "ui_public.h"
#include "sp_local.h"

// The engine
extern "C" {
	int			Com_Milliseconds( void );
	void		Cvar_Set( const char *name, const char *value );
	void		Cvar_SetValue( const char *name, float value );
	void		Cvar_Reset( const char *name );
	cvar_t		*Cvar_Get( const char *name, const char *value, int flags );
	float		Cvar_VariableValue( const char *name );
	void		Cvar_VariableStringBuffer( const char *name, char *buf, int bufsize );
	void		Cvar_InfoStringBuffer( int bit, char *buf, int bufsize );
	int			Cmd_Argc( void );
	void		Cmd_ArgvBuffer( int arg, char *buffer, int bufferLength );
	void		Cmd_TokenizeString( const char *text );
	void		Cbuf_ExecuteText( int when, const char *text );
	int			FS_FOpenFileByMode( const char *qpath, fileHandle_t *f, fsMode_t mode );
	int			FS_Read( void *buffer, int len, fileHandle_t f );
	int			FS_Write( const void *buffer, int len, fileHandle_t f );
	int			FS_Seek( fileHandle_t f, long offset, int origin );
	void		FS_FCloseFile( fileHandle_t f );
	int			FS_GetFileList( const char *path, const char *ext, char *listbuf, int bufsize );
	long		FS_ReadFile( const char *qpath, void **buffer );
	void		FS_FreeFile( void *buffer );
	char		*Sys_GetClipboardData( void );
	void		Z_Free( void *ptr );
	void		SCR_UpdateScreen( void );
	char		*Key_KeynumToString( int keynum );
	char		*Key_GetBinding( int keynum );
	void		Key_SetBinding( int keynum, const char *binding );
	qboolean	Key_IsDown( int keynum );
	qboolean	Key_GetOverstrikeMode( void );
	void		Key_SetOverstrikeMode( qboolean state );
	void		Key_ClearStates( void );
	int			Key_GetCatcher( void );
	void		Key_SetCatcher( int catcher );
}

#define UI_FS_SEEK_CUR	0		// as in the engine's fsOrigin_t

static void		*ui_module;
static uiexport_t *ux;

static void CopyString( char *dest, const char *src, int size )
{
	if ( size > 0 ) {
		strncpy( dest, src ? src : "", size - 1 );
		dest[size - 1] = 0;
	}
}

/*
===============================================================================

THE MENUS' SIDE OF THE INTERFACE

===============================================================================
*/

static void UII_Cvar_Create( const char *name, const char *value, int flags )
{
	Cvar_Get( name, value, flags );
}

static int UII_FS_ReadFile( const char *name, void **buffer )
{
	return FS_ReadFile( name, buffer );
}

static void UII_R_AddRefEntityToScene( const refEntity_t *ent )
{
	SPR_AddRefEntity( ent, sizeof( *ent ) );
}

static void UII_R_AddPolyToScene( qhandle_t shader, int numVerts, const polyVert_t *verts )
{
	SPR_AddPoly( shader, numVerts, verts );
}

static void UII_R_AddLightToScene( const vec3_t org, float intensity, float r, float g, float b )
{
	SPR_AddLight( org, intensity, r, g, b );
}

static void UII_R_RenderScene( const refdef_t *refdef )
{
	SPR_RenderScene( refdef, sizeof( *refdef ) );
}

static void UII_R_LerpTag( orientation_t *tag, clipHandle_t model, int startFrame, int endFrame, float frac,
	const char *name )
{
	SPR_LerpTag( tag, model, startFrame, endFrame, frac, name );
}

static void UII_DrawStretchRaw( int x, int y, int w, int h, int cols, int rows, const byte *data, float light )
{
	SPR_DrawStretchRaw( x, y, w, h, cols, rows, data );
}

static void UII_S_StartLocalLoopingSound( sfxHandle_t sfx )
{
	static const float origin[3] = { 0, 0, 0 };

	SPS_AddLoopingSound( 0, origin, origin, sfx );
}

static void UII_Key_KeynumToStringBuf( int key, char *buffer, int size )
{
	CopyString( buffer, Key_KeynumToString( key ), size );
}

static void UII_Key_GetBindingBuf( int key, char *buffer, int size )
{
	CopyString( buffer, Key_GetBinding( key ), size );
}

static void UII_GetClipboardData( char *buffer, int size )
{
	char *data = Sys_GetClipboardData();

	CopyString( buffer, data, size );
	if ( data ) {
		Z_Free( data );
	}
}

static void UII_GetGlconfig( glconfig_t *config )
{
	memset( config, 0, sizeof( *config ) );
	SPR_GetVidSize( &config->vidWidth, &config->vidHeight );
	config->windowAspect = (float) config->vidWidth / config->vidHeight;
}

// The engine has another state after the first two
static connstate_t UII_GetClientState( void )
{
	int state = SP_ClientState();

	return (connstate_t)( state <= 1 ? state : state - 1 );
}

static void UII_GetConfigString( int index, char *buffer, int size )
{
	CopyString( buffer, "", size );
}

static void UII_PrecacheScreenshot( void )
{
	// some menus call this again when they're already there
	if ( SP_InGame() && !( Key_GetCatcher() & KEYCATCH_UI ) ) {
		SP_WantPicture();
	}
}

// The description comes first in a saved game, then the picture
static qboolean ReadFromSave( const char *name, unsigned chunk, void *data, int size )
{
	char			path[128];
	fileHandle_t	f = 0;
	unsigned		header[3];
	qboolean		found = qfalse;

	if ( !name || !name[0] ) {
		return qfalse;
	}
	snprintf( path, sizeof( path ), "saves/%s.sav", name );
	FS_FOpenFileByMode( path, &f, FS_READ );
	if ( !f ) {
		return qfalse;
	}
	for ( int i = 0; i < 2 && FS_Read( header, sizeof( header ), f ) == sizeof( header ); i++ ) {
		if ( header[0] == chunk ) {
			found = (qboolean)( header[1] == (unsigned) size && FS_Read( data, size, f ) == size );
			break;
		}
		if ( header[1] > 0x100000 ) {
			break;
		}
		FS_Seek( f, header[1] + 4, UI_FS_SEEK_CUR );
	}
	FS_FCloseFile( f );
	return found;
}

static qboolean UII_SG_GetSaveImage( const char *name, void *address )
{
	return ReadFromSave( name, 'S' << 24 | 'H' << 16 | 'O' << 8 | 'T', address, 256 * 256 * 4 );
}

static void *UII_SG_GetSaveGameComment( const char *name )
{
	static char comment[SP_COMMENT_SIZE];

	return ReadFromSave( name, 'C' << 24 | 'O' << 16 | 'M' << 8 | 'M', comment, sizeof( comment ) ) ? comment : NULL;
}

static qboolean UII_SG_ValidateForLoadSaveScreen( const char *name )
{
	return (qboolean)( UII_SG_GetSaveGameComment( name ) != NULL );
}

static qboolean UII_SG_GameAllowedToSaveHere( qboolean inCamera )
{
	// Every menu asks this first, only to stay away during a cutscene
	return SP_InGame() ? (qboolean) SP_AllowedToSave() : inCamera;
}

static void UII_SG_StoreSaveGameComment( const char *comment )
{
	CopyString( sp_saveComment, comment, sizeof( sp_saveComment ) );
}

static byte *UII_SCR_GetScreenshot( qboolean *valid )
{
	if ( valid ) {
		*valid = qfalse;
	}
	return NULL;
}

/*
===============================================================================

THE ENGINE'S SIDE

===============================================================================
*/

extern "C" int SPUI_Load( void )
{
	typedef uiexport_t *(*getUIAPI_t)( void );
	static uiimport_t	import;
	getUIAPI_t			getUIAPI;

	SPUI_Shutdown();
	ui_module = SP_OpenModule( "efui" );
	if ( !ui_module ) {
		return 0;
	}
	getUIAPI = (getUIAPI_t) SP_ModuleSymbol( ui_module, "GetUIAPI" );
	if ( !getUIAPI ) {
		SPUI_Shutdown();
		return 0;
	}

	memset( &import, 0, sizeof( import ) );
	import.Printf = SP_ComPrintf();
	import.Error = SP_ComError;
	import.Cvar_Set = Cvar_Set;
	import.Cvar_VariableValue = Cvar_VariableValue;
	import.Cvar_VariableStringBuffer = Cvar_VariableStringBuffer;
	import.Cvar_SetValue = Cvar_SetValue;
	import.Cvar_Reset = Cvar_Reset;
	import.Cvar_Create = UII_Cvar_Create;
	import.Cvar_InfoStringBuffer = Cvar_InfoStringBuffer;
	import.Argc = Cmd_Argc;
	import.Argv = Cmd_ArgvBuffer;
	import.Cmd_ExecuteText = Cbuf_ExecuteText;
	import.Cmd_TokenizeString = Cmd_TokenizeString;
	import.FS_FOpenFile = FS_FOpenFileByMode;
	import.FS_Read = FS_Read;
	import.FS_Write = FS_Write;
	import.FS_FCloseFile = FS_FCloseFile;
	import.FS_GetFileList = FS_GetFileList;
	import.FS_ReadFile = UII_FS_ReadFile;
	import.FS_FreeFile = FS_FreeFile;
	import.R_RegisterModel = SPR_RegisterModel;
	import.R_RegisterSkin = SPR_RegisterSkin;
	import.R_RegisterShader = SPR_RegisterShader;
	import.R_RegisterShaderNoMip = SPR_RegisterShaderNoMip;
	import.R_ClearScene = SPR_ClearScene;
	import.R_AddRefEntityToScene = UII_R_AddRefEntityToScene;
	import.R_AddPolyToScene = UII_R_AddPolyToScene;
	import.R_AddLightToScene = UII_R_AddLightToScene;
	import.R_RenderScene = UII_R_RenderScene;
	import.R_SetColor = SPR_SetColor;
	import.R_DrawStretchPic = SPR_DrawStretchPic;
	import.R_ScissorPic = SPR_DrawStretchPic;
	import.UpdateScreen = SCR_UpdateScreen;
	import.PrecacheScreenshot = UII_PrecacheScreenshot;
	import.R_LerpTag = UII_R_LerpTag;
	import.S_StartLocalSound = SPS_StartLocalSound;
	import.S_RegisterSound = SPS_RegisterSound;
	import.S_StartLocalLoopingSound = UII_S_StartLocalLoopingSound;
	import.DrawStretchRaw = UII_DrawStretchRaw;
	import.SG_GetSaveImage = UII_SG_GetSaveImage;
	import.SG_GetSaveGameComment = UII_SG_GetSaveGameComment;
	import.SG_ValidateForLoadSaveScreen = UII_SG_ValidateForLoadSaveScreen;
	import.SG_GameAllowedToSaveHere = UII_SG_GameAllowedToSaveHere;
	import.SG_StoreSaveGameComment = UII_SG_StoreSaveGameComment;
	import.SCR_GetScreenshot = UII_SCR_GetScreenshot;
	import.Key_KeynumToStringBuf = UII_Key_KeynumToStringBuf;
	import.Key_GetBindingBuf = UII_Key_GetBindingBuf;
	import.Key_SetBinding = Key_SetBinding;
	import.Key_IsDown = Key_IsDown;
	import.Key_GetOverstrikeMode = Key_GetOverstrikeMode;
	import.Key_SetOverstrikeMode = Key_SetOverstrikeMode;
	import.Key_ClearStates = Key_ClearStates;
	import.Key_GetCatcher = Key_GetCatcher;
	import.Key_SetCatcher = Key_SetCatcher;
	import.GetClipboardData = UII_GetClipboardData;
	import.GetGlconfig = UII_GetGlconfig;
	import.GetClientState = UII_GetClientState;
	import.GetConfigString = UII_GetConfigString;
	import.Milliseconds = Com_Milliseconds;
	ux = getUIAPI();
	ux->UI_Init( UI_API_VERSION, &import );
	return 1;
}

extern "C" void SPUI_Shutdown( void )
{
	if ( ux ) {
		ux->UI_Shutdown();
		ux = NULL;
	}
	if ( ui_module ) {
		SP_CloseModule( ui_module );
		ui_module = NULL;
	}
}

extern "C" void SPUI_Refresh( int realtime )
{
	ux->UI_Refresh( realtime );
}

extern "C" void SPUI_KeyEvent( int key )
{
	ux->UI_KeyEvent( key );
}

extern "C" void SPUI_MouseEvent( int dx, int dy )
{
	ux->UI_MouseEvent( dx, dy );
}

extern "C" int SPUI_IsFullscreen( void )
{
	qboolean fullscreen = qfalse;

	ux->UI_GetActiveMenu( NULL, &fullscreen );
	return fullscreen;
}

extern "C" void SPUI_SetActiveMenu( const char *name )
{
	ux->UI_SetActiveMenu( name, "" );
}

extern "C" int SPUI_ConsoleCommand( void )
{
	return ux->UI_ConsoleCommand();
}

extern "C" void SPUI_DrawConnect( void )
{
	ux->UI_DrawConnect( "", "" );
}
