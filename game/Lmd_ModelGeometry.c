#include "g_local.h"
#include "../qcommon/qfiles.h"
#include "Lmd_ModelPrediction.h"
#include <stdlib.h>

// Sample the top of the transformed first frame once at spawn. Use a fixed
// work budget even for a malformed mesh with many overlapping triangles.
#define GRID 64
typedef struct {
    float z[GRID][GRID];
    int budget;
} roof_t;

static int GridIndex(float x) {
    return x <= 0 ? 0 : x >= GRID ? GRID - 1 : (int)x;
}

static qboolean SampleTriangle(roof_t *roof, const vec3_t a, const vec3_t b, const vec3_t c) {
    float bx = b[0]-a[0], by = b[1]-a[1], cx = c[0]-a[0], cy = c[1]-a[1];
    float det = bx*cy - by*cx;
    int x, y, x0, x1, y0, y1;
    if (fabsf(det) < 0.00001f) return qtrue;
    x0 = GridIndex(fminf(a[0], fminf(b[0], c[0])));
    x1 = GridIndex(fmaxf(a[0], fmaxf(b[0], c[0])));
    y0 = GridIndex(fminf(a[1], fminf(b[1], c[1])));
    y1 = GridIndex(fmaxf(a[1], fmaxf(b[1], c[1])));
    roof->budget -= (x1-x0+1)*(y1-y0+1);
    if (roof->budget < 0) return qfalse;
    for (y=y0; y<=y1; ++y) {
        for (x=x0; x<=x1; ++x) {
            float dx=x+0.5f-a[0], dy=y+0.5f-a[1];
            float u=(dx*cy-dy*cx)/det, v=(dy*bx-dx*by)/det;
            if (u >= -0.00001f && v >= -0.00001f && u+v <= 1.00001f) {
                float z=a[2]+u*(b[2]-a[2])+v*(c[2]-a[2]);
                if (z > roof->z[y][x]) roof->z[y][x]=z;
            }
        }
    }
    return qtrue;
}

static qboolean SampleModel(const byte *data, int bytes, const gentity_t *e, roof_t *roof) {
    const md3Header_t *h = (const md3Header_t *)data;
    vec3_t axis[3], vertices[MD3_MAX_VERTS], span;
    int offset, i, j, k;
    if (bytes < (int)sizeof(*h) || h->ident != MD3_IDENT || h->version != MD3_VERSION ||
        h->numFrames != 1 || h->numSurfaces < 1 || h->numSurfaces > (MD3_MAX_SURFACES) ||
        h->ofsEnd < (int)sizeof(*h) || h->ofsEnd > bytes || h->ofsSurfaces < (int)sizeof(*h)) return qfalse;
    VectorSubtract(e->r.maxs, e->r.mins, span);
    if (!(span[0] >= 2 && span[1] >= 2 && span[2] >= 2)) return qfalse;
    AnglesToAxis(e->s.angles, axis);
    offset = h->ofsSurfaces;
    for (i=0; i<h->numSurfaces; ++i) {
        const md3Surface_t *s;
        const md3XyzNormal_t *v;
        const md3Triangle_t *t;
        if ((offset & 3) || offset > h->ofsEnd - (int)sizeof(*s)) return qfalse;
        s = (const md3Surface_t *)(data+offset);
        if (s->ident != MD3_IDENT || s->numFrames != 1 ||
            s->ofsEnd < (int)sizeof(*s) || s->ofsEnd > h->ofsEnd-offset ||
            s->numVerts < 0 || s->numVerts > MD3_MAX_VERTS ||
            s->numTriangles < 0 || s->numTriangles > MD3_MAX_TRIANGLES ||
            s->ofsXyzNormals < (int)sizeof(*s) || (s->ofsXyzNormals & 1) ||
            s->ofsTriangles < (int)sizeof(*s) || (s->ofsTriangles & 3) ||
            s->ofsXyzNormals > s->ofsEnd - s->numVerts*(int)sizeof(*v) ||
            s->ofsTriangles > s->ofsEnd - s->numTriangles*(int)sizeof(*t)) return qfalse;
        v = (const md3XyzNormal_t *)(data+offset+s->ofsXyzNormals);
        t = (const md3Triangle_t *)(data+offset+s->ofsTriangles);
        for (j=0; j<s->numVerts; ++j) {
            vec3_t p;
            VectorClear(p);
            for (k=0; k<3; ++k)
                VectorMA(p, v[j].xyz[k]*(float)MD3_XYZ_SCALE*e->modelScale[0], axis[k], p);
            for (k=0; k<3; ++k) {
                float d=p[k]-e->r.mins[k];
                if (!(d >= -2 && d <= span[k]+2)) return qfalse;
                vertices[j][k] = k == 2 ? d : d * GRID / span[k];
            }
        }
        for (j=0; j<s->numTriangles; ++j) {
            const int *idx=t[j].indexes;
            for (k=0; k<3; ++k)
                if (idx[k]<0 || idx[k]>=s->numVerts) return qfalse;
            if (!SampleTriangle(roof,vertices[idx[0]],vertices[idx[1]],vertices[idx[2]]))
                return qfalse;
        }
        offset += s->ofsEnd;
    }
    return qtrue;
}

// Merge adjacent rows with equal raised spans. Try both orientations to
// fit the protocol budget. Do not silently drop any part of a stepped top.
static int RaisedBands(const roof_t *roof, const vec3_t mins, const vec3_t maxs,
                       float base, int axis, int rows, predictionTile_t *out, int used) {
    int row, col, start=0, left=GRID, right=-1, other=1-axis;
    for (row=0; row<=GRID; row+=rows) {
        int l=GRID, r=-1;
        if (row<GRID) {
            for (int y=row; y<row+rows; ++y) {
                for (col=0; col<GRID; ++col) {
                    float h = axis ? roof->z[y][col] : roof->z[col][y];
                    if (h <= base+1) continue;
                    if (col<l) l=col;
                    if (col>r) r=col;
                }
            }
        }
        // Adjacent samples along a slightly tapered edge can differ by one
        // cell. Merge them instead of wasting a row of boxes on that sliver.
        if (l==left && r==right) continue;
        if (r>=l && right>=left && abs(l-left)<=1 && abs(r-right)<=1) {
            if (l<left) left=l;
            if (r>right) right=r;
            continue;
        }
        if (right>=left) {
            vec3_t lo, hi;
            predictionTile_t part[PRED_TILES];
            int n, shortAxis;
            lo[axis]=roundf(mins[axis]+start*(maxs[axis]-mins[axis])/GRID);
            hi[axis]=roundf(mins[axis]+row*(maxs[axis]-mins[axis])/GRID);
            lo[other]=roundf(mins[other]+left*(maxs[other]-mins[other])/GRID);
            hi[other]=roundf(mins[other]+(right+1)*(maxs[other]-mins[other])/GRID);
            lo[2]=mins[2]+base;
            hi[2]=maxs[2];
            shortAxis = hi[0]-lo[0] < hi[1]-lo[1] ? 0 : 1;
            if ((int)(hi[shortAxis]-lo[shortAxis]) & 1) {
                if (hi[shortAxis] < maxs[shortAxis]) hi[shortAxis]++;
                else if (lo[shortAxis] > mins[shortAxis]) lo[shortAxis]--;
            }
            // Near-square bands can fit one tile by extending the shorter
            // side by at most one sample on either edge, inside the prop.
            int longAxis=1-shortAxis;
            float side=2*ceilf((hi[longAxis]-lo[longAxis])*0.5f);
            float extra=side-(hi[shortAxis]-lo[shortAxis]);
            if (extra>0 && extra<=2*(maxs[shortAxis]-mins[shortAxis])/GRID &&
                side<=maxs[0]-mins[0] && side<=maxs[1]-mins[1]) {
                for (int j=0;j<2;j++) {
                    float mid=(lo[j]+hi[j])*0.5f;
                    lo[j]=fmaxf(mins[j],fminf(maxs[j]-side,mid-side*0.5f));
                    hi[j]=lo[j]+side;
                }
            }
            n=Lmd_ModelTiles(lo,hi,part);
            if (!n || used+n>PRED_TILES) return 0;
            memcpy(out+used, part, n*sizeof(*part));
            used+=n;
        }
        left=l; right=r; start=row;
    }
    return used;
}

static int BuildRoof(const roof_t *roof, const vec3_t mins, const vec3_t maxs,
                     predictionTile_t *out) {
    int bins[478*PRED_TILES+1]={0}, x,y,base=0,n,a,b;
    float height=maxs[2]-mins[2];
    vec3_t hi;
    predictionTile_t alt[PRED_TILES];
    if (!(height>=3 && height<=478*PRED_TILES)) return 0;
    for (y=0; y<GRID; ++y) for (x=0; x<GRID; ++x) {
        int z=(int)roundf(roof->z[y][x]);
        if (z>0 && z<height-1 && ++bins[z]>bins[base]) base=z;
    }
    // Require a substantial lower walking surface, not a few trim pixels.
    if (!base || bins[base]<GRID*GRID/20) return 0;
    VectorCopy(maxs,hi);
    hi[2]=mins[2]+base;
    n=Lmd_ModelTiles(mins,hi,out);
    if (!n || n>=PRED_TILES) return 0;
    // Coarsen only if the detailed outline exceeds the tile budget.
    // Always retain the base and never extend past the original bounds.
    for (int rows=1; rows<=GRID/2; rows*=2) {
        memcpy(alt,out,n*sizeof(*out));
        a=RaisedBands(roof,mins,maxs,(float)base,1,rows,out,n);
        b=RaisedBands(roof,mins,maxs,(float)base,0,rows,alt,n);
        if (b>n && (a<=n || b<a)) {
            memcpy(out,alt,b*sizeof(*out));
            return b;
        }
        if (a>n) return a;
    }
    return 0;
}

int Lmd_BuildModelGeometry(const gentity_t *e, const byte *data, int size, predictionTile_t *out) {
    roof_t roof={0};
    roof.budget=2000000;
    if (!SampleModel(data,size,e,&roof)) return 0;
    return BuildRoof(&roof,e->r.mins,e->r.maxs,out);
}

int Lmd_ReadModelGeometry(const gentity_t *e, predictionTile_t *out) {
    char name[MAX_QPATH];
    fileHandle_t fh=0;
    int size, count=0;
    trap_GetConfigstring(CS_MODELS+e->s.modelindex,name,sizeof(name));
    size=trap_FS_FOpenFile(name,&fh,FS_READ);
    if (!fh) return 0;
    if (size>0 && size<=8*1024*1024) {
        byte *data=calloc(1,size);
        if (data) {
            trap_FS_Read(data,size,fh);
            count=Lmd_BuildModelGeometry(e,data,size,out);
            free(data);
        }
    }
    trap_FS_FCloseFile(fh);
    return count;
}
