// Entity links and entity-aware collision (see world.cpp).
#pragma once
#include "engine.h"
#include "cmodel.h"

void World_SetWorldModel(cmodel_t *model);
cmodel_t *World_ModelForIndex(int modelindex); // inline brush model for a model index, or NULL
int World_BoxContents(const edict_t *ent);

void SV_ClearWorld(void);
void SV_LinkEdict(edict_t *ent);
void SV_UnlinkEdict(edict_t *ent);
int SV_AreaEdicts(const vec3_t mins, const vec3_t maxs, edict_t **list, int maxcount, int areatype);
int SV_PointContents(const vec3_t p);
trace_t SV_Trace(const vec3_t start, const vec3_t mins, const vec3_t maxs, const vec3_t end, const edict_t *passedict, int contentmask);
