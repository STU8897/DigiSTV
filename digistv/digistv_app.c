/* DigiSTV for the Quansheng UV-K5 V3 / UV-K1, F4HWN Fusion overlay apps.
 * Structure, API usage and RX band-pass taken from sstv_app.c
 * (Copyright 2026 Armel F4HWN, Apache License 2.0).
 *
 * Digital SSTV over AFSK 1200 (Bell 202: mark 1200 Hz, space 2200 Hz, NRZI,
 * HDLC flags + bit stuffing + CRC-16/X.25, as APRS). The picture is the boot
 * logo (128x64, 1 bit, LCD layout) sent in units, every unit one frame with its
 * own index and CRC, so the receiver counts ok / bad:
 *   SEQ   MCU in order           RND  MCU in a scattered order
 *   LINE  one strip of MCU per frame, top to bottom (4 or 8 frames)
 *   FULL  the whole screen in ONE frame (one bit error loses the picture)
 * MCU size (key 2): 16x16 = 32 MCU of 32 B, 8x8 = 128 MCU of 8 B.
 *
 * Air format (every frame: flags, payload, CRC16 LSB first, flag):
 *   300 ms flags (preamble 1)
 *   'I' id : flags(b0 size, b1-2 mode) CALLSIGN
 *   300 ms flags (preamble 2: RX clears the screen)
 *   unit   : 'a'+shape, index, bytes   (shape 0 16x16, 1 8x8, 2 line 16, 3 line 8, 4 full):
 *            the unit says where it goes, so SEQ / RND / LINE / FULL need no other command
 *   'E' end: units (sent twice)
 * Between frames: 3 flags. After each unit the sender holds the tone ~2-12 ms
 * to redraw the unit inverted on its LCD; the receiver redraws meanwhile.
 *
 * Keys: 1 mode · 2 MCU size · 3 monitor · 4 picture/info · 5 reset RX
 *       UP/DOWN tune RX (TX is always on the VFO) · MENU(OK) or PTT held = transmit
 *       EXIT back/quit/abort. In the "RX = nok nbad" box OK or EXIT keep the picture.
 */

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "../app_api.h"
#include "digistv_assets.h"
#ifdef DIGISTV_HOST
#include <string.h>
#endif

/* a switch would pull libgcc's __gnu_thumb1_case_* helpers into the overlay */
#pragma GCC optimize("no-jump-tables")

/* ===== settings ===== */
#define DIGISTV_PTT   1          /* 1: PTT held 3 reads also transmits; 0: OK only  */
#define FSTEP         1250       /* UP/DOWN step, 10 Hz units (12.5 kHz)            */
#define TUNE_MAX      60         /* RX offset limit, in steps                       */

#define FS             9600u
#define CYC_PER_SAMPLE (48000000u / FS)
#define HOUSE_EVERY    480u      /* samples between key/screen slots (50 ms)        */
#define REFRESH_MS     5000u
#define LOST_SAMPLES   (6L*9600L)/* 6 s without a frame during a picture: finished  */

#define REG_38      0x38         /* synthesizer frequency, 10 Hz units, low / high  */
#define REG_39      0x39
#define REG_51      0x51
#define REG_71      0x71
#define F1200       12389u       /* (f * 1353245 + 2^16) >> 17 */
#define F2200       22714u
#define BIT_CYC     40000u       /* 48 MHz / 1200 baud */
#define PRE_FLAGS_TX 45u         /* 45 flags = 360 bits = 300 ms */
#define GAP_FLAGS    5u
#define LOGO_ADDR   0x011008u    /* as sstv_app.c / ui/welcome.c */

#define BP_B0       21424        /* APRS RX band-pass, Q14 (as sstv_app.c) */
#define BP_A1     (-10714)
#define BP_A2       5673
#define RXMAX       24u          /* buffered frames: I, C, E (the largest is 17+2 B) */
#define RXBITS      8240u        /* a full-screen frame is 1028 B: longer = noise    */
#define PRE_FLAGS_RX 10u         /* flags in a row = a preamble                      */

#define SPK_X       59u

enum { ST_WAIT = 0, ST_PRE, ST_ID, ST_RX, ST_DONE, ST_SENT, ST_DENIED, ST_ABORT, ST_RESET };

/* the units of a picture, by shape: log2 of the columns, pages, units.
 * shapes: 0 MCU 16x16, 1 MCU 8x8, 2 line of 16, 3 line of 8, 4 full screen */
static const uint8_t SH[5][3]={{4,2,32},{3,1,128},{7,2,4},{7,1,8},{7,8,1}};

/* hot byte fields first (Thumb ldrb reach), words next, big arrays last */
static struct {
    uint8_t  ls, ph, pd, ones, fr, flags, sb, tl, hx, rs, pm, ps;   /* modem, hdlc, tx */
    uint8_t  ok, tot, rsz, rmd, ov, dirty, idv, pttN, sh, ix, wr, cb;
    uint8_t  prevKey, redraw, spk, image, have, order, size, status, running;
    int8_t   off;                      /* RX tuning offset, steps of FSTEP         */
    uint16_t nb, hc, f, crc, tc;
    const app_api_t *A;
    uint8_t  *img;                     /* the picture, LCD layout (app_main's stack) */
    uint8_t  *dp;                      /* where the unit being received goes        */
    int32_t  x1, x2, y1, y2, Im, Qm, Is, Qs;
    int32_t  n, lastN;
    uint32_t next, tDraw;
    uint8_t  map[16];
    char     idt[14];
    uint8_t  buf[RXMAX];
} g;
static char str[26];

#ifndef DIGISTV_HOST
void *memset(void *d, int c, size_t n) {
    uint8_t *p = d; while (n--) *p++ = (uint8_t)c; return d;
}
void *memcpy(void *d, const void *s, size_t n) {
    uint8_t *p = d; const uint8_t *q = s; while (n--) *p++ = *q++; return d;
}
#endif

/* ===== helpers (no division: no libgcc helper needed) ===== */
__attribute__((noinline))
static char *put(char *o,const char *s){ while(*s)*o++=*s++; return o; }
__attribute__((noinline))
static char *puti(char *o,uint32_t u){ return g.A->append_u32(o,u); }
/* a fixed-stride asset text i of table tbl at o, o after its last character */
static char *tget(char *o,unsigned tbl,unsigned i,unsigned w){
    g.A->asset_read((uint16_t)(tbl+i*w),o,(uint16_t)w);
    while(*o) o++;
    return o;
}
static unsigned shp(unsigned md,unsigned sz){ return md==3u?4u:md==2u?2u+sz:sz; }
__attribute__((noinline))
static void unit_pos(unsigned s,unsigned idx,unsigned *pg,unsigned *col){
    unsigned lw=SH[s][0], lg=7u-lw;           /* units per row: 1 << lg */
    *pg=(idx>>lg)*SH[s][1];
    *col=(idx&((1u<<lg)-1u))<<lw;
}
__attribute__((noinline))
static uint8_t *page(unsigned pg){            /* LCD page: 0 the status line, 1-7 the frame */
    const app_api_t *A=g.A;
    return pg?A->fb[pg-1u]:A->status_line;
}
__attribute__((noinline))
static uint16_t crc_upd(uint16_t c,uint8_t v){          /* CRC-16/X.25, bitwise */
    c^=v;
    for(unsigned i=0;i<8u;i++) c=(c&1u)?(uint16_t)((c>>1)^0x8408u):(uint16_t)(c>>1);
    return c;
}

static uint32_t rxf(void);
static void retune(void);
__attribute__((noinline))
static void rxaudio(void){ g.A->set_af(APP_AF_FM); g.A->audio_path(g.spk); }

/* ===== screens ===== */
static void tag(unsigned tbl,unsigned i,unsigned w,bool right){   /* 3x5 capsule on line 0 */
    char *o=tget(str,tbl,i,w);
    uint8_t cw=(uint8_t)((o-str)*4), x=right?(uint8_t)(125u-cw):2u;
    g.A->print_inverse(str,x,0,false,true,(uint8_t)(x+cw));
}
static void status_text(const char *T){
    char *o=str; uint8_t t=g.status;
    if(t==ST_ID){ o=put(o,T+T_ID); o=put(o,g.idt); }
    else if(t==ST_DONE){ o=put(o,T+T_RXEQ); o=puti(o,g.ok); o=put(o,T+T_OK);
                         o=puti(o,(uint32_t)(g.tot-g.ok)); o=put(o,T+T_BAD); }
    else { uint8_t x; g.A->asset_read((uint16_t)(ST_TEXT+t),&x,1); o=put(o,T+x); }
    *o='\0';
}
static void draw(const char *T){             /* info screen: boxes, status, progress, frequency */
    const app_api_t *A=g.A;
    A->display_clear();
    A->status_clear();
    A->print_inverse(T+T_TITLE,2,0,true,true,(uint8_t)(2u+T_TITLE_CHARS*4u));
    if(g.spk) A->asset_read(BMP_SPK,A->status_line+SPK_X,BMP_SPK_LEN);
    A->draw_battery();
    tag(T_MODES,g.order,T_MODES_STRIDE,false);       /* TX mode (key 1) */
    tag(T_SIZES,g.size,T_SIZES_STRIDE,true);         /* TX MCU size (key 2) */
    /* panel 1: sender, status. Coordinates are frame-buffer rows (0 = screen row 8) */
    A->draw_rect(A->fb,0,8,127,31,true);
    if(g.idv){                               /* sender: "16X16 SEQ", tiny, row 10 */
        char *o=str;
        if(g.rmd!=3u){ o=tget(o,T_SIZES,g.rsz,T_SIZES_STRIDE); *o++=' '; }
        o=tget(o,T_MODES,g.rmd,T_MODES_STRIDE);
        A->print_tiny(str,3,10,false,true);
    }
    status_text(T);
    A->print_normal(str,2,125,2);            /* line 2, centred in the panel */
    /* panel 2: the RX frequency, sharing the divider row 31 */
    A->draw_rect(A->fb,0,31,127,48,true);
    A->draw_frequency(rxf(),3,4);
    A->print_tiny(T+T_HELP,2,50,false,true);
}
static void picture(void){
    const app_api_t *A=g.A;
    memcpy(A->status_line,g.img,128);
    memcpy(A->fb[0],g.img+128,896);
}
static void overlay(const char *T){          /* "RX = 32ok 0bad" in a box over the picture */
    const app_api_t *A=g.A;
    memset(A->fb[2],0,384);                  /* lines 2-4 */
    A->draw_rect(A->fb,8,17,119,38,true);
    status_text(T);
    A->print_normal(str,10,117,3);
    A->print_tiny(T+T_KEEP,46,33,false,true);
}
static void show(void){
    const app_api_t *A=g.A;
    char T[UI_SIZE] __attribute__((aligned(4)));
    A->asset_read(0,T,UI_SIZE);
    if(g.image){ picture(); if(g.ov) overlay(T); } else draw(T);
    A->blit_status();
    A->blit_full();
}

/* ===== TX ===== */
static uint32_t clkCyc(void){ return g.A->cycles_48mhz(); }
static void tone(uint16_t f,uint32_t cyc){   /* one tone from the event time, cyc cycles */
    while((int32_t)(clkCyc()-g.next)<0){}
    if(f!=g.f){ g.A->bk_write(REG_71,f); g.f=f; }
    g.next+=cyc;
}
static void txbit(unsigned b){               /* NRZI: 0 = change of tone, 1 = same */
    if(!b) g.tl^=1u;
    tone(g.tl?F1200:F2200,BIT_CYC);
}
static void txraw(uint8_t v){ for(unsigned i=0;i<8u;i++) txbit((v>>i)&1u); }
static void txflags(unsigned n){ while(n--) txraw(0x7E); }
static void txdat(uint8_t v){                /* bit stuffing: a 0 after five 1s */
    for(unsigned i=0;i<8u;i++){
        unsigned b=(v>>i)&1u;
        txbit(b);
        if(b){ if(++g.sb==5u){ txbit(0); g.sb=0; } } else g.sb=0;
    }
}
static void txb(uint8_t v){ g.tc=crc_upd(g.tc,v); txdat(v); }
static void txbegin(void){ g.tc=0xFFFF; g.sb=0; }
static void txend(void){                     /* FCS, closing flag */
    uint16_t c=(uint16_t)~g.tc;
    txdat((uint8_t)c); txdat((uint8_t)(c>>8));
    txraw(0x7E);
}
static void txframe(const uint8_t *p,unsigned n){
    txbegin();
    for(unsigned i=0;i<n;i++) txb(p[i]);
    txend();
}
static void txunit(unsigned s,unsigned idx){ /* straight from the LCD buffers: no copy */
    unsigned pg,col,w=1u<<SH[s][0];
    unit_pos(s,idx,&pg,&col);
    txbegin();
    txb((uint8_t)('a'+s)); txb((uint8_t)idx);
    for(unsigned k=0;k<SH[s][1];k++){
        const uint8_t *p=page(pg+k)+col;
        for(unsigned c=0;c<w;c++) txb(p[c]);
    }
    txend();
}
/* sender identity: the callsign of the boot message (as APRS DIGI / KISS TNC) */
static unsigned ident(char *o){
    o[0]=o[11]=0;
    g.A->boot_callsign(o,12);
    unsigned n=0;
    while(n<11u && o[n]) n++;
    return n;
}
static bool gap(unsigned s,unsigned idx){    /* after a unit: invert it on the LCD; EXIT aborts */
    const app_api_t *A=g.A;
    unsigned pg,col,w=1u<<SH[s][0];
    unit_pos(s,idx,&pg,&col);
    for(unsigned k=0;k<SH[s][1];k++){
        uint8_t *p=page(pg+k)+col;
        for(unsigned c=0;c<w;c++) p[c]^=0xFFu;
        A->blit_page((uint8_t)(pg+k));
    }
    if(A->get_key()==APP_KEY_EXIT){ g.status=ST_ABORT; g.prevKey=APP_KEY_EXIT; return true; }
    uint32_t t=clkCyc();                     /* the tone just stays on during the redraw */
    if((int32_t)(t-g.next)>0) g.next=t;
    return false;
}
static void send(void){
    const app_api_t *A=g.A;
    uint8_t p[24];
    unsigned md=g.order, sz=g.size, s=shp(md,sz), N=SH[s][2], k=1, o=0, n;
    if(A->tx_state()){ g.status=ST_DENIED; return; }
    if(g.off){ g.off=0; retune(); }                      /* TX is always on the VFO */
    /* the boot logo to the LCD (as sstv_app.c); the units are read back from there */
    A->sys_storage_read(LOGO_ADDR,A->status_line,128);
    A->sys_storage_read(LOGO_ADDR+128u,A->fb[0],896);
    A->blit_status();
    A->blit_full();
    A->tx_set_params();
    A->bk_write(REG_51,0);
    A->tx_tone(1200);
    g.f=F1200; g.tl=1;
    g.next=clkCyc();
    g.status=ST_SENT;
    txflags(PRE_FLAGS_TX);                               /* preamble 1 */
    p[0]='I'; p[1]=(uint8_t)(sz|(md<<1));
    n=2u+ident((char *)p+2);
    txframe(p,n);
    txflags(PRE_FLAGS_TX);                               /* preamble 2 */
    if(md==1u){ k=sz?37u:13u; o=A->ticks_ms()&(N-1u); } /* RND: idx = (i*k + o) mod N, k odd */
    for(unsigned i=0;i<N;i++){
        unsigned idx=(i*k+o)&(N-1u);
        txflags(GAP_FLAGS);
        txunit(s,idx);
        if(gap(s,idx)) goto out;
    }
    p[0]='E'; p[1]=(uint8_t)N;
    for(unsigned i=0;i<2u;i++){ txflags(GAP_FLAGS); txframe(p,2); }
    txflags(2);
out:
    while((int32_t)(clkCyc()-g.next)<0){}
    A->tx_mute(true);
    A->tx_end();
    rxaudio();
    g.fr=0; g.nb=0; g.ones=0; g.flags=0; g.wr=0;       /* the HDLC state a TX leaves stale */
}

/* ===== RX: frames ===== */
__attribute__((noinline))
static void clear_pic(void){
    memset(g.img,0,1024); memset(g.map,0,16);
    g.ok=0; g.dirty=0;
}
static void start_image(void){
    clear_pic();
    g.rs=3; g.have=1; g.image=1; g.ov=0;
    g.status=ST_RX; g.redraw=1;
    g.A->backlight_on();
}
static void finish(void){
    g.rs=0; g.ov=1; g.image=1; g.dirty=0; g.status=ST_DONE; g.redraw=1;
}
static void on_pre(void){
    g.hx=1; g.lastN=g.n;
    if(g.rs==3u) return;                                 /* a redraw can split the flags: ignore */
    if(g.rs==2u){ start_image(); return; }               /* preamble 2: clear, receive */
    g.rs=1; g.status=ST_PRE; g.image=0; g.ov=0; g.redraw=1;
    g.A->backlight_on();
}
static void on_unit(void){                               /* a unit with a good CRC */
    g.lastN=g.n; g.hx=1;
    if(g.wr){
        g.map[g.ix>>3]|=(uint8_t)(1u<<(g.ix&7u)); g.ok++;
        g.dirty=1;
    } else if(g.rs!=3u){                                 /* no preamble heard: start now */
        start_image(); g.tot=SH[g.sh][2];
    }
}
static void on_frame(const uint8_t *f,unsigned n){       /* buffered frames; n: payload bytes */
    uint8_t t=f[0];
    g.lastN=g.n; g.hx=1;
    if(t=='I' && n>=3u){
        unsigned i=0;
        g.rsz=f[1]&1u; g.rmd=(f[1]>>1)&3u;
        for(; i<n-2u && i<12u; i++) g.idt[i]=(char)f[2+i];
        g.idt[i]=0;
        g.tot=SH[shp(g.rmd,g.rsz)][2];
        g.idv=1; g.rs=2; g.status=ST_ID; g.image=0; g.ov=0; g.redraw=1;
        g.A->backlight_on();
    } else if(t=='E' && g.rs==3u){
        finish();
    }
}
/* a unit is written straight into the picture while it comes (a full-screen frame
 * is 1 KB: no room to buffer it); a unit whose CRC fails stays as garbage, counted
 * bad. Units already received are never written over. */
static void rxbyte(uint8_t b,unsigned p){
    g.crc=crc_upd(g.crc,b);
    if(p==0u){ g.sh=(uint8_t)(b-'a'); g.wr=0; }          /* >= 5: not a unit */
    if(g.sh<5u){
        unsigned s=g.sh;
        if(p==1u){
            g.ix=b;
            if(g.rs==3u && SH[s][2]==g.tot && b<g.tot && !(g.map[b>>3]&(1u<<(b&7u)))){
                unsigned pg,col;
                unit_pos(s,b,&pg,&col);
                g.dp=g.img+pg*128u+col; g.wr=1;
            }
        } else if(p>=2u && g.wr){
            unsigned j=p-2u, lw=SH[s][0];
            if(j<((unsigned)SH[s][1]<<lw)) g.dp[(j>>lw)*128u+(j&((1u<<lw)-1u))]=b;
        }
    } else if(p<RXMAX) g.buf[p]=b;
}
static void frame_end(void){
    g.wr=0; g.sh=0xFF; g.crc=0xFFFF; g.nb=0;
}

/* ===== RX: AFSK 1200 -> bits -> HDLC ===== */
static void putbit(unsigned b){
    unsigned n=g.nb+1u;
    g.cb=(uint8_t)((g.cb>>1)|(b<<7));
    g.nb=(uint16_t)n;
    if(!(n&7u)) rxbyte(g.cb,(n>>3)-1u);
    if(n>=RXBITS){ frame_end(); g.fr=0; }                /* too long: noise */
}
static void hdlc(unsigned b){
    if(b){
        if(g.ones<7u) g.ones++;
        if(g.ones>=7u){ if(g.fr) frame_end(); g.fr=0; g.flags=0; return; }   /* abort / idle */
        if(g.fr) putbit(1);
        return;
    }
    unsigned o=g.ones; g.ones=0;
    if(o==5u) return;                                    /* stuffed zero */
    if(o!=6u){ if(g.fr) putbit(0); return; }
    /* a flag: 0 111111 0. Its leading 0 and six 1s are the last 7 bits counted. */
    unsigned nb=g.nb;
    if(!g.fr){ g.fr=1; g.flags=1; frame_end(); return; }
    if(nb==7u){ frame_end(); if(++g.flags==PRE_FLAGS_RX) on_pre(); return; }
    g.flags=0;
    if(nb>=7u+32u && !((nb-7u)&7u) && g.crc==0xF0B8u){
        unsigned nbytes=(nb-7u)>>3;
        if(g.sh<5u){ if(nbytes==4u+((unsigned)SH[g.sh][1]<<SH[g.sh][0])) on_unit(); }
        else if(nbytes<=RXMAX) on_frame(g.buf,nbytes-2u);
    }
    frame_end();
}
static void sample(int32_t adc,const int8_t *sn){
    int32_t x=adc-2048;
    int32_t y=(BP_B0*(x-g.x2)-BP_A1*g.y1-BP_A2*g.y2)>>14;
    g.x2=g.x1; g.x1=x; g.y2=g.y1; g.y1=y;
    y>>=3;
    /* mark / space correlators: I and Q of the band-passed audio against each tone,
     * leaky over ~half a bit; the stronger energy is the tone, whatever the level.
     * sn: sin x16, 48 steps per turn: 1200 Hz = 6 steps of 9600 Hz, 2200 Hz = 11 */
    unsigned a=g.pm, b=g.ps, c=a+12u, e=b+12u;
    if(c>=48u) c-=48u;
    if(e>=48u) e-=48u;
    g.Im+=(y*sn[c]-g.Im)>>2;  g.Qm+=(y*sn[a]-g.Qm)>>2;
    g.Is+=(y*sn[e]-g.Is)>>2;  g.Qs+=(y*sn[b]-g.Qs)>>2;
    a+=6u;  if(a>=48u) a-=48u;
    b+=11u; if(b>=48u) b-=48u;
    g.pm=(uint8_t)a; g.ps=(uint8_t)b;
    unsigned s=(g.Im*g.Im+g.Qm*g.Qm > g.Is*g.Is+g.Qs*g.Qs);   /* mark 1200 = 1 */
    int ph=g.ph;
    if(s!=g.ls){                         /* edge: pull the bit clock half way to it */
        g.ls=(uint8_t)s;
        int e2=ph<4?ph:ph-8;
        ph-=e2/2;
    }
    if(ph==4){                           /* 8 samples per bit: the sample near the middle */
        unsigned bt=(s==g.pd);
        g.pd=(uint8_t)s;
        hdlc(bt);
    }
    g.ph=(uint8_t)((ph+1)&7);
}

/* ===== input ===== */
/* RX tuning (as Sonde M20): REG_38/39 take the frequency in 10 Hz units, then
 * tones_off_rx relocks the VCO. TX always uses the VFO (tx_set_params). */
static uint32_t rxf(void){ return (uint32_t)((int32_t)g.A->rx_freq()+g.off*FSTEP); }
static void retune(void){
    uint32_t f=rxf();
    g.A->bk_write(REG_38,(uint16_t)f);
    g.A->bk_write(REG_39,(uint16_t)(f>>16));
    g.A->tones_off_rx();
    rxaudio();
}
static void tune(int dir){
    int o=g.off+dir;
    if(!dir || o<-TUNE_MAX || o>TUNE_MAX) return;
    g.off=(int8_t)o;
    retune();
}
static void rxreset(void){
    clear_pic();
    g.tot=0; g.rs=0; g.have=0; g.image=0; g.ov=0; g.idv=0;
    g.status=ST_RESET;
}
static void handleKeys(void){
    const app_api_t *A=g.A;
    uint8_t key=A->get_key();
#if DIGISTV_PTT
    if(key==APP_KEY_PTT){                /* held for 3 reads: UART-coupled pulses are short */
        if(g.pttN<3u) g.pttN++;
        key=(g.pttN>=3u)?APP_KEY_MENU:APP_KEY_INVALID;
    } else g.pttN=0;
#else
    if(key==APP_KEY_PTT) key=APP_KEY_INVALID;
#endif
    if(key==APP_KEY_INVALID||key==g.prevKey){ g.prevKey=key; return; }
    g.prevKey=key;
    g.redraw=1;
    A->backlight_on();
    if(g.ov && (key==APP_KEY_MENU||key==APP_KEY_EXIT)){ g.ov=0; g.image=0; return; }
    if(key==APP_KEY_EXIT){
        if(g.rs==3u){ g.rs=0; g.status=ST_RESET; g.image=0; }
        else if(g.image) g.image=0;
        else g.running=false;
    }
    else if(key==APP_KEY_MENU) send();
    else if(key==APP_KEY_1) g.order=(uint8_t)((g.order+1u)&3u);
    else if(key==APP_KEY_2) g.size^=1u;
    else if(key==APP_KEY_3){ g.spk^=1u; A->audio_path(g.spk); }
    else if(key==APP_KEY_4){ g.ov=0; if(g.have) g.image^=1u; }
    else if(key==APP_KEY_5) rxreset();
    else if(key==APP_KEY_UP||key==APP_KEY_DOWN) tune(A->nav_dir(key));
}
static void house(void){
    const app_api_t *A=g.A;
    handleKeys();
    if(!g.running) return;
    A->backlight_update();
    if(g.rs==3u && g.n-g.lastN>LOST_SAMPLES) finish();
    if(g.image && !g.ov && !g.redraw && g.dirty){        /* the picture, without the K5Viewer frame */
        picture();
        A->blit_page(0);
        A->blit_page(8);
    }
    g.dirty=0;
    uint32_t t=A->ticks_ms();
    if(!g.image && t-g.tDraw>=REFRESH_MS) g.redraw=1;
    if(!g.redraw) return;
    g.redraw=0;
    g.tDraw=t;
    if(!g.image) A->battery_sample();
    show();
}

static void listen(void){
    int8_t sn[48];
    uint16_t (*const adc)(void)=g.A->af_capture_sample;
    g.A->asset_read(SN,sn,48);
    g.next=clkCyc();
    while(g.running){
        while((int32_t)(clkCyc()-g.next)<0){}
        g.next+=CYC_PER_SAMPLE;
        g.n++;
        sample(adc(),sn);
        if(!g.hx){                       /* a frame just ended: serve now, else every 50 ms */
            if(++g.hc<HOUSE_EVERY) continue;
            g.hc=0;
            if(g.fr && g.nb>=8u) continue;               /* never in the middle of a frame */
        }
        g.hx=0; g.hc=0;
        house();
        while((int32_t)(clkCyc()-g.next)>=0){ g.next+=CYC_PER_SAMPLE; g.n++; }  /* slots it took */
    }
}

__attribute__((section(".text.entry"),used))
void app_main(const app_api_t *api){
    uint8_t img[1024];           /* on the stack, as sstv_app.c */
    uint8_t c[4];
    g.A=api;
    g.img=img;
    g.prevKey=APP_KEY_INVALID;
    g.sh=0xFF; g.crc=0xFFFF;
    memset(img,0,1024);
    api->af_capture_open();
    api->backlight_on();
    api->cfg_load(c,4);          /* mode, size, speaker (erased 0xFF = default) */
    g.order=(uint8_t)(c[0]<4u?c[0]:0u);
    g.size=(uint8_t)(c[1]==1u);
    g.spk=(uint8_t)(c[2]==1u);
    rxaudio();
    api->delay_ms(50);
    g.running=true;
    g.redraw=1;
    listen();
    api->af_capture_close();
    api->set_af(APP_AF_MUTE);
    api->audio_path(false);
    c[0]=g.order; c[1]=g.size; c[2]=g.spk; c[3]=0;
    api->cfg_save(c,4);
}