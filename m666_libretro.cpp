// Minimal libretro layer on top of FCEUX + the Mapper 666 patch (GPL-2.0). Core by IDarkReaderW.
#include <string>
#include <vector>
#include <cstdarg>
#include <chrono>
#include <cmath>
#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>
#endif
#include "libretro.h"
#include "driver.h"
#include "fceu.h"
#include "state.h"
#include "emufile.h"
#include "video.h"

// ---- símbolos que FCEUX espera de su interfaz ----
int pal_emulation=0, dendy=0, eoptions=0, closeFinishedMovie=0, KillFCEUXonFrame=0;
bool paldeemphswap=false, swapDuty=false, turbo=false;

static retro_environment_t env; static retro_video_refresh_t video_cb;
static retro_audio_sample_batch_t audio_cb; static retro_input_poll_t poll_cb;
static retro_input_state_t input_cb; static retro_log_printf_t log_cb;
static uint32_t pal[256], frame[256*240], pads; static size_t state_size;

static void msg(const char *s);
extern uint8 *m666_sram; extern uint32 m666_sram_len;
extern int m666_rev34;
extern int m666_tripop, m666_dmcpop, m666_nonoisemode;
static int rate=48000; static bool stereo;
static float lp_a=1,lp_y;
static int ct=8,cb_=8,cl=0,cr=0,turbo_frames=3,aspect=0,palmode=-1,tintv=-1,huev=-1; static bool opposite; static unsigned tick;
static const char *var(const char *k){ std::string key=std::string("m666_")+k; retro_variable v={key.c_str(),0}; return env(RETRO_ENVIRONMENT_GET_VARIABLE,&v)&&v.value?v.value:""; }
static bool is(const char *k,const char *val){ return !strcmp(var(k),val); }
static int num(const char *k,int def){ const char *v=var(k); return *v?atoi(v):def; }
static uint32_t custom[256]; static int ncustom;
static void notify(const char *t){ msg(t); retro_message m={t,360}; env(RETRO_ENVIRONMENT_SET_MESSAGE,&m); }
// Supports .pal binario (64 o 512 colores) y JASC-PAL en texto (cualquier cantidad hasta 256)
static void load_custom(){
  const char *d=0; env(RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY,&d);
  FILE *f=fopen((std::string(d?d:".")+"/m666.pal").c_str(),"rb");
  if(!f){ notify("m666.pal not found in the system folder"); return; }
  static uint8 buf[8192]; size_t len=fread(buf,1,sizeof(buf)-1,f); fclose(f); buf[len]=0;
  if(len>8&&!memcmp(buf,"JASC-PAL",8)){
    strtok((char*)buf,"\r\n"); strtok(0,"\r\n"); char *l=strtok(0,"\r\n"); int want=l?atoi(l):0;
    int r,g,b; while(ncustom<want&&ncustom<256&&(l=strtok(0,"\r\n"))&&sscanf(l,"%d %d %d",&r,&g,&b)==3)
      custom[ncustom++]=((r&255)<<16)|((g&255)<<8)|(b&255);
    if(!ncustom){ notify("m666.pal: invalid text palette"); return; }
    if(ncustom!=64) return; // menos o mas de 64: se usa el color mas parecido
    for(int i=0;i<64;i++){ buf[i*3]=custom[i]>>16; buf[i*3+1]=custom[i]>>8; buf[i*3+2]=custom[i]; }
    ncustom=0; FCEUI_SetUserPalette(buf,64); return;
  }
  if(len==192||len==1536) FCEUI_SetUserPalette(buf,len/3);
  else notify("m666.pal: unknown format");
}
static uint32_t nearest(uint32_t c){
  int best=1<<30; uint32_t out=c;
  for(int i=0;i<ncustom;i++){
    int r=(int)((c>>16)&255)-(int)((custom[i]>>16)&255), g=(int)((c>>8)&255)-(int)((custom[i]>>8)&255), b=(int)(c&255)-(int)(custom[i]&255);
    int dist=2*r*r+4*g*g+3*b*b; if(dist<best){ best=dist; out=custom[i]; } }
  return out;
}
static void apply_palette(){
  int mode=is("palette","grayscale")?1:is("palette","generated NTSC")?2:is("palette","m666.pal file")?3:0;
  int t=num("tint",56), h=num("hue",72);
  if(mode==palmode&&t==tintv&&h==huev) return;
  palmode=mode; tintv=t; huev=h;
  FCEUI_SetNTSCTH(mode==2,t,h);
  FCEUI_SetUserPalette(0,0);
  ncustom=0;
  if(mode==3) load_custom();
}
static void apply_options(){
  if(is("overscan","none")) ct=cb_=cl=cr=0;
  else if(is("overscan","manual")){ ct=num("crop_top",8); cb_=num("crop_bottom",8); cl=num("crop_left",0); cr=num("crop_right",0); }
  else { ct=cb_=8; cl=cr=0; }
  aspect=is("aspect","4:3")?1:is("aspect","square pixels")?2:0;
  apply_palette();
  postrenderscanlines=num("oc_post",0); vblankscanlines=num("oc_vblank",0);
  overclock_enabled=postrenderscanlines||vblankscanlines; skip_7bit_overclocking=!is("oc_skip7","disabled");
  FCEUI_DisableSpriteLimitation(is("nosprlimit","enabled"));
  FCEUI_SetSoundVolume(num("volume",150));
  FCEUI_SetSquare1Volume(num("vol_sq1",100)*256/100); FCEUI_SetSquare2Volume(num("vol_sq2",100)*256/100);
  FCEUI_SetTriangleVolume(num("vol_tri",100)*256/100); FCEUI_SetNoiseVolume(num("vol_noise",100)*256/100);
  FCEUI_SetPCMVolume(num("vol_pcm",100)*256/100);
  static int q=-1; int nq=is("quality","low")?0:is("quality","very high")?2:1; if(nq!=q){ q=nq; FCEUI_SetSoundQuality(q); }
  { int n=num("lowpass",0); float fc=20000.0f*powf(500.0f/20000.0f,n/100.0f); lp_a=n?1.0f-expf(-6.2831853f*fc/(float)num("rate",48000)):1.0f; }
  swapDuty=is("swapduty","enabled");
  stereo=is("stereo","enabled"); m666_tripop=!is("tripop","disabled"); m666_dmcpop=!is("dmcpop","disabled");
  m666_nonoisemode=is("nonoisemode","enabled");
  { int r=num("rate",48000); if(r!=rate){ rate=r; FCEUI_Sound(rate); } }
  turbo_frames=num("turbo",3); opposite=is("opposite","enabled");
}
#define DEV_NES RETRO_DEVICE_SUBCLASS(RETRO_DEVICE_JOYPAD,0)
#define DEV_SNES RETRO_DEVICE_SUBCLASS(RETRO_DEVICE_JOYPAD,1)
static uint32 snespads[4]; static bool snesport[2],loaded;
static void apply_pad(){
  for(int p=0;p<2;p++) FCEUI_SetInput(p,snesport[p]?SI_SNES:SI_GAMEPAD,snesport[p]?(void*)snespads:(void*)&pads,0);
  static retro_input_descriptor desc[40]; int k=0;
#define D(p,id,n) desc[k++]={p,RETRO_DEVICE_JOYPAD,0,RETRO_DEVICE_ID_JOYPAD_##id,n};
  for(unsigned p=0;p<2;p++){ D(p,LEFT,"Left") D(p,UP,"Up") D(p,DOWN,"Down") D(p,RIGHT,"Right") D(p,SELECT,"Select") D(p,START,"Start")
    if(snesport[p]){ D(p,A,"SNES A") D(p,B,"SNES B (NES A)") D(p,X,"SNES X") D(p,Y,"SNES Y (NES B)") D(p,L,"SNES L") D(p,R,"SNES R") }
    else { D(p,A,"A") D(p,B,"B") D(p,X,"Turbo A") D(p,Y,"Turbo B") } }
  desc[k]={}; env(RETRO_ENVIRONMENT_SET_INPUT_DESCRIPTORS,desc);
}
static void set_av(retro_system_av_info *i){ *i={}; unsigned w=256-cl-cr, h=240-ct-cb_;
  float a=aspect==1?4.0f/3.0f:aspect==2?(float)w/h:(w*8.0f/7)/h;
  i->geometry={w,h,256,240,a}; i->timing={60.0988,(double)rate}; }
static void msg(const char *s){ if(log_cb) log_cb(RETRO_LOG_INFO,"%s\n",s); }
void FCEUD_PrintError(const char *s){ msg(s); }
void FCEUD_Message(const char *s){ msg(s); }
void FCEUD_SetPalette(uint8 i,uint8 r,uint8 g,uint8 b){ pal[i]=(r<<16)|(g<<8)|b; }
void FCEUD_GetPalette(uint8 i,uint8 *r,uint8 *g,uint8 *b){ *r=pal[i]>>16; *g=pal[i]>>8; *b=pal[i]; }
FILE *FCEUD_UTF8fopen(const char *f,const char *m){ return fopen(f,m); }
EMUFILE_FILE* FCEUD_UTF8_fstream(const char *f,const char *m){ return new EMUFILE_FILE(f,m); }
FCEUFILE* FCEUD_OpenArchiveIndex(ArchiveScanRecord&,std::string&,int,int*){ return 0; }
FCEUFILE* FCEUD_OpenArchive(ArchiveScanRecord&,std::string&,std::string*,int*){ return 0; }
ArchiveScanRecord FCEUD_ScanArchive(std::string){ return ArchiveScanRecord(); }
const char *FCEUD_GetCompilerString(){ return "m666-libretro"; }
uint64 FCEUD_GetTime(){ return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
uint64 FCEUD_GetTimeFreq(){ return 1000000; }
bool fceu_file_exists(const char *p){ struct stat s; return stat(p,&s)==0; }
void FCEUD_AviRecordTo(){} void FCEUD_AviStop(){} void FCEUD_DebugBreakpoint(int){} void FCEUD_FlushTrace(){}
void FCEUD_HideMenuToggle(){} void FCEUD_LoadStateFrom(){} void FCEUD_SaveStateAs(){}
void FCEUD_MovieRecordTo(){} void FCEUD_MovieReplayFrom(){} void FCEUD_NetplayText(uint8*){} void FCEUD_NetworkClose(){}
bool FCEUD_PauseAfterPlayback(){ return false; } int FCEUD_RecvData(void*,uint32){ return 0; } int FCEUD_SendData(void*,uint32){ return 0; }
void FCEUD_SetEmulationSpeed(int){} void FCEUD_SetInput(bool,bool,ESI,ESI,ESIFC){} bool FCEUD_ShouldDrawInputAids(){ return false; }
int FCEUD_ShowStatusIcon(){ return 0; } void FCEUD_SoundToggle(){} void FCEUD_SoundVolumeAdjust(int){}
void FCEUD_ToggleStatusIcon(){} void FCEUD_TurboOff(){} void FCEUD_TurboOn(){} void FCEUD_TurboToggle(){} void FCEUD_VideoChanged(){}
bool FCEUI_AviDisableMovieMessages(){ return true; } bool FCEUI_AviEnableHUDrecording(){ return false; } bool FCEUI_AviIsRecording(){ return false; }
void FCEUI_AviVideoUpdate(const unsigned char*){} void FCEUI_UseInputPreset(int){}
unsigned int *GetKeyboard(){ static unsigned int k[256]; return k; }
void GetMouseData(uint32 (&d)[3]){ d[0]=d[1]=d[2]=0; }
void RefreshThrottleFPS(){}
u32 ModernDeemphColorMap(const u8* src,const u8*,int){ return pal[*src]; }

// ---- API libretro ----
static void set_options(retro_environment_t cb){
  static retro_core_option_v2_category cats[]={{"system","System","Overclocking."},{"video","Video","Overscan, aspect ratio, palette."},
    {"audio","Audio","Quality, mixer and filters."},{"input","Input","Turbo and directions."},{0,0,0}};
  static retro_core_option_v2_definition defs[]={
  {"m666_overscan","Overscan crop",0,0,0,"video",{{"auto",0},{"manual",0},{"none",0},{0,0}},"auto"},
  {"m666_crop_top","Manual crop: top (px)",0,0,0,"video",{{"8",0},{"0",0},{"1",0},{"2",0},{"3",0},{"4",0},{"5",0},{"6",0},{"7",0},{"9",0},{"10",0},{"11",0},{"12",0},{"13",0},{"14",0},{"15",0},{"16",0},{"20",0},{"24",0},{0,0}},"8"},
  {"m666_crop_bottom","Manual crop: bottom (px)",0,0,0,"video",{{"8",0},{"0",0},{"1",0},{"2",0},{"3",0},{"4",0},{"5",0},{"6",0},{"7",0},{"9",0},{"10",0},{"11",0},{"12",0},{"13",0},{"14",0},{"15",0},{"16",0},{"20",0},{"24",0},{0,0}},"8"},
  {"m666_crop_left","Manual crop: left (px)",0,0,0,"video",{{"0",0},{"1",0},{"2",0},{"3",0},{"4",0},{"5",0},{"6",0},{"7",0},{"8",0},{"9",0},{"10",0},{"11",0},{"12",0},{"13",0},{"14",0},{"15",0},{"16",0},{"20",0},{"24",0},{0,0}},"0"},
  {"m666_crop_right","Manual crop: right (px)",0,0,0,"video",{{"0",0},{"1",0},{"2",0},{"3",0},{"4",0},{"5",0},{"6",0},{"7",0},{"8",0},{"9",0},{"10",0},{"11",0},{"12",0},{"13",0},{"14",0},{"15",0},{"16",0},{"20",0},{"24",0},{0,0}},"0"},
  {"m666_aspect","Aspect ratio",0,0,0,"video",{{"8:7 PAR",0},{"4:3",0},{"square pixels",0},{0,0}},"8:7 PAR"},
  {"m666_palette","Color palette",0,0,0,"video",{{"default",0},{"grayscale",0},{"generated NTSC",0},{"m666.pal file",0},{0,0}},"default"},
  {"m666_tint","Generated NTSC: tint",0,0,0,"video",{{"56",0},{"0",0},{"16",0},{"32",0},{"48",0},{"64",0},{"80",0},{"96",0},{"112",0},{"128",0},{0,0}},"56"},
  {"m666_hue","Generated NTSC: hue",0,0,0,"video",{{"72",0},{"0",0},{"16",0},{"32",0},{"48",0},{"64",0},{"80",0},{"96",0},{"112",0},{"128",0},{0,0}},"72"},
  {"m666_nosprlimit","Remove sprite limit",0,0,0,"video",{{"disabled",0},{"enabled",0},{0,0}},"disabled"},
  {"m666_revision","Mapper 666 revision (close content to apply)",0,0,0,"system",{{"3.3",0},{"3.4",0},{0,0}},"3.3"},
  {"m666_oc_post","Overclock: post-render lines",0,0,0,"system",{{"0",0},{"50",0},{"100",0},{"150",0},{"200",0},{"250",0},{"300",0},{0,0}},"0"},
  {"m666_oc_vblank","Overclock: vblank lines",0,0,0,"system",{{"0",0},{"50",0},{"100",0},{"150",0},{"200",0},{"250",0},{0,0}},"0"},
  {"m666_oc_skip7","Overclock: skip 7-bit samples",0,0,0,"system",{{"enabled",0},{"disabled",0},{0,0}},"enabled"},
#ifdef __PS3__
  {"m666_quality","Audio quality (restart not needed)",0,0,0,"audio",{{"low",0},{"high",0},{"very high",0},{0,0}},"low"},
#else
  {"m666_quality","Audio quality (restart not needed)",0,0,0,"audio",{{"very high",0},{"high",0},{"low",0},{0,0}},"very high"},
#endif
  {"m666_volume","Master volume",0,0,0,"audio",{{"150",0},{"0",0},{"25",0},{"50",0},{"75",0},{"100",0},{"125",0},{"175",0},{"200",0},{"250",0},{0,0}},"150"},
  {"m666_vol_sq1","Pulse 1 volume (%)",0,0,0,"audio",{{"100",0},{"90",0},{"80",0},{"70",0},{"60",0},{"50",0},{"40",0},{"30",0},{"20",0},{"10",0},{"0",0},{0,0}},"100"},
  {"m666_vol_sq2","Pulse 2 volume (%)",0,0,0,"audio",{{"100",0},{"90",0},{"80",0},{"70",0},{"60",0},{"50",0},{"40",0},{"30",0},{"20",0},{"10",0},{"0",0},{0,0}},"100"},
  {"m666_vol_tri","Triangle volume (%)",0,0,0,"audio",{{"100",0},{"90",0},{"80",0},{"70",0},{"60",0},{"50",0},{"40",0},{"30",0},{"20",0},{"10",0},{"0",0},{0,0}},"100"},
  {"m666_vol_noise","Noise volume (%)",0,0,0,"audio",{{"100",0},{"90",0},{"80",0},{"70",0},{"60",0},{"50",0},{"40",0},{"30",0},{"20",0},{"10",0},{"0",0},{0,0}},"100"},
  {"m666_vol_pcm","DMC/PCM volume (%)",0,0,0,"audio",{{"100",0},{"90",0},{"80",0},{"70",0},{"60",0},{"50",0},{"40",0},{"30",0},{"20",0},{"10",0},{"0",0},{0,0}},"100"},
  {"m666_lowpass","Low-pass filter strength",0,0,0,"audio",{{"0",0},{"1",0},{"2",0},{"3",0},{"4",0},{"5",0},{"6",0},{"7",0},{"8",0},{"9",0},{"10",0},{"11",0},{"12",0},{"13",0},{"14",0},{"15",0},{"16",0},{"17",0},{"18",0},{"19",0},{"20",0},{"21",0},{"22",0},{"23",0},{"24",0},{"25",0},{"26",0},{"27",0},{"28",0},{"29",0},{"30",0},{"31",0},{"32",0},{"33",0},{"34",0},{"35",0},{"36",0},{"37",0},{"38",0},{"39",0},{"40",0},{"41",0},{"42",0},{"43",0},{"44",0},{"45",0},{"46",0},{"47",0},{"48",0},{"49",0},{"50",0},{"51",0},{"52",0},{"53",0},{"54",0},{"55",0},{"56",0},{"57",0},{"58",0},{"59",0},{"60",0},{"61",0},{"62",0},{"63",0},{"64",0},{"65",0},{"66",0},{"67",0},{"68",0},{"69",0},{"70",0},{"71",0},{"72",0},{"73",0},{"74",0},{"75",0},{"76",0},{"77",0},{"78",0},{"79",0},{"80",0},{"81",0},{"82",0},{"83",0},{"84",0},{"85",0},{"86",0},{"87",0},{"88",0},{"89",0},{"90",0},{"91",0},{"92",0},{"93",0},{"94",0},{"95",0},{"96",0},{"97",0},{"98",0},{"99",0},{"100",0},{0,0}},"0"},
  {"m666_stereo","Simulated stereo",0,0,0,"audio",{{"disabled",0},{"enabled",0},{0,0}},"disabled"},
  {"m666_tripop","Reduce triangle popping",0,0,0,"audio",{{"enabled",0},{"disabled",0},{0,0}},"enabled"},
  {"m666_dmcpop","Reduce DMC popping",0,0,0,"audio",{{"enabled",0},{"disabled",0},{0,0}},"enabled"},
  {"m666_nonoisemode","Disable short noise mode",0,0,0,"audio",{{"disabled",0},{"enabled",0},{0,0}},"disabled"},
  {"m666_swapduty","Swap pulse duty cycles",0,0,0,"audio",{{"disabled",0},{"enabled",0},{0,0}},"disabled"},
  {"m666_rate","Sample rate",0,0,0,"audio",{{"48000",0},{"44100",0},{"96000",0},{0,0}},"48000"},
  {"m666_turbo","Turbo speed (frames)",0,0,0,"input",{{"3",0},{"1",0},{"2",0},{"4",0},{"5",0},{"6",0},{"8",0},{0,0}},"3"},
  {"m666_opposite","Allow opposite directions",0,0,0,"input",{{"disabled",0},{"enabled",0},{0,0}},"disabled"},
  {0,0,0,0,0,0,{{0,0}},0}};
  static retro_core_options_v2 v2={cats,defs};
  unsigned ver=0;
  if(cb(RETRO_ENVIRONMENT_GET_CORE_OPTIONS_VERSION,&ver)&&ver>=2){ cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_V2,&v2); return; }
  static const retro_variable vars[]={
  {"m666_overscan","Overscan crop; auto|manual|none"},
  {"m666_crop_top","Manual crop: top (px); 8|0|1|2|3|4|5|6|7|9|10|11|12|13|14|15|16|20|24"},
  {"m666_crop_bottom","Manual crop: bottom (px); 8|0|1|2|3|4|5|6|7|9|10|11|12|13|14|15|16|20|24"},
  {"m666_crop_left","Manual crop: left (px); 0|1|2|3|4|5|6|7|8|9|10|11|12|13|14|15|16|20|24"},
  {"m666_crop_right","Manual crop: right (px); 0|1|2|3|4|5|6|7|8|9|10|11|12|13|14|15|16|20|24"},
  {"m666_aspect","Aspect ratio; 8:7 PAR|4:3|square pixels"},
  {"m666_palette","Color palette; default|grayscale|generated NTSC|m666.pal file"},
  {"m666_tint","Generated NTSC: tint; 56|0|16|32|48|64|80|96|112|128"},
  {"m666_hue","Generated NTSC: hue; 72|0|16|32|48|64|80|96|112|128"},
  {"m666_nosprlimit","Remove sprite limit; disabled|enabled"},
  {"m666_revision","Mapper 666 revision (close content to apply); 3.3|3.4"},
  {"m666_oc_post","Overclock: post-render lines; 0|50|100|150|200|250|300"},
  {"m666_oc_vblank","Overclock: vblank lines; 0|50|100|150|200|250"},
  {"m666_oc_skip7","Overclock: skip 7-bit samples; enabled|disabled"},
#ifdef __PS3__
  {"m666_quality","Audio quality (restart not needed); low|high|very high"},
#else
  {"m666_quality","Audio quality (restart not needed); very high|high|low"},
#endif
  {"m666_volume","Master volume; 150|0|25|50|75|100|125|175|200|250"},
  {"m666_vol_sq1","Pulse 1 volume (%); 100|90|80|70|60|50|40|30|20|10|0"},
  {"m666_vol_sq2","Pulse 2 volume (%); 100|90|80|70|60|50|40|30|20|10|0"},
  {"m666_vol_tri","Triangle volume (%); 100|90|80|70|60|50|40|30|20|10|0"},
  {"m666_vol_noise","Noise volume (%); 100|90|80|70|60|50|40|30|20|10|0"},
  {"m666_vol_pcm","DMC/PCM volume (%); 100|90|80|70|60|50|40|30|20|10|0"},
  {"m666_lowpass","Low-pass filter strength; 0|1|2|3|4|5|6|7|8|9|10|11|12|13|14|15|16|17|18|19|20|21|22|23|24|25|26|27|28|29|30|31|32|33|34|35|36|37|38|39|40|41|42|43|44|45|46|47|48|49|50|51|52|53|54|55|56|57|58|59|60|61|62|63|64|65|66|67|68|69|70|71|72|73|74|75|76|77|78|79|80|81|82|83|84|85|86|87|88|89|90|91|92|93|94|95|96|97|98|99|100"},
  {"m666_stereo","Simulated stereo; disabled|enabled"},
  {"m666_tripop","Reduce triangle popping; enabled|disabled"},
  {"m666_dmcpop","Reduce DMC popping; enabled|disabled"},
  {"m666_nonoisemode","Disable short noise mode; disabled|enabled"},
  {"m666_swapduty","Swap pulse duty cycles; disabled|enabled"},
  {"m666_rate","Sample rate; 48000|44100|96000"},
  {"m666_turbo","Turbo speed (frames); 3|1|2|4|5|6|8"},
  {"m666_opposite","Allow opposite directions; disabled|enabled"},
  {0,0}};
  cb(RETRO_ENVIRONMENT_SET_VARIABLES,(void*)vars);
}
RETRO_API void retro_set_environment(retro_environment_t cb){ env=cb; retro_log_callback l; if(cb(RETRO_ENVIRONMENT_GET_LOG_INTERFACE,&l)) log_cb=l.log;
  set_options(cb);
  static const retro_controller_description pad[]={{"NES controller",DEV_NES},{"SNES controller",DEV_SNES}};
  #ifdef __PS3__
  static const retro_controller_info ports[]={{pad,2},{0,0}};
#else
  static const retro_controller_info ports[]={{pad,2},{pad,2},{0,0}};
#endif
  cb(RETRO_ENVIRONMENT_SET_CONTROLLER_INFO,(void*)ports);
}
RETRO_API void retro_set_video_refresh(retro_video_refresh_t c){ video_cb=c; }
RETRO_API void retro_set_audio_sample(retro_audio_sample_t){}
RETRO_API void retro_set_audio_sample_batch(retro_audio_sample_batch_t c){ audio_cb=c; }
RETRO_API void retro_set_input_poll(retro_input_poll_t c){ poll_cb=c; }
RETRO_API void retro_set_input_state(retro_input_state_t c){ input_cb=c; }
RETRO_API unsigned retro_api_version(){ return RETRO_API_VERSION; }
RETRO_API void retro_get_system_info(retro_system_info *i){ *i={}; i->library_name="FCEUX Mapper 666"; i->library_version="1.2"; i->valid_extensions="nes"; i->need_fullpath=true; }
RETRO_API void retro_get_system_av_info(retro_system_av_info *i){ set_av(i); }
RETRO_API void retro_init(){}
RETRO_API void retro_deinit(){}
RETRO_API void retro_set_controller_port_device(unsigned p,unsigned d){ if(p<2){ 
#ifdef __PS3__
  snesport[p]=(d!=DEV_NES);
#else
  snesport[p]=(d==DEV_SNES);
#endif
  if(loaded) apply_pad(); } }

RETRO_API bool retro_load_game(const retro_game_info *g){
  if(!g||!g->path) return false;
  retro_pixel_format f=RETRO_PIXEL_FORMAT_XRGB8888; if(!env(RETRO_ENVIRONMENT_SET_PIXEL_FORMAT,&f)) return false;
  if(!FCEUI_Initialize()) return false;
  const char *d=0; env(RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY,&d); std::string base=d?d:".";
  base+="/fceux-m666";
  FCEUI_SetBaseDirectory(base);
  palmode=-1; apply_options();
  FCEUI_Sound(rate);
  m666_sram=0; m666_sram_len=0;
  m666_rev34=is("revision","3.4");
  if(!FCEUI_LoadGame(g->path,1,true)) return false;
  FCEUI_SetRenderedLines(0,239,0,239);
  apply_options();
  
#ifdef __PS3__
  snesport[0]=true;
#endif
  pads=0; loaded=true; lp_y=0; apply_pad();
  FCEUI_SetInputFC(SIFC_NONE,0,0); FCEUI_SetInputFourscore(false);
  EMUFILE_MEMORY m; FCEUSS_SaveMS(&m,0); state_size=m.size()+65536;
  return true;
}
RETRO_API bool retro_load_game_special(unsigned,const retro_game_info*,size_t){ return false; }
RETRO_API void retro_unload_game(){ loaded=false; FCEUI_CloseGame(); }
RETRO_API void retro_reset(){ FCEUI_ResetNES(); }

RETRO_API void retro_run(){
  poll_cb();
  bool up=false;
  if(env(RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE,&up)&&up){ int old=rate; apply_options(); retro_system_av_info i; set_av(&i);
    env(old!=rate?RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO:RETRO_ENVIRONMENT_SET_GEOMETRY, old!=rate?(void*)&i:(void*)&i.geometry); }
  static const unsigned ids[8]={RETRO_DEVICE_ID_JOYPAD_A,RETRO_DEVICE_ID_JOYPAD_B,RETRO_DEVICE_ID_JOYPAD_SELECT,RETRO_DEVICE_ID_JOYPAD_START,
    RETRO_DEVICE_ID_JOYPAD_UP,RETRO_DEVICE_ID_JOYPAD_DOWN,RETRO_DEVICE_ID_JOYPAD_LEFT,RETRO_DEVICE_ID_JOYPAD_RIGHT};
  pads=0; snespads[0]=snespads[1]=snespads[2]=snespads[3]=0;
  bool fire=(tick++/turbo_frames)&1;
  for(int p=0;p<2;p++){
    unsigned raw=0;
    for(int id=0;id<12;id++) if(input_cb(p,RETRO_DEVICE_JOYPAD,0,id)) raw|=1u<<id;
    if(!opposite){ if((raw&0x30)==0x30) raw&=~0x30; if((raw&0xC0)==0xC0) raw&=~0xC0; }
    if(snesport[p]){ snespads[p]=raw; continue; }  // los ids libretro siguen el orden del mando SNES
    for(int b=0;b<8;b++) if(raw&(1u<<ids[b])) pads|=1u<<(p*8+b);
    if(fire){ if(raw&(1u<<RETRO_DEVICE_ID_JOYPAD_X)) pads|=1u<<(p*8); if(raw&(1u<<RETRO_DEVICE_ID_JOYPAD_Y)) pads|=2u<<(p*8); }
  }
  uint8 *gfx=0; int32 *snd=0; int32 n=0;
  FCEUI_Emulate(&gfx,&snd,&n,0);
  uint32_t lut[256]; for(int i=0;i<256;i++) lut[i]=ncustom?nearest(pal[i]):pal[i];
  if(gfx) for(int i=0;i<256*240;i++){ uint32_t c=lut[gfx[i]];
    if(palmode==1){ uint32_t y=(((c>>16)&255)*77+((c>>8)&255)*150+(c&255)*29)>>8; c=y*0x010101; }
    frame[i]=c; }
  video_cb(frame+ct*256+cl,256-cl-cr,240-ct-cb_,256*4);
  static std::vector<int16_t> out; out.resize(n*2);
  for(int i=0;i<n;i++){ lp_y+=lp_a*(snd[i]-lp_y); int v=(int)lp_y; v=v>32767?32767:v<-32768?-32768:v; static int16_t hist[2048]; static unsigned pos; hist[pos&2047]=v;
    out[i*2]=v; out[i*2+1]=stereo?hist[(pos-rate*15/1000)&2047]:v; pos++; }
  if(n) audio_cb(out.data(),n);
}
RETRO_API size_t retro_serialize_size(){ return state_size; }
RETRO_API bool retro_serialize(void *data,size_t size){
  EMUFILE_MEMORY m; if(!FCEUSS_SaveMS(&m,0)||m.size()>size) return false;
  memset(data,0,size); memcpy(data,m.buf(),m.size()); return true; }
RETRO_API bool retro_unserialize(const void *data,size_t size){ EMUFILE_MEMORY m((void*)data,size); return FCEUSS_LoadFP(&m,SSLOADPARAM_NOBACKUP); }
RETRO_API void retro_cheat_reset(){} RETRO_API void retro_cheat_set(unsigned,bool,const char*){}
RETRO_API unsigned retro_get_region(){ return RETRO_REGION_NTSC; }
RETRO_API void *retro_get_memory_data(unsigned id){ return id==RETRO_MEMORY_SAVE_RAM?(void*)m666_sram:id==RETRO_MEMORY_SYSTEM_RAM?(void*)RAM:0; }
RETRO_API size_t retro_get_memory_size(unsigned id){ return id==RETRO_MEMORY_SAVE_RAM?m666_sram_len:id==RETRO_MEMORY_SYSTEM_RAM?0x800:0; }
