// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 jonmead
// HD2 V2 GPS. RAM only. No flash writes, no arbitrary command or memory access.
#include "platform.h"
#include "modem/hrc7000/hrc7000.h"

__attribute__((used, section(".probe_id")))
static const char id[] = "HD2 V2 read-only v2";
#define N 8192u
#define CS 18
#define P 0x04000000u
#define R(off) REG32(P+(off))
static uint8_t raw[N], coded[N], data_id[3], prog_id[3];
static uint16_t last[1024];
static uint32_t table[256], rate = 115200;

static uint32_t crc(uint32_t v, const uint8_t *p, unsigned n) {
    v = ~v;
    while (n--) v = table[(v ^ *p++) & 255] ^ (v >> 8);
    return ~v;
}
static uint32_t get(const uint8_t *p) {
    return p[0] | (uint32_t)p[1]<<8 | (uint32_t)p[2]<<16 | (uint32_t)p[3]<<24;
}
static void put(uint8_t *p, uint32_t x) {
    for (unsigned i=0; i<4; i++) p[i]=x>>(8*i);
}
// Literal length 1..128 or previous match of 4..131 bytes with 16-bit distance.
// Return N to send the original block when incompressible.
static unsigned encode(void) {
    for (unsigned i=0; i<1024; i++) last[i]=N;
    unsigned pos=0,out=0,lit=0;
    while (pos<N) {
        if (out+3>=N) return N;
        unsigned m=0, prev=N;
        if (pos+4<=N) {
            unsigned h=(get(raw+pos)*2654435761u)>>22;
            prev=last[h]; last[h]=pos;
            if (prev<pos)
                while (m<131 && pos+m<N && raw[pos+m]==raw[prev+m]) m++;
        }
        if (m>=4) {
            coded[out++]=128+m-4; coded[out++]=pos-prev; coded[out++]=(pos-prev)>>8;
            pos+=m; lit=0;
        } else {
            if (!lit) coded[out++]=0;
            coded[out-lit-1]=lit;
            coded[out++]=raw[pos++];
            lit=(lit+1)&127;
        }
    }
    return out;
}
// SPI0 chip select stays low for the entire read. No entry into a new address mode.
static bool data_read(bool identify, uint32_t at, uint8_t *dst, unsigned len) {
    uint8_t header[5]={identify ? 0x9f:0x13, at>>24,at>>16,at>>8,at};
    hrc_ssi_select(SPI0_BASE,true);
    hrc_pin_write(CS,false);
    bool ok=hrc_ssi_xfer(SPI0_BASE,header,NULL,identify?1:5);
    while (ok && len) {
        unsigned n=len>8?8:len;
        for (unsigned i=0;i<n;i++) REG32(SPI0_BASE+0x60)=0xff;
        unsigned wait=50000;
        while (REG32(SPI0_BASE+0x24)<n && --wait) {}
        if (!wait) {ok=false;break;}
        for (unsigned i=0;i<n;i++) *dst++=REG32(SPI0_BASE+0x60);
        len-=n;
    }
    hrc_pin_write(CS,true);
    hrc_ssi_select(SPI0_BASE,false);
    return ok;
}
// Program NOR on the LCSFC SSI. EEPROM-read mode, native chip select.
// Preload the complete header before enabling the slave. Execute only in IRAM.
static bool program_read(bool identify, uint32_t at, uint8_t *dst, unsigned len) {
    while (len) {
        unsigned n=len>128?128:len;
        R(8)=0; R(0x10)=0; R(0)=0x307; R(4)=n-1;
        R(0x14)=16; R(0x2c)=0; R(8)=1;
        R(0x60)=identify?0x9f:0x03;
        if (!identify) {
            R(0x60)=(at>>16)&255; R(0x60)=(at>>8)&255; R(0x60)=at&255;
        }
        R(0x10)=1;
        unsigned wait=50000, got=0;
        while (got<n && --wait) {
            if (R(0x24)) dst[got++]=R(0x60);
        }
        if (wait) while ((R(0x28)&1) && --wait) {}
        unsigned overflow=R(0x34)&8;
        R(0x10)=0; R(8)=0;
        if (!wait || overflow) return false;
        at+=n; dst+=n; len-=n;
    }
    return true;
}
static void send(const uint8_t *p, unsigned n) {
    while (n--) {
        while (!hrc_uart_poll_tx(UART0_BASE,*p)) {}
        p++;
    }
}
static void answer(uint8_t op, uint32_t arg, unsigned status, uint32_t sum,
                   const uint8_t *p, unsigned n) {
    uint8_t hdr[16]={'R','2',op,status}, tail[4];
    put(hdr+4,arg); put(hdr+8,sum); put(hdr+12,n);
    put(tail,crc(crc(0,hdr,16),p,n));
    send(hdr,16); send(p,n); send(tail,4);
}
static void speed(uint32_t hz) {
    hrc_host_uart_drain();
    hrc_uart_setup(UART0_BASE,hz);
    rate=hz;
}
static void process(uint8_t op, uint32_t a) {
    if (op=='H') {
        bool ok=data_read(true,0,data_id,3);
        answer(op,a,!ok,rate,data_id,3);
        return;
    }
    if (op=='J') {
        bool ok=program_read(true,0,prog_id,3);
        answer(op,a,!ok,rate,prog_id,3);
        return;
    }
    if (op=='T' && (a==115200 || a==375000 || a==750000 || a==250000 || a==150000)) {
        answer(op,a,0,rate,NULL,0); speed(a); return;
    }
    bool ok=false;
    if ((op=='D' || op=='V') && a<8192 && data_id[0]==0xef &&
         data_id[1]==0x40 && data_id[2]==0x20)
        ok=data_read(false,a*N,raw,N);
    if ((op=='P' || op=='Q') && prog_id[0]!=0 && prog_id[0]!=255 &&
        prog_id[2]>=0x14 && prog_id[2]<=0x18 && a<((1u<<prog_id[2])/N))
        ok=program_read(false,a*N,raw,N);
    if (!ok) { answer(op,a,1,0,NULL,0); return; }
    uint32_t check=crc(0,raw,N);
    unsigned n=(op=='Q'||op=='V') ? 0 : encode();
    answer(op,a,0,check,n==N?raw:coded,n);
}
int main(void) {
    DAC_DATA_B=0; DAC_PD_CTRL|=DAC_B_OFF;
    hrc_clock_init();
    REG32(HRC7000_REG_BASE+C7_FM_PTT)=0;
    REG32(HRC7000_REG_BASE+C7_LAYER2_TXRX_CTRL)=0;
    hrc_barrier();
    hrc_host_uart_init();
    TMR_LOAD(TIMER_CLOCK)=UINT32_MAX;
    TMR_CTRL(TIMER_CLOCK)=TMR_CTRL_INT_MASK|TMR_CTRL_EN;
    hrc_pin_out(CS,true);
    // GPIO PTA18 for CS. All six selector bits 8:3 route SPI0 clock, MOSI and MISO.
    IO_DIPLEX1=(IO_DIPLEX1 & ~0x1ffu) | 7u;
    hrc_barrier();
    hrc_ssi_init(SPI0_BASE,8);
    // Release power-down on the SPI0 data NOR. No address or data, no WREN.
    uint8_t wake=0xab;
    hrc_ssi_select(SPI0_BASE,true);
    hrc_pin_write(CS,false);
    (void)hrc_ssi_xfer(SPI0_BASE,&wake,NULL,1);
    hrc_pin_write(CS,true);
    hrc_ssi_select(SPI0_BASE,false);
    for (unsigned i=0;i<256;i++) {
        uint32_t x=i;
        for (unsigned j=0;j<8;j++) x=(x>>1)^((x&1)?0xedb88320u:0u);
        table[i]=x;
    }
    send((const uint8_t*)id,sizeof(id));
    uint8_t b[12],c;
    unsigned pos=0;
    uint32_t when=hrc_cycles();
    for (;;) {
        if (hrc_cycles()-when>HRC_APB_HZ*4u) {
            if (rate!=115200) speed(115200);
            pos=0; when=hrc_cycles();
        }
        if (!hrc_uart_poll_rx(UART0_BASE,&c)) continue;
        if (pos && hrc_cycles()-when>HRC_APB_HZ/10u) pos=0;
        when=hrc_cycles();
        if (!pos && c!='H') continue;
        b[pos++]=c;
        if (pos==12) {
            if (b[1]=='2' && !b[3] && crc(0,b,8)==get(b+8)) process(b[2],get(b+4));
            pos=0; when=hrc_cycles();
        }
    }
}
