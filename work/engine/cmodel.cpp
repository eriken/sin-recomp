/*
 * Copyright (C) 1997-2001 Id Software, Inc.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or (at
 * your option) any later version.
 *
 * This program is distributed in the hope that it will be useful, but
 * WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 *
 * See the GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA
 * 02111-1307, USA.
 *

 */

// SiN collision model.
// 
// The algorithms below (area flooding, point/box leaf queries, brush clipping,
// hull traces, PVS/PHS decompression) are Yamagi Quake II's src/common/collision.c,
// pinned in THIRD_PARTY.md, kept as close to the original as possible. The map
// loaders at the end are new and read SiN's "RBSP" v1 lumps (larger texinfo and
// brush side records; see bspc sinfiles.h). The surface hit by a trace is SiN's
// csurface_t, one per texinfo.
#include "cmodel.h"
#include <map>
#include <string>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

extern "C" void Com_Error(int code, const char* fmt, ...);
extern "C" void Com_Printf(const char* fmt, ...);
#define Com_DPrintf(...) ((void)0)
#ifndef ERR_DROP
#define ERR_DROP 1
#endif

typedef csurface_t mapsurface_t;

typedef struct
{
	cplane_t	*plane;
	int			children[2]; /* negative numbers are leafs */
} cnode_t;

typedef struct
{
	cplane_t	*plane;
	mapsurface_t	*surface;
} cbrushside_t;

typedef struct
{
	int			contents;
	int			cluster;
	int			area;
	unsigned short	firstleafbrush;
	unsigned short	numleafbrushes;
} cleaf_t;

typedef struct
{
	int			contents;
	unsigned int			numsides;
	unsigned int			firstbrushside;
	int			checkcount;	/* to avoid repeated testings */
} cbrush_t;

typedef struct
{
	int		numareaportals;
	int		firstareaportal;
	int		floodnum; /* if two areas have equal floodnums, they are connected */
	int		floodvalid;
} carea_t;

typedef struct { int portalnum; int otherarea; } dareaportal_t;
typedef struct { int numclusters; int bitofs[8][2]; } dvis_t;
#define DVIS_PVS 0
#define DVIS_PHS 1

// SiN limits (bspc sinfiles.h)
#define MAX_MAP_MODELS 1024
#define MAX_MAP_BRUSHES 8192
#define MAX_MAP_ENTSTRING 0x40000
#define MAX_MAP_TEXINFO 8192
#define MAX_MAP_AREAS 256
#define MAX_MAP_AREAPORTALS 1024
#define MAX_MAP_PLANES 65536
#define MAX_MAP_NODES 65536
#define MAX_MAP_BRUSHSIDES 65536
#define MAX_MAP_LEAFS 65536
#define MAX_MAP_LEAFBRUSHES 65536
#define MAX_MAP_VISIBILITY 0x280000

static byte *cmod_base;
static byte map_visibility[MAX_MAP_VISIBILITY];
alignas(int32_t) static byte pvsrow[MAX_MAP_LEAFS / 8];
static byte phsrow[MAX_MAP_LEAFS / 8];
static carea_t	map_areas[MAX_MAP_AREAS];
static cbrush_t map_brushes[MAX_MAP_BRUSHES];
static cbrushside_t map_brushsides[MAX_MAP_BRUSHSIDES];
static cbrush_t *box_brush;
static cleaf_t *box_leaf;
static cleaf_t	map_leafs[MAX_MAP_LEAFS];
static cmodel_t map_cmodels[MAX_MAP_MODELS];
static cnode_t	map_nodes[MAX_MAP_NODES+6]; /* extra for box hull */
static cplane_t *box_planes;
static cplane_t map_planes[MAX_MAP_PLANES+12]; /* extra for box hull */
static int map_noareas_value = 0;
static dareaportal_t map_areaportals[MAX_MAP_AREAPORTALS];
static dvis_t *map_vis = (dvis_t *)map_visibility;
static int box_headnode;
static int checkcount;
static int emptyleaf, solidleaf;
static int floodvalid;
static float *leaf_mins, *leaf_maxs;
static int leaf_count, leaf_maxcount;
static int *leaf_list;
static int leaf_topnode;
static int numareaportals;
static int numareas = 1;
static int numbrushes;
static int numbrushsides;
static int numclusters = 1;
static int numcmodels;
static int numleafbrushes;
static int numleafs = 1; /* allow leaf funcs to be called without a map */
static int numnodes;
static int numplanes;
static int numtexinfo;
static int numvisibility;
static int trace_contents;
static mapsurface_t nullsurface;
static qboolean portalopen[MAX_MAP_AREAPORTALS];
static qboolean trace_ispoint; /* optimized case */
static trace_t trace_trace;
static unsigned short map_leafbrushes[MAX_MAP_LEAFBRUSHES];
static vec3_t trace_start, trace_end;
static vec3_t trace_mins, trace_maxs;
static vec3_t trace_extents;
static std::vector<mapsurface_t> map_surfaces;


#ifndef DEDICATED_ONLY
int		c_pointcontents;
int		c_traces, c_brush_traces;
#endif

/* 1/32 epsilon to keep floating point happy */
#define DIST_EPSILON (0.03125f)

static void
FloodArea_r(carea_t *area, int floodnum)
{
	int i;
	const dareaportal_t *p;

	if (area->floodvalid == floodvalid)
	{
		if (area->floodnum == floodnum)
		{
			return;
		}

		Com_Error(ERR_DROP, "%s: reflooded", __func__);
		return;
	}

	area->floodnum = floodnum;
	area->floodvalid = floodvalid;
	p = &map_areaportals[area->firstareaportal];

	for (i = 0; i < area->numareaportals; i++, p++)
	{
		if (portalopen[(p->portalnum)])
		{
			FloodArea_r(&map_areas[(p->otherarea)], floodnum);
		}
	}
}

static void
FloodAreaConnections(void)
{
	int i, floodnum;

	/* all current floods are now invalid */
	floodvalid++;
	floodnum = 0;

	/* area 0 is not used */
	for (i = 1; i < numareas; i++)
	{
		carea_t *area;

		area = &map_areas[i];

		if (area->floodvalid == floodvalid)
		{
			continue; /* already flooded into */
		}

		floodnum++;
		FloodArea_r(area, floodnum);
	}
}

void
CM_SetAreaPortalState(int portalnum, qboolean open)
{
	if (portalnum > numareaportals)
	{
		Com_Error(ERR_DROP, "areaportal > numareaportals");
	}

	portalopen[portalnum] = open;
	FloodAreaConnections();
}

qboolean
CM_AreasConnected(int area1, int area2)
{
	if (map_noareas_value)
	{
		return true;
	}

	if ((area1 > numareas) || (area2 > numareas))
	{
		Com_Error(ERR_DROP, "area > numareas");
	}

	if (map_areas[area1].floodnum == map_areas[area2].floodnum)
	{
		return true;
	}

	return false;
}

/*
 * Writes a length byte followed by a bit vector of all the areas
 * that area in the same flood as the area parameter
 *
 * This is used by the client refreshes to cull visibility
 */
int
CM_WriteAreaBits(byte *buffer, int area)
{
	int bytes;

	bytes = (numareas + 7) >> 3;

	if (map_noareas_value)
	{
		/* for debugging, send everything */
		memset(buffer, 255, bytes);
	}

	else
	{
		int floodnum, i;

		memset(buffer, 0, bytes);

		floodnum = map_areas[area].floodnum;

		for (i = 0; i < numareas; i++)
		{
			if ((map_areas[i].floodnum == floodnum) || !area)
			{
				buffer[i >> 3] |= 1 << (i & 7);
			}
		}
	}

	return bytes;
}

/*
 * Writes the portal state to a savegame file
 */
void
CM_WritePortalState(FILE *f)
{
	fwrite(portalopen, sizeof(portalopen), 1, f);
}

/*
 * Reads the portal state from a savegame file
 * and recalculates the area connections
 */
void
CM_ReadPortalState(FILE *f)
{
	if (fread(portalopen, sizeof(portalopen), 1, f) != 1)
		Com_Error(ERR_DROP, "CM_ReadPortalState: short read");
	FloodAreaConnections();
}

/*
 * Returns true if any leaf under headnode has a cluster that
 * is potentially visible
 */
qboolean
CM_HeadnodeVisible(int nodenum, const byte *visbits)
{
	const cnode_t *node;

	if (nodenum < 0)
	{
		int leafnum1;
		int cluster;

		leafnum1 = -1 - nodenum;
		cluster = map_leafs[leafnum1].cluster;

		if (cluster == -1)
		{
			return false;
		}

		if (visbits[cluster >> 3] & (1 << (cluster & 7)))
		{
			return true;
		}

		return false;
	}

	node = &map_nodes[nodenum];

	if (CM_HeadnodeVisible(node->children[0], visbits))
	{
		return true;
	}

	return CM_HeadnodeVisible(node->children[1], visbits);
}

/*
 * Set up the planes and nodes so that the six floats of a bounding box
 * can just be stored out and get a proper clipping hull structure.
 */
static void
CM_InitBoxHull(void)
{
	cplane_t *p;
	int i;

	box_headnode = numnodes;
	box_planes = &map_planes[numplanes];

	if ((numnodes + 6 > MAX_MAP_NODES) ||
		(numbrushes + 1 > MAX_MAP_BRUSHES) ||
		(numleafbrushes + 1 > MAX_MAP_LEAFBRUSHES) ||
		(numbrushsides + 6 > MAX_MAP_BRUSHSIDES) ||
		(numplanes + 12 > MAX_MAP_PLANES))
	{
		Com_Error(ERR_DROP, "Not enough room for box tree");
	}

	box_brush = &map_brushes[numbrushes];
	box_brush->numsides = 6;
	box_brush->firstbrushside = numbrushsides;
	box_brush->contents = CONTENTS_MONSTER;

	box_leaf = &map_leafs[numleafs];
	box_leaf->contents = CONTENTS_MONSTER;
	box_leaf->firstleafbrush = numleafbrushes;
	box_leaf->numleafbrushes = 1;

	map_leafbrushes[numleafbrushes] = numbrushes;

	for (i = 0; i < 6; i++)
	{
		cbrushside_t *s;
		cnode_t *c;
		int side;

		side = i & 1;

		/* brush sides */
		s = &map_brushsides[numbrushsides + i];
		s->plane = map_planes + (numplanes + i * 2 + side);
		s->surface = &nullsurface;

		/* nodes */
		c = &map_nodes[box_headnode + i];
		c->plane = map_planes + (numplanes + i * 2);
		c->children[side] = -1 - emptyleaf;

		if (i != 5)
		{
			c->children[side ^ 1] = box_headnode + i + 1;
		}

		else
		{
			c->children[side ^ 1] = -1 - numleafs;
		}

		/* planes */
		p = &box_planes[i * 2];
		p->type = i >> 1;
		p->signbits = 0;
		VectorClear(p->normal);
		p->normal[i >> 1] = 1;

		p = &box_planes[i * 2 + 1];
		p->type = 3 + (i >> 1);
		p->signbits = 0;
		VectorClear(p->normal);
		p->normal[i >> 1] = -1;
	}
}

/*
 * To keep everything totally uniform, bounding boxes are turned into
 * small BSP trees instead of being compared directly.
 */
int
CM_HeadnodeForBox(vec3_t mins, vec3_t maxs)
{
	box_planes[0].dist = maxs[0];
	box_planes[1].dist = -maxs[0];
	box_planes[2].dist = mins[0];
	box_planes[3].dist = -mins[0];
	box_planes[4].dist = maxs[1];
	box_planes[5].dist = -maxs[1];
	box_planes[6].dist = mins[1];
	box_planes[7].dist = -mins[1];
	box_planes[8].dist = maxs[2];
	box_planes[9].dist = -maxs[2];
	box_planes[10].dist = mins[2];
	box_planes[11].dist = -mins[2];

	return box_headnode;
}

static int
CM_PointLeafnum_r(const vec3_t p, int num)
{
	float d;
	cnode_t *node;
	cplane_t *plane;

	while (num >= 0)
	{
		node = map_nodes + num;
		plane = node->plane;

		if (plane->type < 3)
		{
			d = p[plane->type] - plane->dist;
		}

		else
		{
			d = DotProduct(plane->normal, p) - plane->dist;
		}

		if (d < 0)
		{
			num = node->children[1];
		}

		else
		{
			num = node->children[0];
		}
	}

#ifndef DEDICATED_ONLY
	c_pointcontents++; /* optimize counter */
#endif

	return -1 - num;
}

int
CM_PointLeafnum(const vec3_t p)
{
	if (!numplanes)
	{
		return 0; /* sound may call this without map loaded */
	}

	return CM_PointLeafnum_r(p, 0);
}

/*
 * Fills in a list of all the leafs touched
 */
static void
CM_BoxLeafnums_r(int nodenum)
{
	while (1)
	{
		cplane_t *plane;
		cnode_t *node;
		int s;

		if (nodenum < 0)
		{
			if (leaf_count >= leaf_maxcount)
			{
				return;
			}

			leaf_list[leaf_count++] = -1 - nodenum;
			return;
		}

		node = &map_nodes[nodenum];
		plane = node->plane;
		s = BOX_ON_PLANE_SIDE(leaf_mins, leaf_maxs, plane);

		if (s == 1)
		{
			nodenum = node->children[0];
		}

		else if (s == 2)
		{
			nodenum = node->children[1];
		}

		else
		{
			/* go down both */
			if (leaf_topnode == -1)
			{
				leaf_topnode = nodenum;
			}

			CM_BoxLeafnums_r(node->children[0]);
			nodenum = node->children[1];
		}
	}
}

static int
CM_BoxLeafnums_headnode(vec3_t mins, vec3_t maxs, int *list,
		int listsize, int headnode, int *topnode)
{
	leaf_list = list;
	leaf_count = 0;
	leaf_maxcount = listsize;
	leaf_mins = mins;
	leaf_maxs = maxs;

	leaf_topnode = -1;

	CM_BoxLeafnums_r(headnode);

	if (topnode)
	{
		*topnode = leaf_topnode;
	}

	return leaf_count;
}

int
CM_BoxLeafnums(vec3_t mins, vec3_t maxs, int *list, int listsize, int *topnode)
{
	return CM_BoxLeafnums_headnode(mins, maxs, list,
			listsize, map_cmodels[0].headnode, topnode);
}

int
CM_PointContents(const vec3_t p, int headnode)
{
	int l;

	if (!numnodes) /* map not loaded */
	{
		return 0;
	}

	l = CM_PointLeafnum_r(p, headnode);

	return map_leafs[l].contents;
}

/*
 * Handles offseting and rotation of the end points for moving and
 * rotating entities
 */
int
CM_TransformedPointContents(const vec3_t p, int headnode,
		const vec3_t origin, const vec3_t angles)
{
	vec3_t p_l;
	vec3_t temp;
	vec3_t forward, right, up;
	int l;

	/* subtract origin offset */
	VectorSubtract(p, origin, p_l);

	/* rotate start and end into the models frame of reference */
	if ((headnode != box_headnode) &&
		(angles[0] || angles[1] || angles[2]))
	{
		AngleVectors(const_cast<float *>(angles), forward, right, up);

		VectorCopy(p_l, temp);
		p_l[0] = DotProduct(temp, forward);
		p_l[1] = -DotProduct(temp, right);
		p_l[2] = DotProduct(temp, up);
	}

	l = CM_PointLeafnum_r(p_l, headnode);

	return map_leafs[l].contents;
}

static void
CM_ClipBoxToBrush(vec3_t mins, vec3_t maxs, vec3_t p1,
		vec3_t p2, trace_t *trace, const cbrush_t *brush)
{
	int i, j;
	cplane_t *plane, *clipplane;
	float dist;
	float enterfrac, leavefrac;
	vec3_t ofs;
	float d1, d2;
	qboolean getout, startout;
	float f;
	cbrushside_t *side, *leadside;

	enterfrac = -1;
	leavefrac = 1;
	clipplane = NULL;

	if (!brush->numsides)
	{
		return;
	}

#ifndef DEDICATED_ONLY
	c_brush_traces++;
#endif

	getout = false;
	startout = false;
	leadside = NULL;

	for (i = 0; i < brush->numsides; i++)
	{
		side = &map_brushsides[brush->firstbrushside + i];
		plane = side->plane;

		if (!trace_ispoint)
		{
			/* general box case
			   push the plane out
			   apropriately for mins/maxs */
			for (j = 0; j < 3; j++)
			{
				if (plane->normal[j] < 0)
				{
					ofs[j] = maxs[j];
				}

				else
				{
					ofs[j] = mins[j];
				}
			}

			dist = DotProduct(ofs, plane->normal);
			dist = plane->dist - dist;
		}

		else
		{
			/* special point case */
			dist = plane->dist;
		}

		d1 = DotProduct(p1, plane->normal) - dist;
		d2 = DotProduct(p2, plane->normal) - dist;

		if (d2 > 0)
		{
			getout = true; /* endpoint is not in solid */
		}

		if (d1 > 0)
		{
			startout = true;
		}

		/* if completely in front of face, no intersection */
		if ((d1 > 0) && (d2 >= d1))
		{
			return;
		}

		if ((d1 <= 0) && (d2 <= 0))
		{
			continue;
		}

		/* crosses face */
		if (d1 > d2)
		{
			/* enter */
			f = (d1 - DIST_EPSILON) / (d1 - d2);

			if (f > enterfrac)
			{
				enterfrac = f;
				clipplane = plane;
				leadside = side;
			}
		}

		else
		{
			/* leave */
			f = (d1 + DIST_EPSILON) / (d1 - d2);

			if (f < leavefrac)
			{
				leavefrac = f;
			}
		}
	}

	if (!startout)
	{
		/* original point was inside brush */
		trace->startsolid = true;

		if (!getout)
		{
			trace->allsolid = true;
		}

		return;
	}

	if (enterfrac < leavefrac)
	{
		if ((enterfrac > -1) && (enterfrac < trace->fraction))
		{
			if (enterfrac < 0)
			{
				enterfrac = 0;
			}

			if (clipplane == NULL)
			{
				Com_Error(ERR_FATAL, "%s: clipplane was NULL!\n", __func__);
				return;
			}

			trace->fraction = enterfrac;
			trace->plane = *clipplane;
			trace->surface = leadside->surface;
			trace->contents = brush->contents;
		}
	}
}

static void
CM_TestBoxInBrush(vec3_t mins, vec3_t maxs, vec3_t p1,
		trace_t *trace, const cbrush_t *brush)
{
	int i, j;
	cplane_t *plane;
	vec3_t ofs;
	cbrushside_t *side;

	if (!brush->numsides)
	{
		return;
	}

	for (i = 0; i < brush->numsides; i++)
	{
		float d1, dist;

		side = &map_brushsides[brush->firstbrushside + i];
		plane = side->plane;

		/* general box case
		   push the plane out
		   apropriately for mins/maxs */
		for (j = 0; j < 3; j++)
		{
			if (plane->normal[j] < 0)
			{
				ofs[j] = maxs[j];
			}

			else
			{
				ofs[j] = mins[j];
			}
		}

		dist = DotProduct(ofs, plane->normal);
		dist = plane->dist - dist;

		d1 = DotProduct(p1, plane->normal) - dist;

		/* if completely in front of face, no intersection */
		if (d1 > 0)
		{
			return;
		}
	}

	/* inside this brush */
	trace->startsolid = trace->allsolid = true;
	trace->fraction = 0;
	trace->contents = brush->contents;
}

static void
CM_TraceToLeaf(int leafnum)
{
	const cleaf_t *leaf;
	int k;

	leaf = &map_leafs[leafnum];

	if (!(leaf->contents & trace_contents))
	{
		return;
	}

	/* trace line against all brushes in the leaf */
	for (k = 0; k < leaf->numleafbrushes; k++)
	{
		int brushnum;
		cbrush_t *b;

		brushnum = map_leafbrushes[leaf->firstleafbrush + k];
		b = &map_brushes[brushnum];

		if (b->checkcount == checkcount)
		{
			continue; /* already checked this brush in another leaf */
		}

		b->checkcount = checkcount;

		if (!(b->contents & trace_contents))
		{
			continue;
		}

		CM_ClipBoxToBrush(trace_mins, trace_maxs, trace_start,
				trace_end, &trace_trace, b);

		if (!trace_trace.fraction)
		{
			return;
		}
	}
}

static void
CM_TestInLeaf(int leafnum)
{
	const cleaf_t *leaf;
	int k;

	leaf = &map_leafs[leafnum];

	if (!(leaf->contents & trace_contents))
	{
		return;
	}

	/* trace line against all brushes in the leaf */
	for (k = 0; k < leaf->numleafbrushes; k++)
	{
		int brushnum;
		cbrush_t *b;

		brushnum = map_leafbrushes[leaf->firstleafbrush + k];
		b = &map_brushes[brushnum];

		if (b->checkcount == checkcount)
		{
			continue; /* already checked this brush in another leaf */
		}

		b->checkcount = checkcount;

		if (!(b->contents & trace_contents))
		{
			continue;
		}

		CM_TestBoxInBrush(trace_mins, trace_maxs, trace_start, &trace_trace, b);

		if (!trace_trace.fraction)
		{
			return;
		}
	}
}

static void
CM_RecursiveHullCheck(int num, float p1f, float p2f, const vec3_t p1, const vec3_t p2)
{
	cnode_t *node;
	cplane_t *plane;
	float t1, t2, offset;
	float frac, frac2;
	float idist;
	int i;
	vec3_t mid;
	int side;
	float midf;

	if (trace_trace.fraction <= p1f)
	{
		return; /* already hit something nearer */
	}

	/* if < 0, we are in a leaf node */
	if (num < 0)
	{
		CM_TraceToLeaf(-1 - num);
		return;
	}

	/* find the point distances to the seperating plane
	   and the offset for the size of the box */
	node = map_nodes + num;
	plane = node->plane;

	if (plane->type < 3)
	{
		t1 = p1[plane->type] - plane->dist;
		t2 = p2[plane->type] - plane->dist;
		offset = trace_extents[plane->type];
	}

	else
	{
		t1 = DotProduct(plane->normal, p1) - plane->dist;
		t2 = DotProduct(plane->normal, p2) - plane->dist;

		if (trace_ispoint)
		{
			offset = 0;
		}

		else
		{
			offset = (float)fabs(trace_extents[0] * plane->normal[0]) +
					 (float)fabs(trace_extents[1] * plane->normal[1]) +
					 (float)fabs(trace_extents[2] * plane->normal[2]);
		}
	}

	/* see which sides we need to consider */
	if ((t1 >= offset) && (t2 >= offset))
	{
		CM_RecursiveHullCheck(node->children[0], p1f, p2f, p1, p2);
		return;
	}

	if ((t1 < -offset) && (t2 < -offset))
	{
		CM_RecursiveHullCheck(node->children[1], p1f, p2f, p1, p2);
		return;
	}

	/* put the crosspoint DIST_EPSILON pixels on the near side */
	if (t1 < t2)
	{
		idist = 1.0f / (t1 - t2);
		side = 1;
		frac2 = (t1 + offset + DIST_EPSILON) * idist;
		frac = (t1 - offset + DIST_EPSILON) * idist;
	}

	else if (t1 > t2)
	{
		idist = 1.0 / (t1 - t2);
		side = 0;
		frac2 = (t1 - offset - DIST_EPSILON) * idist;
		frac = (t1 + offset + DIST_EPSILON) * idist;
	}

	else
	{
		side = 0;
		frac = 1;
		frac2 = 0;
	}

	/* move up to the node */
	if (frac < 0)
	{
		frac = 0;
	}

	if (frac > 1)
	{
		frac = 1;
	}

	midf = p1f + (p2f - p1f) * frac;

	for (i = 0; i < 3; i++)
	{
		mid[i] = p1[i] + frac * (p2[i] - p1[i]);
	}

	CM_RecursiveHullCheck(node->children[side], p1f, midf, p1, mid);

	/* go past the node */
	if (frac2 < 0)
	{
		frac2 = 0;
	}

	if (frac2 > 1)
	{
		frac2 = 1;
	}

	midf = p1f + (p2f - p1f) * frac2;

	for (i = 0; i < 3; i++)
	{
		mid[i] = p1[i] + frac2 * (p2[i] - p1[i]);
	}

	CM_RecursiveHullCheck(node->children[side ^ 1], midf, p2f, mid, p2);
}

trace_t
CM_BoxTrace(const vec3_t start, const vec3_t end, const vec3_t mins, const vec3_t maxs,
		int headnode, int brushmask)
{
	checkcount++; /* for multi-check avoidance */

#ifndef DEDICATED_ONLY
	c_traces++; /* for statistics, may be zeroed */
#endif

	/* fill in a default trace */
	memset(&trace_trace, 0, sizeof(trace_trace));
	trace_trace.fraction = 1;
	trace_trace.surface = &nullsurface;

	if (!numnodes)  /* map not loaded */
	{
		return trace_trace;
	}

	trace_contents = brushmask;
	VectorCopy(start, trace_start);
	VectorCopy(end, trace_end);
	VectorCopy(mins, trace_mins);
	VectorCopy(maxs, trace_maxs);

	/* check for position test special case */
	if ((start[0] == end[0]) && (start[1] == end[1]) && (start[2] == end[2]))
	{
		int leafs[1024];
		int i, numleafs;
		vec3_t c1, c2;
		int topnode;

		VectorAdd(start, mins, c1);
		VectorAdd(start, maxs, c2);

		for (i = 0; i < 3; i++)
		{
			c1[i] -= 1;
			c2[i] += 1;
		}

		numleafs = CM_BoxLeafnums_headnode(c1, c2, leafs, 1024,
				headnode, &topnode);

		for (i = 0; i < numleafs; i++)
		{
			CM_TestInLeaf(leafs[i]);

			if (trace_trace.allsolid)
			{
				break;
			}
		}

		VectorCopy(start, trace_trace.endpos);
		return trace_trace;
	}

	/* check for point special case */
	if ((mins[0] == 0) && (mins[1] == 0) && (mins[2] == 0) &&
		(maxs[0] == 0) && (maxs[1] == 0) && (maxs[2] == 0))
	{
		trace_ispoint = true;
		VectorClear(trace_extents);
	}

	else
	{
		trace_ispoint = false;
		trace_extents[0] = -mins[0] > maxs[0] ? -mins[0] : maxs[0];
		trace_extents[1] = -mins[1] > maxs[1] ? -mins[1] : maxs[1];
		trace_extents[2] = -mins[2] > maxs[2] ? -mins[2] : maxs[2];
	}

	/* general sweeping through world */
	CM_RecursiveHullCheck(headnode, 0, 1, start, end);

	if (trace_trace.fraction == 1)
	{
		VectorCopy(end, trace_trace.endpos);
	}

	else
	{
		int i;

		for (i = 0; i < 3; i++)
		{
			trace_trace.endpos[i] = start[i] + trace_trace.fraction *
									(end[i] - start[i]);
		}
	}

	return trace_trace;
}

/*
 * Handles offseting and rotation of the end points for moving and
 * rotating entities
 */
trace_t
CM_TransformedBoxTrace(const vec3_t start, const vec3_t end,
		const vec3_t mins, const vec3_t maxs, int headnode, int brushmask,
		const vec3_t origin, const vec3_t angles)
{
	vec3_t forward, right, up;
	vec3_t start_l, end_l;
	qboolean rotated;
	trace_t trace;
	vec3_t temp;

	/* subtract origin offset */
	VectorSubtract(start, origin, start_l);
	VectorSubtract(end, origin, end_l);

	/* rotate start and end into the models frame of reference */
	if ((headnode != box_headnode) &&
		(angles[0] || angles[1] || angles[2]))
	{
		rotated = true;
	}

	else
	{
		rotated = false;
	}

	if (rotated)
	{
		AngleVectors(const_cast<float *>(angles), forward, right, up);

		VectorCopy(start_l, temp);
		start_l[0] = DotProduct(temp, forward);
		start_l[1] = -DotProduct(temp, right);
		start_l[2] = DotProduct(temp, up);

		VectorCopy(end_l, temp);
		end_l[0] = DotProduct(temp, forward);
		end_l[1] = -DotProduct(temp, right);
		end_l[2] = DotProduct(temp, up);
	}

	/* sweep the box through the model */
	trace = CM_BoxTrace(start_l, end_l, mins, maxs, headnode, brushmask);

	if (rotated && (trace.fraction != 1.0))
	{
		vec3_t a;

		VectorNegate(angles, a);
		AngleVectors(a, forward, right, up);

		VectorCopy(trace.plane.normal, temp);
		trace.plane.normal[0] = DotProduct(temp, forward);
		trace.plane.normal[1] = -DotProduct(temp, right);
		trace.plane.normal[2] = DotProduct(temp, up);
	}

	trace.endpos[0] = start[0] + trace.fraction * (end[0] - start[0]);
	trace.endpos[1] = start[1] + trace.fraction * (end[1] - start[1]);
	trace.endpos[2] = start[2] + trace.fraction * (end[2] - start[2]);

	return trace;
}

int
CM_NumClusters(void)
{
	return numclusters;
}

int
CM_NumInlineModels(void)
{
	return numcmodels;
}


int
CM_LeafContents(int leafnum)
{
	if ((leafnum < 0) || (leafnum >= numleafs))
	{
		Com_Error(ERR_DROP, "CM_LeafContents: bad number");
	}

	return map_leafs[leafnum].contents;
}

int
CM_LeafCluster(int leafnum)
{
	if ((leafnum < 0) || (leafnum >= numleafs))
	{
		Com_Error(ERR_DROP, "CM_LeafCluster: bad number");
	}

	return map_leafs[leafnum].cluster;
}

int
CM_LeafArea(int leafnum)
{
	if ((leafnum < 0) || (leafnum >= numleafs))
	{
		Com_Error(ERR_DROP, "CM_LeafArea: bad number");
	}

	return map_leafs[leafnum].area;
}

void
CM_DecompressVis(byte *in, byte *out)
{
	int c;
	byte *out_p;
	int row;

	row = (numclusters + 7) >> 3;
	out_p = out;

	if (!in || !numvisibility)
	{
		/* no vis info, so make all visible */
		while (row)
		{
			*out_p++ = 0xff;
			row--;
		}

		return;
	}

	do
	{
		if (*in)
		{
			*out_p++ = *in++;
			continue;
		}

		c = in[1];
		in += 2;

		if ((out_p - out) + c > row)
		{
			c = row - (out_p - out);
			Com_DPrintf("warning: Vis decompression overrun\n");
		}

		while (c)
		{
			*out_p++ = 0;
			c--;
		}
	}
	while (out_p - out < row);
}

byte *
CM_ClusterPVS(int cluster)
{
	if (cluster == -1)
	{
		memset(pvsrow, 0, (numclusters + 7) >> 3);
	}
	else
	{
		CM_DecompressVis(map_visibility +
				(map_vis->bitofs[cluster][DVIS_PVS]), pvsrow);
	}

	return pvsrow;
}

byte *
CM_ClusterPHS(int cluster)
{
	if (cluster == -1)
	{
		memset(phsrow, 0, (numclusters + 7) >> 3);
	}

	else
	{
		CM_DecompressVis(map_visibility +
				(map_vis->bitofs[cluster][DVIS_PHS]), phsrow);
	}

	return phsrow;
}



/* ===================================================================== */
/* SiN "RBSP" v1 loaders (new code)                                      */
/* ===================================================================== */

namespace {

struct Lump { const byte *data; int length; };

int32_t rd32(const byte *p) { return int32_t(p[0] | p[1] << 8 | p[2] << 16 | uint32_t(p[3]) << 24); }
int16_t rd16(const byte *p) { return int16_t(p[0] | p[1] << 8); }
uint16_t rdu16(const byte *p) { return uint16_t(p[0] | p[1] << 8); }
float rdf(const byte *p) { int32_t i = rd32(p); float f; memcpy(&f, &i, 4); return f; }

enum {
	LUMP_ENTITIES, LUMP_PLANES, LUMP_VERTEXES, LUMP_VISIBILITY, LUMP_NODES, LUMP_TEXINFO,
	LUMP_FACES, LUMP_LIGHTING, LUMP_LEAFS, LUMP_LEAFFACES, LUMP_LEAFBRUSHES, LUMP_EDGES,
	LUMP_SURFEDGES, LUMP_MODELS, LUMP_BRUSHES, LUMP_BRUSHSIDES, LUMP_POP, LUMP_AREAS,
	LUMP_AREAPORTALS, LUMP_LIGHTINFO, HEADER_LUMPS
};

// On-disk record sizes for SiN RBSP v1.
enum {
	SIZE_PLANE = 20, SIZE_NODE = 28, SIZE_TEXINFO = 180, SIZE_LEAF = 28, SIZE_BRUSH = 12,
	SIZE_BRUSHSIDE = 8, SIZE_MODEL = 48, SIZE_AREA = 8, SIZE_AREAPORTAL = 8
};

int count(const Lump &l, int size, int max, const char *what)
{
	if (l.length % size) Com_Error(ERR_DROP, "SiN map: funny %s lump size", what);
	int n = l.length / size;
	if (n > max) Com_Error(ERR_DROP, "SiN map: too many %s", what);
	return n;
}

void LoadSurfaces(const Lump &l)
{
	numtexinfo = count(l, SIZE_TEXINFO, MAX_MAP_TEXINFO, "texinfo");
	if (numtexinfo < 1) Com_Error(ERR_DROP, "SiN map: no surfaces");
	map_surfaces.assign(numtexinfo, mapsurface_t{});
	for (int i = 0; i < numtexinfo; i++) {
		const byte *in = l.data + i * SIZE_TEXINFO;
		mapsurface_t &out = map_surfaces[i];
		// sin_texinfo_t: vecs[2][4] (32), flags (4), texture[64], nexttexinfo, trans_mag,
		// trans_angle, base_angle, animtime, nonlit, translucence, friction, restitution,
		// color[3], groupname[32].
		out.flags = rd32(in + 32);
		out.trans_mag = rdf(in + 104);
		out.trans_angle = float(rd32(in + 108));
		out.animtime = rdf(in + 116);
		out.nonlit = rdf(in + 120);
		out.translucence = rdf(in + 124);
		out.magnitude = rdf(in + 128);  // friction (see csurface_t comments)
		out.frequency = rdf(in + 132);  // restitution
		for (int k = 0; k < 3; k++) out.color[k] = rdf(in + 136 + 4 * k);
		memcpy(out.groupname, in + 148, 32);
		out.groupname[31] = 0;
		out.groupnumber = 0;
	}
	// Surfaces sharing a group name share a number (the game's surface manager
	// addresses named groups); animation frames chain through nexttexinfo.
	std::map<std::string, int> groups;
	for (int i = 0; i < numtexinfo; i++) {
		mapsurface_t &out = map_surfaces[i];
		// Unnamed surfaces are named by their number, as SiN's tools did: the game
		// only manages named groups (and damageable numbered ones). Sharing one
		// empty name made a bullet hit on any weak surface find a threshold-0
		// surface, and SurfaceModifier::DoDamage looped forever.
		if (!out.groupname[0]) snprintf(out.groupname, sizeof out.groupname, "%d", i);
		if (out.groupname[0]) {
			auto it = groups.emplace(out.groupname, int(groups.size()) + 1).first;
			out.groupnumber = it->second;
		}
		int next = rd32(l.data + i * SIZE_TEXINFO + 100);
		out.next = next > 0 && next < numtexinfo && next != i ? &map_surfaces[size_t(next)] : nullptr;
	}
}

void LoadLeafs(const Lump &l)
{
	numleafs = count(l, SIZE_LEAF, MAX_MAP_LEAFS, "leafs");
	if (numleafs < 1) Com_Error(ERR_DROP, "SiN map: no leafs");
	numclusters = 0;
	for (int i = 0; i < numleafs; i++) {
		const byte *in = l.data + i * SIZE_LEAF;
		cleaf_t *out = &map_leafs[i];
		out->contents = rd32(in);
		out->cluster = rd16(in + 4);
		out->area = rd16(in + 6);
		out->firstleafbrush = rdu16(in + 24);
		out->numleafbrushes = rdu16(in + 26);
		if (out->cluster >= numclusters) numclusters = out->cluster + 1;
	}
	if (map_leafs[0].contents != CONTENTS_SOLID) Com_Error(ERR_DROP, "Map leaf 0 is not CONTENTS_SOLID");
	solidleaf = 0;
	emptyleaf = -1;
	for (int i = 1; i < numleafs; i++)
		if (!map_leafs[i].contents) { emptyleaf = i; break; }
	if (emptyleaf == -1) Com_Error(ERR_DROP, "Map does not have an empty leaf");
}

void LoadLeafBrushes(const Lump &l)
{
	numleafbrushes = count(l, 2, MAX_MAP_LEAFBRUSHES, "leafbrushes");
	if (numleafbrushes < 1) Com_Error(ERR_DROP, "SiN map: no leafbrushes");
	for (int i = 0; i < numleafbrushes; i++) map_leafbrushes[i] = rdu16(l.data + 2 * i);
}

void LoadPlanes(const Lump &l)
{
	numplanes = count(l, SIZE_PLANE, MAX_MAP_PLANES, "planes");
	if (numplanes < 1) Com_Error(ERR_DROP, "SiN map: no planes");
	for (int i = 0; i < numplanes; i++) {
		const byte *in = l.data + i * SIZE_PLANE;
		cplane_t *out = &map_planes[i];
		int bits = 0;
		for (int j = 0; j < 3; j++) {
			out->normal[j] = rdf(in + 4 * j);
			if (out->normal[j] < 0) bits |= 1 << j;
		}
		out->dist = rdf(in + 12);
		out->type = byte(rd32(in + 16));
		out->signbits = byte(bits);
	}
}

void LoadBrushes(const Lump &l)
{
	numbrushes = count(l, SIZE_BRUSH, MAX_MAP_BRUSHES, "brushes");
	for (int i = 0; i < numbrushes; i++) {
		const byte *in = l.data + i * SIZE_BRUSH;
		map_brushes[i].firstbrushside = rd32(in);
		map_brushes[i].numsides = rd32(in + 4);
		map_brushes[i].contents = rd32(in + 8);
		map_brushes[i].checkcount = 0;
	}
}

void LoadBrushSides(const Lump &l)
{
	numbrushsides = count(l, SIZE_BRUSHSIDE, MAX_MAP_BRUSHSIDES, "brushsides");
	for (int i = 0; i < numbrushsides; i++) {
		const byte *in = l.data + i * SIZE_BRUSHSIDE;
		int plane = rdu16(in), texinfo = rd16(in + 2);
		if (plane >= numplanes) Com_Error(ERR_DROP, "Bad brushside plane");
		if (texinfo >= numtexinfo) Com_Error(ERR_DROP, "Bad brushside texinfo");
		map_brushsides[i].plane = &map_planes[plane];
		map_brushsides[i].surface = texinfo >= 0 ? &map_surfaces[texinfo] : &nullsurface;
	}
}

void LoadSubmodels(const Lump &l)
{
	numcmodels = count(l, SIZE_MODEL, MAX_MAP_MODELS, "models");
	if (numcmodels < 1) Com_Error(ERR_DROP, "SiN map: no models");
	for (int i = 0; i < numcmodels; i++) {
		const byte *in = l.data + i * SIZE_MODEL;
		cmodel_t *out = &map_cmodels[i];
		for (int j = 0; j < 3; j++) {
			/* spread the mins / maxs by a pixel */
			out->mins[j] = rdf(in + 4 * j) - 1;
			out->maxs[j] = rdf(in + 12 + 4 * j) + 1;
			out->origin[j] = rdf(in + 24 + 4 * j);
		}
		out->headnode = rd32(in + 36);
	}
}

void LoadNodes(const Lump &l)
{
	numnodes = count(l, SIZE_NODE, MAX_MAP_NODES, "nodes");
	if (numnodes < 1) Com_Error(ERR_DROP, "SiN map: no nodes");
	for (int i = 0; i < numnodes; i++) {
		const byte *in = l.data + i * SIZE_NODE;
		map_nodes[i].plane = &map_planes[rd32(in)];
		map_nodes[i].children[0] = rd32(in + 4);
		map_nodes[i].children[1] = rd32(in + 8);
	}
}

void LoadAreas(const Lump &l)
{
	numareas = count(l, SIZE_AREA, MAX_MAP_AREAS, "areas");
	for (int i = 0; i < numareas; i++) {
		const byte *in = l.data + i * SIZE_AREA;
		map_areas[i].numareaportals = rd32(in);
		map_areas[i].firstareaportal = rd32(in + 4);
		map_areas[i].floodvalid = 0;
		map_areas[i].floodnum = 0;
	}
}

void LoadAreaPortals(const Lump &l)
{
	numareaportals = count(l, SIZE_AREAPORTAL, MAX_MAP_AREAPORTALS, "areaportals");
	for (int i = 0; i < numareaportals; i++) {
		map_areaportals[i].portalnum = rd32(l.data + i * SIZE_AREAPORTAL);
		map_areaportals[i].otherarea = rd32(l.data + i * SIZE_AREAPORTAL + 4);
	}
}

void LoadVisibility(const Lump &l)
{
	numvisibility = l.length;
	if (numvisibility > MAX_MAP_VISIBILITY) Com_Error(ERR_DROP, "SiN map: visibility too large");
	memcpy(map_visibility, l.data, numvisibility);
	if (!numvisibility) map_vis->numclusters = 0;
}

} // namespace

cmodel_t *CM_LoadSinMap(const unsigned char *data, int length)
{
	if (length < 8 + 8 * HEADER_LUMPS || memcmp(data, "RBSP", 4) || rd32(data + 4) != 1)
		Com_Error(ERR_DROP, "Not a SiN RBSP v1 map");
	Lump lumps[HEADER_LUMPS];
	for (int i = 0; i < HEADER_LUMPS; i++) {
		int ofs = rd32(data + 8 + 8 * i), len = rd32(data + 12 + 8 * i);
		if (ofs < 0 || len < 0 || ofs > length || len > length - ofs) Com_Error(ERR_DROP, "SiN map: bad lump %d", i);
		lumps[i] = {data + ofs, len};
	}
	numplanes = numnodes = numleafs = numcmodels = numvisibility = 0;
	cmod_base = const_cast<byte *>(data);
	LoadSurfaces(lumps[LUMP_TEXINFO]);
	LoadLeafs(lumps[LUMP_LEAFS]);
	LoadLeafBrushes(lumps[LUMP_LEAFBRUSHES]);
	LoadPlanes(lumps[LUMP_PLANES]);
	LoadBrushes(lumps[LUMP_BRUSHES]);
	LoadBrushSides(lumps[LUMP_BRUSHSIDES]);
	LoadSubmodels(lumps[LUMP_MODELS]);
	LoadNodes(lumps[LUMP_NODES]);
	LoadAreas(lumps[LUMP_AREAS]);
	LoadAreaPortals(lumps[LUMP_AREAPORTALS]);
	LoadVisibility(lumps[LUMP_VISIBILITY]);
	cmod_base = nullptr;
	CM_InitBoxHull();
	memset(portalopen, 0, sizeof(portalopen));
	FloodAreaConnections();
	return &map_cmodels[0];
}

cmodel_t *CM_InlineModel(const char *name)
{
	if (!name || name[0] != '*') Com_Error(ERR_DROP, "CM_InlineModel: bad name");
	int num = int(strtol(name + 1, nullptr, 10));
	if (num < 1 || num >= numcmodels) Com_Error(ERR_DROP, "CM_InlineModel: bad number");
	return &map_cmodels[num];
}

int CM_NumSurfaces() { return int(map_surfaces.size()); }
csurface_t *CM_Surfaces() { return map_surfaces.empty() ? nullptr : map_surfaces.data(); }

/* SiN: a box hull whose contents come from the entity (see World_BoxContents). */
int CM_HeadnodeForBoxContents(vec3_t mins, vec3_t maxs, int contents)
{
	box_brush->contents = contents;
	box_leaf->contents = contents;
	return CM_HeadnodeForBox(mins, maxs);
}
