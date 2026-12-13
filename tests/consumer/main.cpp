#include "font_cp437_8x8.h"
#include "ripscrip.h"
#include "ripscrip2.h"
#include "drawing.h"
#include "riplib_version.h"
#include "rip_icn.h"
#include "rip_icons.h"
#include "bgi_font.h"
#include <cstring>
#include <cstdio>

extern "C" int consumer_sent(void);
static rip_state_t session;
static uint8_t framebuffer[640*400];
static int transfers;
static void transfer(void *user, const rip_block_transfer_t *request) {
    if (user==&transfers && request->pending && request->protocol==1 &&
        std::strcmp(request->filename,"demo.icn")==0) ++transfers;
}
int main() {
    if (std::strcmp(riplib_version_string(), RIPLIB_VERSION_STRING) != 0 ||
        RIPLIB_VERSION_INT < 30100 || sizeof(cp437_8x8) != 2048) return 3;
    comp_context_t ctx={};
    ctx.target=framebuffer;
    draw_init(framebuffer,640,640,400);
    rip_init_first(&session);
    ripscrip2_init(&session.rip2_state);
    bgi_font_set_char_spacing(100);
    uint16_t width=0, height=0;
    const uint8_t invalid_icon[1]={0};
    if (rip_icn_measure(invalid_icon,1,&width,&height) ||
        rip_icon_pending_requests(&session.icon_state)!=0) return 2;
    // A 2 x 1 ICN with the first pixel blue. A short output must be untouched.
    const uint8_t icon[10]={1,0,0,0,0,0,0x80,0,0,0};
    uint8_t pixels[2]={42,43};
    if (rip_icn_parse_sized(icon,sizeof(icon),pixels,1,&width,&height) ||
        width || height || pixels[0]!=42 || pixels[1]!=43) return 4;
    if (!rip_icn_parse_sized(icon,sizeof(icon),pixels,sizeof(pixels),&width,&height) ||
        width!=2 || height!=1 || pixels[0]!=1 || pixels[1]!=0) return 5;
    rip_set_transfer_handler(&session,transfer,&transfers);
    const char *wire="!|2\x1b" "0000CACHE|3\x1b" "01020000demo.icn<>|2R0000redraw|";
    for(const char *p=wire;*p;++p) rip_process(&session,&ctx,(uint8_t)*p);
    bool valid=std::strcmp(session.host_directory,"CACHE")==0 && transfers==1 &&
               consumer_sent()==0 && rip_request_refresh(&session) && consumer_sent()==1;
    psram_arena_destroy(&session.psram_arena);
    if (!valid) return 1;
    std::puts("C++ consumer verified the sized ICN decoder and C host-service API");
    return 0;
}
