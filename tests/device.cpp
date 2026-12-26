#include "geometry.hpp"
#include <epoxy/gl.h>
#include <png.h>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include <thread>

using bw::require;
using Bytes=std::vector<uint8_t>;
namespace {
Bytes read(const char* path) {
    std::ifstream stream(path,std::ios::binary);
    require(bool(stream),"missing fixture");
    return Bytes(std::istreambuf_iterator<char>(stream),{});
}
void check(int code) {
    if(!code) return;
    uint8_t message[2048]{};
    size_t n=bw_message(message,sizeof(message));
    throw std::runtime_error(std::string((char*)message,n));
}
void geometry(const Bytes& doc) {
    auto m=bw::load_glb(doc,"#factor");
    auto v=bw::load_glb(doc,"=Tile.vertex");
    auto mirror=bw::load_glb(doc,"#mirrored");
    require(m.parts.size()==1 && v.parts.size()==1 && mirror.parts.size()==1,"expected a unique part");
    auto& p=m.parts[0];
    require(p.material==2049 && p.vertices.size()==4 && p.indices.size()==6,"material or node index");
    require(p.samplers[0].s==10497 && p.samplers[0].t==33071 && p.samplers[0].min_filter==9729,"sampler");
    require(p.surface.color.x==.048f && v.parts[0].vertices[0].color.x==.048f,"lost tint");
    require(p.vertices[0].sign==-1 && mirror.parts[0].vertices[0].sign==1,"tangent handedness");
    require(p.indices[1]==1 && mirror.parts[0].indices[1]==2,"mirrored winding");
    require(m.images.size()==3 && m.images[p.maps[0]].rgba[0]==224 && m.images[p.maps[1]].rgba[0]==128 &&
            m.images[p.maps[2]].rgba[1]==121 && p.maps[0]==p.maps[3],"PNG sample values or shared binding");
    std::cout<<"GLB factors and linear vertex colour, tagged PNG, UVs, handedness, sampler and IDs passed\n";
}

void verify_pixels(uint64_t id,const char* name,size_t width=800,size_t height=200) {
    png_image image{};
    image.version=PNG_IMAGE_VERSION;
    require(png_image_begin_read_from_file(&image,name),"missing pixel control");
    require(image.width==width && image.height==height,"wrong pixel dimensions");
    image.format=PNG_FORMAT_RGBA;
    Bytes expected(PNG_IMAGE_SIZE(image));
    require(png_image_finish_read(&image,nullptr,expected.data(),0,nullptr),"could not decode pixel control");
    png_image_free(&image);
    Bytes out(expected.size()+2,0x5a);
    auto* pixels=out.data()+1;
    const auto count=expected.size();
    require(bw_pixels(id,nullptr,count)!=0 && bw_pixels(id,pixels,count-1)!=0 &&
            bw_pixels(id,pixels,count+1)!=0 && out==Bytes(count+2,0x5a),"accepted or touched invalid output");
    for(int repeat=0;repeat<2;++repeat) {
        // A pick leaves a different read attachment bound.
        BwHit hit{};
        check(bw_pick(id,0,0,&hit));
        check(bw_pixels(id,pixels,count));
        require(out.front()==0x5a && out.back()==0x5a &&
                std::memcmp(pixels,expected.data(),count)==0,"display pixels differ from PNG");
        pixels[0]^=0xff;
    }
}

void verify_png(bool overlay=false,bool dot=false,bool lit=false) {
    png_image image{};
    image.version=PNG_IMAGE_VERSION;
    require(png_image_begin_read_from_file(&image,lit?"lit.png":overlay?"hud.png":dot?"dot.png":"tint.png"),"missing output");
    require(image.width==800 && image.height==200,"unexpected resolution");
    image.format=PNG_FORMAT_RGB;
    Bytes bytes(PNG_IMAGE_SIZE(image));
    require(png_image_finish_read(&image,nullptr,bytes.data(),0,nullptr),"PNG output decode");
    png_image_free(&image);
    if(overlay) {
        int pos=3*(800*45+100);
        require(bytes[pos]>250 && bytes[pos+1]<3 && bytes[pos+2]<3,"expected opaque red pixel in upper left");
        pos=3*(800*45+140);
        require(std::abs(int(bytes[pos])-188)<=2 && bytes[pos+1]<3 &&
                std::abs(int(bytes[pos+2])-188)<=2,"incorrect linear alpha composition or triangle order");
    }
    if(lit) return;
    const float tint[]={.048f,.154f,.19f};
    const uint8_t rgb[]={224,199,128};
    for(int i=0;i<4;++i) {
        for(int c=0;c<3;++c) {
            float x=std::pow((rgb[c]/255.f+.055f)/1.055f,2.4f)*tint[c];
            if(i==2) x*=tint[c];
            if(dot && !i) {
                float blend=x*.75f+(c==0?.25f:0.f);
                float encoded=1.055f*std::pow(blend,1.f/2.4f)-.055f;
                require(std::abs(int(bytes[3*(800*77+100)+c])-int(std::round(255*encoded)))<=1,
                        "one-subsample foreground failed scene-linear resolve");
            }
            float srgb=x<=.0031308f?12.92f*x:1.055f*std::pow(x,1.f/2.4f)-.055f;
            int expected=int(std::round(255*srgb));
            int actual=bytes[3*(800*100+100+200*i)+c];
            std::cout<<actual<<(c==2?" | ":",");
            require(std::abs(actual-expected)<=1,"wrong linear factor or colour transfer");
        }
    }
    std::cout<<"albedo passed\n";
}

void run(uint32_t flags) {
    auto input=read("tint.glb");
    auto bad=read("duplicate.glb");
    geometry(input);
    require(bw_open(bw_abi()+1,800,200,flags)==0,"accepted wrong native version");
    require(!bw_open(bw_abi(),4096,4096,flags|32u),"accepted oversized supersample grid");
    require(!bw_open(bw_abi(),640,360,flags|96u),"accepted combined edge modes");
    auto id=bw_open(bw_abi(),800,200,flags);
    if(!id) check(1);
    try {
        auto bridge=[&](const Bytes& b,const char *name) {
            return bw_glb(id,1,b.data(),b.size(),(const uint8_t*)name,std::strlen(name));
        };
        Bytes raw(800*200*4,0x5a);
        auto stale=[&] {
            require(bw_pixels(id,raw.data(),raw.size())!=0 && raw==Bytes(raw.size(),0x5a),
                    "stale or modified output pixels");
        };
        stale();
        bool isolated=false;
        std::thread thread([&] {
            isolated=bw_clear(id)!=0 && bw_seal_assets(id)!=0 && bw_rewind(id)!=0 &&
                     !bw_open(bw_abi(),64,64,flags);
        });
        thread.join();
        require(isolated,"must reject cross-thread use or a second device");
        check(bridge(input,"Tile."));
        require(bridge(input,"#absent")!=0 && bridge(bad,"#factor")!=0,"invalid stable IDs accepted");
        BwVertex vertices[4]{};
        for(auto& v:vertices) { v.normal.z=1; v.sign=1; v.color={1,1,1}; v.alpha=1; }
        vertices[1].position.x=1; vertices[1].u=1;
        vertices[2].position.y=1; vertices[2].v=1;
        vertices[3].position.y=-1; vertices[3].v=1;
        uint32_t triangles[]={0,1,2,0,3,1,0,1,4};
        auto seam=bw::mesh(vertices,{triangles,6},{});
        require(seam.parts[0].vertices.size()==6,"shared UV seam needs split tangent signs");
        BwSurface surface{};
        require(bw_mesh(id,1,vertices,4,triangles,9,&surface)!=0,"accepted later invalid index");
        BwView view{{{0,0,1},{0,0,0},{0,1,0},.92729522f,.02f,100},
            {0,0,1},{1,1,1},{1,1,1},1,0,0,4,16,{},{}};
        BwInstance item{0xf000000100000007ull,1,{{},{0,0,0,1},{},1},{1,1,1},1,0};
        for(int i=0;i<6;++i) check(bw_draw(id,&view,&item,1));
        BwHit hit{};
        BwInstance missing[]={item,item};
        missing[1].asset=99999;
        for(int i=0;i<5;++i)
            require(bw_draw(id,&view,missing,2)!=0,"accepted draw with missing second mesh");
        require(bw_pick(id,100,100,&hit)!=0 && bw_capture(id,(const uint8_t*)"stale.png",9)!=0,
                "failed draw exposed stale frame");
        stale();
        check(bw_draw(id,&view,&item,1));
        require(bw_draw(id,nullptr,&item,1)!=0 && bw_pick(id,100,100,&hit)!=0,
                "invalid draw exposed previous frame");
        // Leave a known error on the context. The renderer observes it at check("frame")
        // after submitting the real frame, before publishing or swapping its result.
        for(int i=0;i<4;++i) {
            glEnable(GL_INVALID_ENUM);
            require(bw_draw(id,&view,&item,1)!=0,"accepted draw with injected GL error");
            uint8_t detail[256]{};
            auto length=bw_message(detail,sizeof(detail));
            require(std::string((char*)detail,length).starts_with("frame: GL error "),
                    "injected error did not reach end of render submission");
            require(bw_pick(id,100,100,&hit)!=0,"readback allowed after failed submission");
            stale();
        }
        check(bw_draw(id,&view,&item,1));
        for(int i=0;i<4;++i) {
            check(bw_pick(id,100+i*200,100,&hit));
            require(hit.instance==item.id && hit.material==2049u+unsigned(i%3),"pick or material ID precision");
            require(hit.depth>0 && hit.depth<1 && hit.normal.z>.99f,"expected nonzero depth and +Z normal");
        }
        require(bw_pick(id,800,0,&hit)!=0,"accepted an out-of-bounds pixel");
        check(bw_capture(id,(const uint8_t*)"tint.png",8));
        verify_png();
        bool refused=false;
        std::thread reader([&] {
            uint8_t detail[256]{};
            const int rc=bw_pixels(id,raw.data(),raw.size());
            const auto n=bw_message(detail,sizeof detail);
            refused=rc!=0 && std::string((char*)detail,n)=="device closed or wrong owner thread";
        });
        reader.join();
        require(refused && raw==Bytes(raw.size(),0x5a),"foreign thread read a completed frame");
        verify_pixels(id,"tint.png");
        // Only the upper-right of four subsamples sees this nearer, tilted red chip.
        // The single centre sample misses it. A lower-left read or inverted y is wrong.
        BwVertex chip[4]{};
        for(unsigned j=0;j<4;++j) {
            float px=100.75f+((j&1)?.18f:-.18f);
            float py=77.25f+((j&2)?.18f:-.18f);
            chip[j].position={(px-400)/400,(100-py)/400,.5f};
            chip[j].normal={.6f,0,.8f};
            chip[j].sign=1;
            chip[j].color={1,0,0};
            chip[j].alpha=1;
        }
        const uint32_t chip_order[]={0,2,1,1,2,3};
        BwSurface ceramic{{1,1,1},.5f,{},0,0,0};
        check(bw_mesh(id,2,chip,4,chip_order,6,&ceramic));
        BwInstance pair[]={item,item};
        pair[1].asset=2;
        pair[1].id=0xcafef00d00000002ull;
        check(bw_draw(id,&view,pair,2));
        check(bw_pick(id,100,77,&hit));
        if(flags&32) {
            require(hit.instance==pair[1].id && hit.material==1 && hit.depth>.039 && hit.depth<.041 &&
                    std::abs(hit.normal.x-.6f)<.002 && std::abs(hit.normal.z-.8f)<.002,"wrong subsample ID or geometry");
            check(bw_capture(id,(const uint8_t*)"dot.png",7));
            verify_png(false,true);
        } else require(hit.instance==item.id && hit.material==2049,"centre sample hit quarter pixel");
        check(bw_pick(id,100,78,&hit));
        require(hit.instance==item.id,"subsample escaped the owning pixel");
        BwStatus before{},after{};
        BwInput sample{};
        require(bw_wait(id,1,&sample)!=0,"accepted event wait on an offscreen device");
        check(bw_wait(id,0,&sample));
        check(bw_status(id,&before));
        const BwOverlay hud[]={{60,20,{1,0,0},1},{220,20,{1,0,0},1},{130,95,{1,0,0},1},
                               {118,20,{0,0,1},.5},{220,20,{0,0,1},.5},{142,95,{0,0,1},.5}};
        const uint32_t order[]={0,1,2,3,5,4,6,0,1};
        check(bw_overlay(id,hud,6,order,6));
        require(bw_pick(id,100,45,&hit)!=0,"stale frame after overlay");
        stale();
        require(bw_overlay(id,hud,6,order,9)!=0,"accepted out-of-range overlay index");
        check(bw_draw(id,&view,&item,1));
        check(bw_pick(id,100,45,&hit));
        require(hit.instance==item.id,"overlay affected world picking");
        check(bw_capture(id,(const uint8_t*)"hud.png",7));
        verify_png(true);
        verify_pixels(id,"hud.png");
        // A lit triangle runs through the optional edge filter before the same
        // screen-space overlay. The albedo diagnostic intentionally bypasses it.
        constexpr float positions[][2]={{70,15},{70,185},{180,139}};
        for(int k=0;k<3;++k)
            chip[k].position={(positions[k][0]-400)/400,(100-positions[k][1])/400,.5f};
        const uint32_t face[]={0,1,2};
        check(bw_mesh(id,2,chip,3,face,3,&ceramic));
        BwView lit=view;
        lit.style=0;
        check(bw_draw(id,&lit,pair,2));
        check(bw_pick(id,106,110,&hit));
        require(hit.instance==pair[1].id && hit.material==1,"lit edge lost foreground ID");
        check(bw_pick(id,172,65,&hit));
        require(hit.instance==item.id && hit.material==2049,"lit edge changed a background hit");
        check(bw_capture(id,(const uint8_t*)"lit.png",7));
        verify_png(true,false,true);
        verify_pixels(id,"lit.png");
        check(bw_status(id,&after));
        require(before.now_ns<=after.now_ns && after.now_ns!=0 && !after.swap_interval &&
                !after.queued_frames,"invalid offscreen status");
        check(bw_overlay(id,nullptr,0,nullptr,0));
        check(bw_draw(id,&view,&item,1));
        require(bw_capture(id,(const uint8_t*)"hud.png",7)!=0,"capture overwrote an earlier frame");
        check(bw_capture(id,(const uint8_t*)"clean.png",9));
        require(read("tint.png")==read("clean.png"),"stale UI after clear");
        require(bw_rewind(id)!=0,"unsealed rewind accepted");
        check(bw_pick(id,100,100,&hit));
        check(bw_drop_asset(id,2));
        check(bw_seal_assets(id));
        require(bw_seal_assets(id)!=0 && bw_drop_asset(id,1)!=0 &&
                bridge(input,"Tile.")!=0 && bw_mesh(id,1,chip,3,face,3,&ceramic)!=0,
                "accepted a change to the immutable bank");
        for(int pass=0;pass<3;++pass) {
            check(bw_mesh(id,2,chip,3,face,3,&ceramic));
            check(bw_overlay(id,hud,6,order,6));
            check(bw_draw(id,&lit,pair,2));
            check(bw_draw(id,&view,pair,2));
            check(bw_rewind(id));
            require(bw_pick(id,100,100,&hit)!=0 && bw_capture(id,(const uint8_t*)"stale.png",9)!=0,
                    "rewind left a readable frame");
            stale();
            require(bw_draw(id,&view,pair,2)!=0 && bw_drop_asset(id,2)!=0,
                    "transient mesh survived rewind");
            check(bw_draw(id,&view,&item,1));
            check(bw_pick(id,100,100,&hit));
            require(hit.instance==item.id,"rewind lost retained geometry");
        }
        check(bw_capture(id,(const uint8_t*)"again.png",9));
        require(read("tint.png")==read("again.png"),"drawing after rewind changed the image");
        for(int i=0;i<6;++i) check(bw_draw(id,&view,&item,1));
        check(bw_clear(id));
        require(bw_pick(id,0,0,&hit)!=0 && bw_capture(id,(const uint8_t*)"stale.png",9)!=0,
                "stale frame after clear");
        stale();
        require(bw_rewind(id)!=0 && bw_draw(id,&view,&item,1)!=0,"stale asset or seal after clear");
        check(bridge(input,"Tile."));
        for(int i=0;i<6;++i) check(bw_draw(id,&view,&item,1));
        check(bw_close(id));
        require(bw_close(id)!=0,"stale device token");
        stale();
    } catch(...) {
        bw_close(id);
        throw;
    }
    auto next=bw_open(1,65,63,flags);
    require(next && next!=id && bw_clear(id)!=0,"old device token reused");
    const BwOverlay ui[]={{0,0,{1,0,0},1},{65,0,{0,1,0},1},{0,63,{0,0,1},1}};
    const uint32_t ix[]={0,1,2};
    check(bw_overlay(next,ui,3,ix,3));
    BwView sky{{{0,0,1},{0,0,0},{0,1,0},.9f,.02f,100},{0,1,0},{},{.1f,.15f,.2f},1,0,0,4,0,{},{}};
    check(bw_draw(next,&sky,nullptr,0));
    check(bw_capture(next,(const uint8_t*)"odd.png",7));
    verify_pixels(next,"odd.png",65,63);
    check(bw_close(next));
    std::cout<<"RGBA readback matches HUD, lit and odd PNGs, invalid buffers and stale draws refused\n";
}
}

int main(int argc,char** argv) {
    uint32_t flags=4;
    for(int i=1;i<argc;++i) {
        std::string option=argv[i];
        if(option=="--software") flags=(flags&~4u)|16u;
        else if(option=="--quality") flags|=32u;
        else if(option=="--smooth") flags|=64u;
        else return 2;
    }
    try { run(flags); }
    catch(const std::exception& e) { std::cerr<<e.what()<<"\n"; return 1; }
}
