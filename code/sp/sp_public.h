/* The campaign, as the rest of the engine sees it: see sp_local.h */
#ifndef SP_PUBLIC_H
#define SP_PUBLIC_H

void		SP_Init( void );
struct vm_s	*SP_InitUI( void );
qboolean	SP_DrawScreen( void );		/* qtrue: it has the screen for itself */
qboolean	SP_FilmKey( int key );		/* qtrue: it was to skip a film */

/* sp_film.c */
void		SP_PlayFilm_f( void );
qboolean	SP_DrawFilm( void );
void		SP_CloseFilm( void );

#endif
