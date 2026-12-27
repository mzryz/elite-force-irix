/*
===========================================================================
This file is part of Quake III Arena source code.

Quake III Arena source code is free software; you can redistribute it
and/or modify it under the terms of the GNU General Public License as
published by the Free Software Foundation; either version 2 of the License,
or (at your option) any later version.
===========================================================================
*/

// tr_merge.c -- draws several entities that look the same in one go
//
// Each entity has its own matrix, so doors and small models used to be a batch each,
// even with the same shader.  Most of the time for a small batch goes to OpenGL
// checking its settings again.  Here the vertexes are moved to where they are in the
// world instead, and everything with that shader is drawn together.  What depends on
// the entity, like its light, is still worked out for each of them.
//
// Everything here runs on the thread that draws.

#include "tr_local.h"

#ifdef USE_NATIVE_X11

#define MAX_PARTS	256

typedef struct {
	trRefEntity_t	*entity;
	int				first, count;	// vertexes
} part_t;

qboolean		rb_merging;

static part_t	parts[MAX_PARTS];
static int		numParts;			// finished ones
static int		partStart;			// where the current entity's vertexes start

static qboolean RB_ShaderMerges( const shader_t *shader, surfaceType_t type ) {
	int		i, b, t;

	if ( shader->remappedShader ) {
		shader = shader->remappedShader;
	}
	if ( shader->isSky || shader->numDeforms || shader->entityMergable || shader == tr.shadowShader ||
		( shader->optimalStageIteratorFunc != RB_StageIteratorGeneric &&
		shader->optimalStageIteratorFunc != RB_StageIteratorVertexLitTexture ) ) {
		return qfalse;
	}

	for ( i = 0 ; i < MAX_SHADER_STAGES && shader->stages[i] ; i++ ) {
		const shaderStage_t	*stage = shader->stages[i];

		// these need positions relative to the entity
		if ( stage->alphaGen == AGEN_LIGHTING_SPECULAR || stage->alphaGen == AGEN_PORTAL ) {
			return qfalse;
		}
		// these models have no colours, and would get what was left there
		if ( ( type == SF_MD3 || type == SF_MDR || type == SF_IQM ) &&
			( stage->rgbGen == CGEN_VERTEX || stage->rgbGen == CGEN_EXACT_VERTEX || stage->rgbGen == CGEN_ONE_MINUS_VERTEX ||
			stage->alphaGen == AGEN_VERTEX || stage->alphaGen == AGEN_ONE_MINUS_VERTEX ) ) {
			return qfalse;
		}
		for ( b = 0 ; b < NUM_TEXTURE_BUNDLES ; b++ ) {
			const textureBundle_t	*bundle = &stage->bundle[b];

			if ( !bundle->image[0] ) {
				continue;
			}
			if ( bundle->tcGen != TCGEN_IDENTITY && bundle->tcGen != TCGEN_LIGHTMAP && bundle->tcGen != TCGEN_TEXTURE ) {
				return qfalse;
			}
			for ( t = 0 ; t < bundle->numTexMods ; t++ ) {
				if ( bundle->texMods[t].type == TMOD_TURBULENT || bundle->texMods[t].type == TMOD_ENTITY_TRANSLATE ) {
					return qfalse;
				}
			}
		}
	}
	return qtrue;
}

/*
================
RB_EntityMerges

Can this surface go together with those of other entities, as far as the entity goes?
================
*/
qboolean RB_EntityMerges( int entityNum ) {
	const refEntity_t	*e;

	if ( entityNum == REFENTITYNUM_WORLD ) {
		return qtrue;
	}
	e = &backEnd.refdef.entities[entityNum].e;
	return e->reType == RT_MODEL && !e->shaderTime
		&& !( e->renderfx & ( RF_FIRST_PERSON | RF_DEPTHHACK | RF_CROSSHAIR
#ifdef ELITEFORCE
		| RF_FORCE_ENT_ALPHA
#endif
		) );
}

/*
================
RB_StartMerging

Called before a new batch.  It is only worth it if another entity follows.
================
*/
qboolean RB_StartMerging( const drawSurf_t *drawSurf, const drawSurf_t *end ) {
	const unsigned	entityBits = ( ( 1 << REFENTITYNUM_BITS ) - 1 ) << QSORT_REFENTITYNUM_SHIFT;
	const drawSurf_t *next;
	shader_t		*shader;
	int				entityNum, nextEntity, fogNum, dlighted;

	if ( !r_mergeEntities->integer || r_smoothEdges->integer || r_worldLists->integer || r_showtris->integer ||
		r_shownormals->integer ) {
		return qfalse;
	}
	for ( next = drawSurf + 1 ; next < end && next->sort == drawSurf->sort ; next++ ) {
	}
	if ( next == end || ( ( next->sort ^ drawSurf->sort ) & ~entityBits ) ) {
		return qfalse;
	}

	R_DecomposeSort( next->sort, &nextEntity, &shader, &fogNum, &dlighted );
	R_DecomposeSort( drawSurf->sort, &entityNum, &shader, &fogNum, &dlighted );
	return !dlighted && RB_EntityMerges( entityNum ) && RB_EntityMerges( nextEntity ) &&
		RB_ShaderMerges( shader, *drawSurf->surface ) && RB_ShaderMerges( shader, *next->surface );
}

/*
================
RB_CanJoin

Can the surfaces of this entity be added to the batch that is being merged?
================
*/
qboolean RB_CanJoin( int entityNum, const shader_t *shader, const surfaceType_t *surface ) {
	return numParts < MAX_PARTS - 1 && RB_EntityMerges( entityNum ) && RB_ShaderMerges( shader, *surface );
}

// a batch starts
void RB_ResetParts( void ) {
	numParts = 0;
	partStart = 0;
}

/*
================
RB_FinishPart

The current entity has added its last vertex to this batch.  backEnd.or is still its own.
================
*/
void RB_FinishPart( void ) {
	const orientationr_t	*or = &backEnd.or;
	int		i, count = tess.numVertexes - partStart;

	if ( count <= 0 ) {
		return;
	}

	parts[numParts].entity = backEnd.currentEntity;
	parts[numParts].first = partStart;
	parts[numParts].count = count;
	numParts++;

	if ( backEnd.currentEntity != &tr.worldEntity ) {
		const float	a00 = or->axis[0][0], a01 = or->axis[0][1], a02 = or->axis[0][2];
		const float	a10 = or->axis[1][0], a11 = or->axis[1][1], a12 = or->axis[1][2];
		const float	a20 = or->axis[2][0], a21 = or->axis[2][1], a22 = or->axis[2][2];
		const float	o0 = or->origin[0], o1 = or->origin[1], o2 = or->origin[2];
		float		*v = tess.xyz[partStart];

		for ( i = 0 ; i < count ; i++, v += 4 ) {
			const float	x = v[0], y = v[1], z = v[2];

			v[0] = x * a00 + y * a10 + z * a20 + o0;
			v[1] = x * a01 + y * a11 + z * a21 + o1;
			v[2] = x * a02 + y * a12 + z * a22 + o2;
		}
	}
	partStart = tess.numVertexes;
}

/*
================
RB_ForEachPart

Work out colours that depend on the entity
================
*/
void RB_ForEachPart( void ( *calc )( unsigned char *colors ), unsigned char *colors ) {
	trRefEntity_t	*entity = backEnd.currentEntity;
	int				i, all = tess.numVertexes;

	if ( !rb_merging ) {
		calc( colors );
		return;
	}
	for ( i = 0 ; i < numParts ; i++ ) {
		backEnd.currentEntity = parts[i].entity;
		tess.firstVertex = parts[i].first;
		tess.numVertexes = parts[i].count;
		calc( colors + 4 * parts[i].first );
	}
	backEnd.currentEntity = entity;
	tess.firstVertex = 0;
	tess.numVertexes = all;
}
#endif
