// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 jonmead
// HD2 progress screen called synchronously by the HR_C7000 RAM monitor.
// No application services, heap, flash access, interrupts, UART or clock changes.
#include <stdint.h>
#include <stdbool.h>
#include "tiles.inc"

// The running application can hand off with its FM path still connected.
// Apply the HD2's quiet idle state only to existing audio outputs. On a
// ROM start leave unconfigured pins alone. Never change the pin directions.
static void quiet_speaker(volatile uint32_t *data, uint32_t outputs)
{
    const uint32_t audio = (1u<<4) | (1u<<10);
    if ((outputs & audio) == audio)
        *data |= audio;
}

#ifndef PREVIEW
#include "display/st7735/st7735.h"
#include "ui_io.h"
#include "platform.h"
#define MAIL (*(volatile uint32_t *)0x25ff0u)
static void delay_ms(uint32_t ms)
{
    // Timer 2 belongs to the monitor. Use its measured ticks per ms.
    uint32_t ticks = *(volatile uint32_t *)0x25ff4u;
    uint32_t start = hrc_cycles();
    for (uint32_t i = 0; i < 40000000u; i++)
        if (hrc_cycles() - start >= ticks * ms)
            return;
}
static const st7735_bus_t bus = {
    .begin=hd2_lcd_select, .end=hrc_lcdc_drain, .cmd=hrc_lcdc_cmd,
    .data=hrc_lcdc_data, .pixels=hd2_lcd_pixels, .reset=hd2_lcd_reset, .delay_ms=delay_ms,
};
static const st7735_t panel = {.bus=&bus, .width=160, .height=128};
static void rect(unsigned x,unsigned y,unsigned w,unsigned h,uint16_t color)
{
    st7735_fill_raw(&panel,x,y,x+w,y+h,color);
}
#else
#include <stdio.h>
#include <assert.h>
static uint32_t MAIL;
static uint16_t frame[128][160];
static void rect(unsigned x,unsigned y,unsigned w,unsigned h,uint16_t color)
{
    assert(x+w<=160 && y+h<=128);
    for(unsigned j=y;j<y+h;j++)
        for(unsigned i=x;i<x+w;i++) frame[j][i]=color;
}
#endif

#define BG 0x08a3u
#define TRACK 0x21c9u
#define ORANGE 0xfc69u
// Native-resolution 4-bit glyph coverage is already composited into
// sixteen RGB565 shades per foreground. Never scale a 1-bit text mask.
static void tile(unsigned x,unsigned y,unsigned w,unsigned h,
                 const uint8_t *alpha,const uint16_t *colors)
{
    for(unsigned row=0;row<h;row++) {
        unsigned start=0;
        uint16_t prior=0;
        for(unsigned i=0;i<w;i++) {
            unsigned k=row*w+i;
            unsigned a=alpha ? (alpha[k>>1]>>((i&1)?0:4))&15u : k;
            uint16_t c=colors[a];
            if(i && c!=prior) {
                rect(x+start,y+row,i-start,1,prior);
                start=i;
            }
            prior=c;
        }
        rect(x+start,y+row,w-start,1,prior);
    }
}
static unsigned digits(unsigned n) {return n>=100 ? 3 : n>=10 ? 2 : 1;}
static unsigned number(unsigned x,unsigned n,const uint16_t *palette)
{
    if(n>=10) x=number(x,n/10,palette);
    tile(x,79,8,16,figures[n%10],palette);
    return x+8;
}
// The caller supplies a fixed mailbox and validates the completion marker.
__attribute__((used,section(".entry"))) uint32_t progress(void)
{
    uint32_t cmd=MAIL;
    unsigned phase=(cmd>>16)&255, n=(cmd>>8)&255, total=cmd&255;
    if ((cmd>>24)!=0x49 || !total || n>total || phase>4) return 0;
#ifndef PREVIEW
    uint32_t gates=CLK_MGR_GATES;
    CLK_MGR_GATES=0xffffffffu; // standard board clock enables, restored before returning
    hrc_barrier();
    if(phase==0) {
        quiet_speaker(&REG32(GPIOB_BASE + GPIO_DR), REG32(GPIOB_BASE + GPIO_DDR));
        hrc_barrier();
        hd2_lcd_init();
        st7735_init(&panel);
    }
#endif
    if(phase==0) {
        rect(0,0,160,128,BG);
        tile(10,5,140,30,0,brand);
        rect(12,40,136,1,TRACK);
        tile(12,105,136,16,power,subtle);
    }
    if(phase==0 || n<=1 || phase==3 || (phase==4 && n==1))
        tile(38,44,84,20,labels[phase],ink);
    unsigned filled=136*n/total;
    rect(12,69,filled,5,ORANGE);
    rect(12+filled,69,136-filled,5,TRACK);
    tile(11,79,32,16,block,subtle);
    rect(43,79,4,16,BG);
    unsigned x=number(47,n,ink);
    rect(x,79,3,16,BG);
    tile(x+3,79,16,16,of,subtle);
    rect(x+19,79,2,16,BG);
    x=number(x+21,total,subtle);
    unsigned pct=100*n/total;
    unsigned left=136-8*digits(pct);
    if(left>x) rect(x,79,left-x,16,BG);
    number(left,pct,warm);
    tile(136,79,12,16,percent,warm);
#ifndef PREVIEW
    if(!phase) hrc_backlight(100);
    hrc_lcdc_drain();
    hrc_barrier();
    CLK_MGR_GATES=gates;
    hrc_barrier();
#endif
    MAIL=cmd^0xff000000u;
    return MAIL;
}
#ifdef PREVIEW
int main(void)
{
    for (unsigned mask=0; mask<65536; mask++) {
        uint32_t data=0xa5a52002u;
        quiet_speaker(&data,mask);
        assert(data==((mask&0x410)==0x410 ? 0xa5a52412u : 0xa5a52002u));
    }
    const unsigned samples[]={0,1,37,90,0,54,90,90};
    for(unsigned i=0;i<8;i++) {
        MAIL=0x4900005a | ((i==0?0:i<4?1:i<7?2:3)<<16) | (samples[i]<<8);
        uint32_t want=MAIL^0xff000000u;
        assert(progress()==want);
        fwrite(frame,1,sizeof frame,stdout);
    }
    return 0;
}
#endif
