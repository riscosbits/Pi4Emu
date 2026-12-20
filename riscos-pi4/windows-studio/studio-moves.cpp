// Offscreen D3D11 checks. Compile with the same flags as studio-draw.cpp.
#define main original_draw_checks
#include "studio-draw.cpp"
#undef main
#include <vector>
#include <chrono>

static int exercise(unsigned width, unsigned height, unsigned w, unsigned h)
{
    std::vector<unsigned> storage((size_t)width * height);
    pixels = storage.data();
    wide = width;
    high = height;
    ++gen;
    Dx11FbView v;
    dx11_glue_fb_view(&v);
    CHECK(fb_build_pipeline(&v));
    watch_fb.enabled = 0;
    unsigned held = 0;
    bool pending = false;
    auto upload = [&]() { return fb_upload_packed(&v, false, pending, held); };
    auto pos = [](unsigned x, unsigned y) { return pixels + (size_t)y * wide + x; };
    unsigned x = 117, y = 124;
    auto shift = [&](unsigned sx, unsigned sy, unsigned tx, unsigned ty, bool hint) {
        for (unsigned j = 0; j < h; ++j) {
            unsigned k = ty > sy ? h - 1 - j : j;
            memmove(pos(tx,ty+k), pos(sx,sy+k), w*4);
        }
        if (hint) dx11_note_copy((uintptr_t)pos(sx,sy), (uintptr_t)pos(tx,ty), w*4, h, wide*4);
    };
    D3D11_TEXTURE2D_DESC d = {};
    d.Width=wide; d.Height=high; d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
    d.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
    d.Usage=D3D11_USAGE_STAGING;
    d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    ID3D11Texture2D *read = nullptr;
    CHECK(SUCCEEDED(dx11.device->CreateTexture2D(&d,nullptr,&read)));
    auto correct = [&]() -> bool {
        if (memcmp(pixels, fb.shadow, storage.size()*4)) return false;
        dx11.context->CopySubresourceRegion(read,0,0,0,0,fb.decoded,0,nullptr);
        D3D11_MAPPED_SUBRESOURCE m;
        if (FAILED(dx11.context->Map(read,0,D3D11_MAP_READ,0,&m))) return false;
        bool ok = true;
        for (unsigned j = 0; j < high; ++j) {
            if (memcmp(pos(0,j),(char *)m.pData + j*m.RowPitch,wide*4)) ok = false;
        }
        dx11.context->Unmap(read,0);
        return ok;
    };
    for (size_t i=0; i<storage.size(); ++i) pixels[i]=(unsigned)i*2654435761u;
    CHECK(upload() && correct());
    unsigned start = gpu_moves;
    shift(x,y,x+14,y+17,true);
    *pos(30,30)=1; *pos(width-27,height-4)=2;
    CHECK(upload() && correct() && gpu_moves==start+1);
    shift(x+14,y+17,x,y,true);
    CHECK(upload() && correct() && gpu_moves==start+2);
    shift(x,y,x+13,y,true);
    CHECK(upload() && correct() && gpu_moves==start+3);
    shift(x+13,y,x,y,true);
    *pos(x+30,y+20)^=0x112233; // guest painted over the DMA
    CHECK(upload() && correct() && gpu_moves==start+3);
    dx11_note_copy(0,1,w*4,h,wide*4);
    *pos(0,0)^=1; *pos(wide-1,high-1)^=1;
    CHECK(upload() && correct() && gpu_moves==start+3);
    if (fb.auto_mips) {
        fb_fit_view({0,0,(int)wide-1,(int)high-1});
        CHECK(fb.fit_mips && fb.fit_levels==2);
        fb_fit_view({0,0,(int)wide/4,(int)high/4});
        CHECK(fb.fit_levels==3);
    }
    for (unsigned pass=0; pass<4; ++pass) {
        const bool hint = pass==1 || pass==2;
        const unsigned frames = 36;
        uint64_t bytes = host_upload_bytes;
        unsigned moves = gpu_moves;
        auto t=std::chrono::steady_clock::now();
        for (unsigned i=0; i<frames; ++i) {
            shift(x,y+16,x,y,hint);
            for (unsigned k=0; k<16; ++k) {
                for (unsigned col=0; col<w; ++col)
                    *pos(x+col,y+h+k) = ((i+1)*331u+k*11+col)*2654435761u;
            }
            CHECK(upload());
        }
        D3D11_QUERY_DESC q={D3D11_QUERY_EVENT,0};
        ID3D11Query *fence=nullptr;
        CHECK(SUCCEEDED(dx11.device->CreateQuery(&q,&fence)));
        dx11.context->End(fence);
        dx11.context->Flush();
        HRESULT result;
        while ((result=dx11.context->GetData(fence,nullptr,0,0))==S_FALSE) Sleep(0);
        double ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-t).count();
        fence->Release();
        CHECK(result==S_OK && correct() && gpu_moves-moves==(hint?frames:0));
        printf("%ux%u %ux%u %s %.3f ms, %llu bytes/frame, %u GPU moves\n",
               width,height,w,h,hint?"reuse":"upload",ms/frames,
               (unsigned long long)((host_upload_bytes-bytes)/frames),gpu_moves-moves);
    }
    read->Release();
    fb_release_pipeline();
    return 0;
}

int main(int argc, char **)
{
    D3D_FEATURE_LEVEL fl;
    HRESULT hr = D3D11CreateDevice(nullptr,argc>1?D3D_DRIVER_TYPE_WARP:D3D_DRIVER_TYPE_HARDWARE,
                                   nullptr,0,nullptr,0,D3D11_SDK_VERSION,&dx11.device,&fl,&dx11.context);
    CHECK(SUCCEEDED(hr));
    printf("%s feature level %x\n",argc>1?"WARP":"Hardware",fl);
    CHECK(!exercise(1920,1080,728,219));
    CHECK(!exercise(3840,2160,2100,1250));
    return 0;
}
