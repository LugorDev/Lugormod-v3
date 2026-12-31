#pragma once
#define PRED_TILES 8
typedef struct {
    vec3_t center;
    int solid;
} predictionTile_t;

int Lmd_ModelTiles(const vec3_t mins, const vec3_t maxs, predictionTile_t *tiles);
int Lmd_BuildModelGeometry(const gentity_t *e, const byte *data, int size, predictionTile_t *out);
int Lmd_ReadModelGeometry(const gentity_t *e, predictionTile_t *out);
