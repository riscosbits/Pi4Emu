// Compile with MinGW from the QEMU tree, -I. and the normal dx11 libraries.
// Offscreen test, no swap chain or window.
#define WIN32_LEAN_AND_MEAN
#define UNICODE
#define _UNICODE
#include <windows.h>
#include <cstdio>
#include <cstdlib>
static int cw=64,ch=48;
static BOOL get_size(HWND, RECT *r){*r={0,0,cw,ch};return TRUE;}
#define GetClientRect get_size
#include "ui/dx11.cpp"
#undef GetClientRect
static unsigned *pixels, colours[256];
static unsigned dirty;
static unsigned wide=64, high=48, gen=1;
static unsigned order=1;
extern "C" {
void dx11_backend_request_shutdown(){}
unsigned riscos_blitter_take_damage(){unsigned n=dirty;dirty=0;return n;}
int dx11_glue_fb_view(Dx11FbView *o){
    *o={};o->xres=wide;o->yres=high;o->pitch=4*wide;o->bpp=32;o->rows=high;
    o->pixo=order;o->generation=gen;o->fb=pixels;o->palette=colours;return 1;
}
void dx11_glue_fb_done(){}
static uint32_t sprite[4];
static Dx11CursorView current;
int dx11_glue_cursor_view(Dx11CursorView* out){
    if (!current.generation) return 0;
    *out=current;
    return 1;
}
static unsigned downs,ups;
void dx11_glue_key(bool down,uint32_t){ if(down)downs++;else ups++; }
static int mx=-1,my=-1;
void dx11_glue_mouse_abs(int x,int y,int,int){mx=x;my=y;}
void dx11_glue_mouse_btn(int,bool){}
static int steps; void dx11_glue_mouse_wheel(int n){steps+=n;}
void dx11_glue_grab(bool){}
void dx11_glue_kbd_hook_window(void*){}
bool dx11_glue_set_vsync_hz(int){return false;}
int dx11_glue_guest_frame(uint64_t*,int*){return 0;}
void dx11_glue_load_snapshot(){}
int dx11_glue_hostnet_state(){return -1;}
int dx11_glue_hostnet_switch(bool,char*,size_t){return -1;}
}
#define CHECK(c) do{if(!(c)){fprintf(stderr,"Failed at line %d: %s\n",__LINE__,#c);return 1;}}while(0)
int main(){
    pixels=(unsigned*)VirtualAlloc(nullptr,128*96*4,MEM_WRITE_WATCH|MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE);
    CHECK(pixels);
    watch_fb.enabled=1;
    kbd.on=true;
    auto spin=[](int x){dx11_wndproc(nullptr,WM_MOUSEWHEEL,MAKEWPARAM(0,(WORD)x),0);};
    for(int j=0;j<3;j++)spin(30);
    CHECK(steps==0 && wheel_delta==90);
    spin(30); CHECK(steps==1 && !wheel_delta);
    spin(-45); spin(15); spin(-100); CHECK(steps==0 && wheel_delta==-10);
    kbd.on=false;
    dx11_wndproc(nullptr,WM_KILLFOCUS,0,0); CHECK(!wheel_delta);
    D3D_FEATURE_LEVEL fl;
    CHECK(SUCCEEDED(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,0,nullptr,0,
                   D3D11_SDK_VERSION,&dx11.device,&fl,&dx11.context)));
    dx11.context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    D3D11_TEXTURE2D_DESC d={};
    d.Width=64;d.Height=48;d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
    d.Format=DXGI_FORMAT_R8G8B8A8_UNORM;d.Usage=D3D11_USAGE_DEFAULT;
    d.BindFlags=D3D11_BIND_RENDER_TARGET;
    ID3D11Texture2D *out,*read;
    CHECK(SUCCEEDED(dx11.device->CreateTexture2D(&d,nullptr,&out)));
    CHECK(SUCCEEDED(dx11.device->CreateRenderTargetView(out,nullptr,&dx11.rtv)));
    d.BindFlags=0;d.Usage=D3D11_USAGE_STAGING;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    CHECK(SUCCEEDED(dx11.device->CreateTexture2D(&d,nullptr,&read)));
    const float zero[4]={};
    for(int i=0;i<6;++i){
        if(i==3){wide=128;high=96;gen++;}
        dirty=i==1||i==4;
        memset(pixels,i==0?48:i<3?96:i==3?144:192,128*96*4);
        dx11.context->ClearRenderTargetView(dx11.rtv,zero);
        dx11.context->VSSetShader(nullptr,nullptr,0);
        CHECK(dx11_render_frame());
        dx11.context->CopyResource(read,out);
        D3D11_MAPPED_SUBRESOURCE m;
        CHECK(SUCCEEDED(dx11.context->Map(read,0,D3D11_MAP_READ,0,&m)));
        unsigned char value=((unsigned char*)m.pData)[24*m.RowPitch+4*32];
        dx11.context->Unmap(read,0);
        printf("frame %d centre %u, uploads %u, skipped %u\n",i,value,fb_uploads,fb_skipped);
        const int expected[]={48,96,96,144,192,192};
        CHECK(abs((int)value-expected[i])<=1);
    }
    CHECK(fb_uploads==4 && fb_skipped==2);
    // Change the middle, then widen a three-row update in both directions.
    CHECK(fb.packed && fb.shadow_valid);
    CHECK(watch_fb.enabled && watch_fb.polls);
    watch_fb.cool_until=0;
    watch_fb.audit=display_us()+10000000;
    unsigned lo=0,hi=high;
    Dx11FbView sample;
    dx11_glue_fb_view(&sample);
    fb_narrow_rows(&sample,(const uint8_t*)pixels,lo,hi);
    watch_fb.cool_until=0;
    lo=0;hi=high;
    fb_narrow_rows(&sample,(const uint8_t*)pixels,lo,hi);
    CHECK(lo==hi && watch_fb.unchanged);
    pixels[52*wide+2]=0xaa11bb22;
    lo=0;hi=high;
    fb_narrow_rows(&sample,(const uint8_t*)pixels,lo,hi);
    CHECK(lo==48 && hi==56);
    pixels[52*wide+2]=0xc0c0c0c0;
    pixels[30*wide+67]=0xff00aa00;
    note_input(); dirty=1;
    CHECK(dx11_render_frame());
    CHECK(!memcmp(fb.shadow,pixels,wide*high*4));
    pixels[30*wide+64]=0xff002211;
    pixels[31*wide+7]=0xff005566;
    pixels[32*wide+127]=0xff009988;
    note_input(); dirty=1;
    CHECK(dx11_render_frame());
    CHECK(!memcmp(fb.shadow,pixels,wide*high*4));
    input_until=0;
    dx11_wndproc(nullptr, WM_KEYDOWN, VK_CONTROL, 0x1d0000);
    dx11_wndproc(nullptr, WM_KEYDOWN, VK_CONTROL, 0x401d0000);
    dx11_wndproc(nullptr, WM_KILLFOCUS, 0, 0);
    dx11_wndproc(nullptr, WM_KEYUP, VK_CONTROL, 0xc01d0000);
    CHECK(downs==1 && ups==1);
    input_until=0;
    printf("Partial updates and focus release passed\n");
    // Reuse the 64x48 output. A 64x32 and a 32x48 guest both need bars.
    // Non-uniform colours detect wrong UV origin even if the bars look right.
    for(int t=0;t<4;t++){
        order=t==3?0:1;
        wide=t?32:64; high=t==1?48:32;
        int left=t?16:0,top=t==1?0:8;
        ++gen;
        for(unsigned y=0;y<high;y++)for(unsigned x=0;x<wide;x++){
            const unsigned k=20+x+2*y;
            pixels[y*wide+x]=order ? k+(89u<<8)+(161u<<16) : (k<<16)+(89u<<8)+161u;
        }
        dirty=0;
        CHECK(dx11_render_frame());
        dx11.context->CopyResource(read,out);
        D3D11_MAPPED_SUBRESOURCE m;
        CHECK(SUCCEEDED(dx11.context->Map(read,0,D3D11_MAP_READ,0,&m)));
        for(int y=0;y<48;y++)for(int x=0;x<64;x++){
            unsigned char *c=(unsigned char*)m.pData+y*m.RowPitch+4*x;
            int u=x-left,v=y-top;
            int expected=(u<0||v<0||u>=(int)wide||v>=(int)high)?0:20+u+2*v;
            CHECK(c[0]==expected);
            CHECK(c[1]==(expected?89:0));
            CHECK(c[2]==(expected?161:0));
        }
        dx11.context->Unmap(read,0);
        mx=my=-1;
        dx11_mouse_move((HWND)1,0,0);
        CHECK(mx==-1 && my==-1);
        dx11_mouse_move((HWND)1,left,top);
        CHECK(mx==0 && my==0);
        dx11_mouse_move((HWND)1,left+wide-1,top+high-1);
        CHECK(mx==(int)wide-1 && my==(int)high-1);
        printf("Borders, gradient and tablet corners passed for %ux%u\n",wide,high);
    }
    // Shrink while the raw frame is held. A stale mip chain will be grey.
    cw=24;ch=24;dirty=0;
    CHECK(dx11_render_frame());
    dx11.context->CopyResource(read,out);
    D3D11_MAPPED_SUBRESOURCE m;
    CHECK(SUCCEEDED(dx11.context->Map(read,0,D3D11_MAP_READ,0,&m)));
    unsigned char *point=(unsigned char*)m.pData+12*m.RowPitch+12*4;
    CHECK(point[1]==89 && point[2]==161);
    dx11.context->Unmap(read,0);
    cw=64;ch=48;
    CHECK(dx11_render_frame());
    printf("Held-frame native to fit and back passed\n");
    Dx11FbView vv;
    dx11_glue_fb_view(&vv);
    current.img_w=current.img_h=current.w=current.h=2;
    current.disp_w=wide;current.disp_h=high;
    current.argb=sprite;current.generation=1;
    dx11_draw_pointer(&vv);
    CHECK(ptr.uploads==1);
    current.x=5;current.generation++;
    dx11_draw_pointer(&vv);
    CHECK(ptr.uploads==1 && ptr.x==5);
    sprite[1]=0xff123456;current.generation++;
    dx11_draw_pointer(&vv);
    CHECK(ptr.uploads==2);
    printf("Cursor position and image updates passed\n");
    GuestView a=guest_view({0,0,800,600},1920,1080);
    CHECK(a.w==800 && a.h==450 && a.x==0 && a.y==75);
    GuestView b=guest_view({0,0,1920,1080},800,600);
    CHECK(b.w==800 && b.h==600 && b.x==560 && b.y==240);
    CHECK(guest_coord(1439,1440,800)==799);
    CHECK(guest_coord(-15,1440,800)==0);
    CHECK(guest_coord(5000,1440,800)==799);
    CHECK(guest_coord(0,1,800)==400);
    CHECK(guest_view({0,0,0,0},800,600).w==0);
    for(int w=1;w<=2500;w+=7)for(int h=1;h<=1350;h+=5){
        GuestView g=guest_view({0,0,w,h},1920,1080);
        CHECK(g.w>=1 && g.w<=w && g.h>=1 && g.h<=h);
        CHECK(g.w<=1920 && g.h<=1080);
        if(w>=1920 && h>=1080){ CHECK(g.w==1920 && g.h==1080); }
        else { CHECK(g.w==w || g.h==h); }
        CHECK(abs(w-g.w-2*g.x)<=1 && abs(h-g.h-2*g.y)<=1);
        CHECK(abs(g.w*9-g.h*16)<=9);
    }
    CHECK(VirtualFree(pixels,0,MEM_RELEASE));
    return 0;
}
