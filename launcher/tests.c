#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <dirent.h>
#include "game_art.h"
#include "game_detect.h"
static void save(const Rgba *i, const char *p)
{ FILE *f = fopen(p, "wb"); fprintf(f, "P6 %d %d 255\n", i->w, i->h);
  for (int k = 0; k < i->w * i->h; k++) { unsigned char o[3]; for (int c = 0; c < 3; c++) o[c] = (i->px[k*4+c]*i->px[k*4+3] + 40*(255-i->px[k*4+3]))/255; fwrite(o,1,3,f);} fclose(f); }
int main(int c, char **v)
{
    Rgba im;
    if (!strcmp(v[1], "icon")) { int r = exe_icon(v[2], &im); printf("%d %dx%d\n", r, r ? 0 : im.w, r ? 0 : im.h); if (!r) { save(&im, v[3]); free(im.px);} }
    if (!strcmp(v[1], "png")) { int r = png_load(v[2], &im); printf("%d\n", r); if (!r) { save(&im, v[3]); free(im.px);} }
    if (!strcmp(v[1], "detect")) { Detect d; detect_game(&d, v[2], v[3]); printf("exe=%s kind=%d partial=%d bad32=%d exes=%d entries=%d\n", d.exe, d.kind, d.partial, d.bad32, d.exes, d.entries); }
    if (!strcmp(v[1], "fuzz")) {
        FILE *f = fopen(v[2], "rb"); fseek(f,0,SEEK_END); long n = ftell(f); rewind(f); uint8_t *o = malloc(n), *m = malloc(n); fread(o,1,n,f); fclose(f);
        srand(atoi(v[4])); int ok = 0, N = atoi(v[3]), ispng = o[0] == 0x89;
        for (int i = 0; i < N; i++) { long len = n; memcpy(m,o,n); int k = 1 + rand()%24; for (int j=0;j<k;j++) m[(rand()%4) ? rand()%(n<4096?n:4096) : (((long)rand()<<15)^rand())%n] = rand(); if (rand()%5==0) len = 1 + rand()%n;
            if (ispng) { if (!png_decode(m,len,&im)) { ok++; free(im.px);} }
            else { char p[64]; snprintf(p,64,"%s.fz",v[2]); f=fopen(p,"wb"); fwrite(m,1,len,f); fclose(f); if(!exe_icon(p,&im)){ok++;free(im.px);} remove(p);} 
            if (!ispng && i%4==0) { size_t w = 40 + rand()%4000; uint8_t *q = malloc(w); for(size_t j=0;j<w;j++)q[j]=rand(); q[0]=40;q[1]=q[2]=q[3]=0; q[4]=rand()%64;q[5]=q[6]=q[7]=0;q[8]=rand()%128;q[9]=q[10]=q[11]=0;q[14]=(uint8_t[]){1,4,8,24,32}[rand()%5];q[15]=0;memset(q+16,0,4);memset(q+33,0,3); if(!dib_decode(q,w,&im))free(im.px); free(q);} }
        printf("fuzz ok: %d of %d still decoded, no crash\n", ok, N); free(o); free(m); }
    return 0;
}
