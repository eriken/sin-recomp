// SiN collision model: Yamagi Quake II's collision algorithms with SiN map loaders.
#pragma once
extern "C" {
#include "q_shared.h"
}
#undef min
#undef max

// cmodel_t comes from q_shared.h

cmodel_t *CM_LoadSinMap(const unsigned char *data, int length);
cmodel_t *CM_InlineModel(const char *name); // "*1", "*2", ...
int CM_NumInlineModels(void);
int CM_NumClusters(void);
int CM_NumSurfaces(void);
csurface_t *CM_Surfaces(void);

int CM_HeadnodeForBox(vec3_t mins, vec3_t maxs);
int CM_HeadnodeForBoxContents(vec3_t mins, vec3_t maxs, int contents);
int CM_PointContents(const vec3_t p, int headnode);
int CM_TransformedPointContents(const vec3_t p, int headnode, const vec3_t origin, const vec3_t angles);
trace_t CM_BoxTrace(const vec3_t start, const vec3_t end, const vec3_t mins, const vec3_t maxs, int headnode, int brushmask);
trace_t CM_TransformedBoxTrace(const vec3_t start, const vec3_t end, const vec3_t mins, const vec3_t maxs,
	int headnode, int brushmask, const vec3_t origin, const vec3_t angles);

int CM_PointLeafnum(const vec3_t p);
int CM_BoxLeafnums(vec3_t mins, vec3_t maxs, int *list, int listsize, int *topnode);
int CM_LeafContents(int leafnum);
int CM_LeafCluster(int leafnum);
int CM_LeafArea(int leafnum);
byte *CM_ClusterPVS(int cluster);
byte *CM_ClusterPHS(int cluster);
qboolean CM_HeadnodeVisible(int headnode, const byte *visbits);

void CM_SetAreaPortalState(int portalnum, qboolean open);
qboolean CM_AreasConnected(int area1, int area2);
int CM_WriteAreaBits(byte *buffer, int area);
void CM_WritePortalState(FILE *f);
void CM_ReadPortalState(FILE *f);
