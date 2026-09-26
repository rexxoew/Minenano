/* Lean interleaved A/B for section-entry vertical: OFF vs ON.
 * Usage: secent_bench atlas csv res scene [stats0/1] [preset] [allow_diff]
 *   preset: far (default: budget 240/96, section skip ON),
 *           short (budget 18/9, section skip OFF = shipping SHORT),
 *           normal (budget 30/15, section skip OFF = shipping NORMAL).
 *   In short/normal the ON arm forces entry ON diagnostically (shipping keeps
 *   it OFF via preset); pixel diffs there are budget-reach effects, reported
 *   not failed when allow_diff=1. */
#include "fbdev.h"
#include "game.h"
#include "lod.h"
#include "preview_scenes.h"
#include "voxel_renderer.h"
#include "world.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
static unsigned long long now_ns(void){static LARGE_INTEGER f;LARGE_INTEGER c;
 if(!f.QuadPart&&!QueryPerformanceFrequency(&f))return 0;
 if(!QueryPerformanceCounter(&c))return 0;
 return (unsigned long long)((double)c.QuadPart*1e9/(double)f.QuadPart);}
#else
#include <time.h>
static unsigned long long now_ns(void){struct timespec v;
 if(clock_gettime(CLOCK_MONOTONIC,&v))return 0;
 return (unsigned long long)v.tv_sec*1000000000ull+(unsigned long long)v.tv_nsec;}
#endif
static int cmpu64(const void*a,const void*b){unsigned long long l=*(unsigned long long*)a,r=*(unsigned long long*)b;
 return l<r?-1:l>r?1:0;}
static void recenter(Game*g){world_request_window(g->world,((int)g->x)>>4,((int)g->z)>>4);
 for(int i=0;i<300000;++i){WorldStepResult r=game_world_stream_step(g);
  if(r==WORLD_STEP_READY||r==WORLD_STEP_ERROR)break;}
 if(g->lod){lod_request_window(g->lod,(int)g->x,(int)g->z);
  for(int i=0;i<100000;++i)if(!lod_stream_step(g->lod))break;}}
#define PAIRS 64
#define WARMUP 6
int main(int argc,char**argv){
 if(argc<2)return 2;
 const char*csv=argc>2?argv[2]:"build/secent-bench.csv";
 const int res=argc>3?atoi(argv[3]):240;
 const char*only=argc>4?argv[4]:"all";
 const int stats=argc>5?atoi(argv[5]):0;
 const char*preset=argc>6?argv[6]:"far";
 const int allow_diff=argc>7?atoi(argv[7]):0;
 if(!voxel_renderer_load_atlas(argv[1]))return 3;
 static const char*scenes[]={"down","sky","flat","low","far","high","water","seam","region","worldgen","border","descending"};
 Game game;memset(&game,0,sizeof(game));
 if(!game_init(&game,0x51ed2701u))return 7;
 game.day_phase=0.35f;game.settings.render_dist=2;
 voxel_renderer_set_size(res,res);
 Fbdev fb={0};fb.width=voxel_renderer_width();fb.height=voxel_renderer_height();
 size_t count=(size_t)fb.width*fb.height;
 fb.pixels=calloc(count,sizeof(uint32_t));
 uint32_t*fa=malloc(count*sizeof(uint32_t));
 unsigned long long*ta=malloc(PAIRS*sizeof(*ta)),*tb=malloc(PAIRS*sizeof(*tb));
 FILE*f=fopen(csv,"w");
 if(!fb.pixels||!fa||!ta||!tb||!f)return 4;
 fputs("scene,pairs,med_a,med_b,delta,pct,mean_a,mean_b,p95_a,p95_b,min_a,min_b,max_a,max_b,stdev_a,stdev_b,px,cells_a,cells_b,entries,skips,fb,saved,cast_a,cast_b\n",f);
 int psteps=240; float pfog=96.0f; int pskip=1; int prd=2;
 if(strcmp(preset,"short")==0){psteps=18;pfog=9.0f;pskip=0;prd=0;}
 else if(strcmp(preset,"normal")==0){psteps=30;pfog=15.0f;pskip=0;prd=1;}
 game.settings.render_dist=prd;
 voxel_renderer_set_ray_budget(psteps,pfog,pfog);
 voxel_renderer_set_section_skip(pskip);voxel_renderer_set_lod1_section_skip(1);
 voxel_renderer_set_lod_enabled(1);voxel_renderer_set_hud_enabled(0);
 voxel_renderer_set_vertical_skip(0);
 voxel_renderer_set_lod_stats(stats);
 printf("bench stats=%d preset=%s budget=%d fog=%.1f skip=%d\n",stats,preset,psteps,(double)pfog,pskip);
 for(int si=0;si<12;++si){const char*sc=scenes[si];
  if(strcmp(only,"all")&&strcmp(only,sc))continue;
  if(!preview_setup_scene(&game,sc))return 8;
  recenter(&game);
  long long pxd=0;double ca=0,cb=0,en=0,sk=0,fbk=0,sv=0,csta=0,cstb=0;
  for(int i=0;i<PAIRS+WARMUP;++i){int m=i>=WARMUP;LodStats s;unsigned long long t0,t1;
   voxel_renderer_set_section_entry_vertical(0);
   voxel_renderer_reset_lod_stats();t0=now_ns();voxel_renderer_draw(&fb,&game);t1=now_ns();
   unsigned long long na=t1>t0?t1-t0:1;voxel_renderer_get_lod_stats(&s);
   if(m){ca+=(double)s.cells[0];csta+=(double)s.ns_cast/1e6;}
   memcpy(fa,fb.pixels,count*sizeof(uint32_t));
   voxel_renderer_set_section_entry_vertical(1);
   voxel_renderer_reset_lod_stats();t0=now_ns();voxel_renderer_draw(&fb,&game);t1=now_ns();
   unsigned long long nb=t1>t0?t1-t0:1;voxel_renderer_get_lod_stats(&s);
   if(m){cb+=(double)s.cells[0];en+=(double)s.section_entries;sk+=(double)s.vertical_skips;
    fbk+=(double)s.entry_fallbacks;sv+=(double)s.entry_cells_saved;cstb+=(double)s.ns_cast/1e6;}
   for(size_t p=0;p<count;++p)if(fa[p]!=fb.pixels[p])++pxd;
   if(!m)continue;ta[i-WARMUP]=na;tb[i-WARMUP]=nb;}
  voxel_renderer_set_section_entry_vertical(0);
  qsort(ta,PAIRS,sizeof(*ta),cmpu64);qsort(tb,PAIRS,sizeof(*tb),cmpu64);
  double meana=0,meanb=0;for(int i=0;i<PAIRS;++i){meana+=(double)ta[i];meanb+=(double)tb[i];}
  meana/=((double)PAIRS*1e6);meanb/=((double)PAIRS*1e6);
  double meda=(double)ta[PAIRS/2]/1e6,medb=(double)tb[PAIRS/2]/1e6;
  int p95i=(int)((double)(PAIRS-1)*0.95+0.5);
  double p95a=(double)ta[p95i]/1e6,p95b=(double)tb[p95i]/1e6;
  double mina=(double)ta[0]/1e6,minb=(double)tb[0]/1e6;
  double maxa=(double)ta[PAIRS-1]/1e6,maxb=(double)tb[PAIRS-1]/1e6;
  double va=0,vb=0;for(int i=0;i<PAIRS;++i){double da=(double)ta[i]/1e6-meana;va+=da*da;
   double db=(double)tb[i]/1e6-meanb;vb+=db*db;}
  va=sqrt(va/(double)PAIRS);vb=sqrt(vb/(double)PAIRS);
  double d=medb-meda,pct=meda>0?100*d/meda:0,n=(double)PAIRS;
  fprintf(f,"%s,%d,%.4f,%.4f,%.4f,%.2f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%lld,%.0f,%.0f,%.0f,%.0f,%.0f,%.0f,%.4f,%.4f\n",
   sc,PAIRS,meda,medb,d,pct,meana,meanb,p95a,p95b,mina,minb,maxa,maxb,va,vb,pxd,ca/n,cb/n,en/n,sk/n,fbk/n,sv/n,csta/n,cstb/n);
  printf("%-11s A %7.3f B %7.3f d %+7.3f (%+5.1f%%) mean %7.3f/%7.3f p95 %7.3f/%7.3f min %7.3f/%7.3f max %7.3f/%7.3f sd %.3f/%.3f px %lld cells %.0f->%.0f ent %.0f sk %.0f sv %.0f cast %.3f->%.3f\n",
   sc,meda,medb,d,pct,meana,meanb,p95a,p95b,mina,minb,maxa,maxb,va,vb,pxd,ca/n,cb/n,en/n,sk/n,sv/n,csta/n,cstb/n);
  if(pxd && !allow_diff){fclose(f);return 1;}}
 fclose(f);free(fa);free(ta);free(tb);free(fb.pixels);game_free(&game);
 voxel_renderer_shutdown();puts("bench ok");return 0;}
