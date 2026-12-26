// Exercise planar reflection and compare what the camera and the picker see.
#include "geometry.hpp"
#include <epoxy/gl.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <iostream>
#include <limits>
#include <vector>

namespace {
using bw::require;
using Pixel=std::array<unsigned char,4>;
using Image=std::vector<Pixel>;
constexpr int width=259,height=159;
constexpr uint64_t id=(uint64_t(23)<<32)+17;

void check(int rc) {
    if(!rc) return;
    uint8_t message[2048]{};
    auto n=bw_message(message,sizeof(message));
    throw std::runtime_error(std::string(reinterpret_cast<char*>(message),n));
}

void quad(uint64_t device,uint64_t asset,bool floor,bool reverse=false) {
    BwVertex vertices[4]{};
    for(int i=0;i<4;++i) {
        float x=(i&1)?1.f:-1.f,y=(i&2)?1.f:-1.f;
        auto p=floor?BwVec3{16*x,0,-14-14*y}:BwVec3{x*.61f,y*.62f,0};
        vertices[i]={p,floor?BwVec3{0,1,0}:BwVec3{0,0,1},0,0,{1,0,0},1,{1,1,1},1};
    }
    uint32_t indices[]={0,1,2,2,1,3};
    if(reverse) std::reverse(std::begin(indices),std::end(indices));
    BwSurface m{{.05f,.07f,.08f},.4f,{0,0,0},0,0,0};
    if(!floor) m.emission={2.5f,.65f,.33f};
    check(bw_mesh(device,asset,vertices,4,indices,6,&m));
}

Image picture() {
    Image pixels(width*height);
    glReadBuffer(GL_COLOR_ATTACHMENT0);
    glReadPixels(0,0,width,height,GL_RGBA,GL_UNSIGNED_BYTE,pixels.data());
    require(glGetError()==GL_NO_ERROR,"pixel read failed");
    return pixels;
}

Pixel at(const Image& p,int x,int y) { return p.at((height-1-y)*width+x); }

void state() {
    GLint winding=0;
    glGetIntegerv(GL_FRONT_FACE,&winding);
    require(winding==GL_CCW && !glIsEnabled(GL_CLIP_DISTANCE0),"reflection changed draw state");
}

void probe(uint64_t d) {
    BwView view{{{0,1.1f,0},{0,0,-4.4f},{0,1,0},.85f,.04f,8.f},
                {0,1,0},{},{.26f,.44f,.66f},1,0,0,6,0,{},{}};
    BwWater water{id,0,0,.33f,1,{.012f,.068f,.125f},0};
    BwInstance items[]={{id,1,{{},{0,0,0,1},{},1},{1,1,1},1,0},
                        {3,2,{{0,1.1f,-6},{0,0,0,1},{},1},{1,1,1},1,0}};
    auto load=[&] { quad(d,1,true); quad(d,2,false); };
    auto render=[&](int n=2) {
        check(bw_draw_water(d,&view,items,n,&water));
        state();
        return picture();
    };
    auto rigid=[&] {
        check(bw_draw(d,&view,items,2));
        state();
        return picture();
    };
    auto hit=[&](int x,int y) {
        BwHit h{};
        check(bw_pick(d,x,y,&h));
        return h;
    };
    const int cx=width/2,reflect_y=height*5/8;
    auto rejected=[&] {
        BwHit result{};
        require(bw_draw_water(d,&view,items,2,&water)!=0,"accepted invalid water draw");
        state();
        require(bw_pick(d,cx,reflect_y,&result)!=0,"stale frame after rejected water");
    };
    load();
    const auto ordinary=rigid();
    auto original=hit(cx,reflect_y);
    require(original.instance==id,"invalid ordinary water ID");
    const auto open=render(1);
    water.foam=1;
    require(open==render(1),"far clipping plane generated foam on empty water");
    water.foam=0;
    const auto mirror=render();
    const auto surface=hit(cx,reflect_y);
    require(surface.instance==id && surface.depth==original.depth && surface.normal.y>.99f,
            "the mirror changed the pick or depth");
    require(hit(cx,height/4).instance==3,"reflected object missing in direct view");
    const Pixel base=at(open,cx,reflect_y), reflected=at(mirror,cx,reflect_y);
    std::cout<<"reflected red "<<int(base[0])<<" -> "<<int(reflected[0])<<"\n";
    require(int(reflected[0])-base[0]>25,"reflected object invisible");
    require(mirror==render(),"reflection did not repeat");
    require(open==render(1),"removed object still has a reflection");
    require(mirror==render(),"returning object missing from mirror");
    require(ordinary==rigid(),"water persisted across views");
    // Loading a mirror and failing on a later pass must restore winding and clipping.
    glEnable(GL_INVALID_ENUM);
    rejected();
    require(ordinary==rigid(),"ordinary draw failed after injected reflection error");
    require(mirror==render(),"reflection failed after injected error");
    water.instance=77;
    rejected();
    water.instance=3;
    rejected();
    water.instance=id;
    water.level=.1f;
    rejected();
    water.level=0;
    water.slope=std::numeric_limits<float>::quiet_NaN();
    rejected();
    water.slope=0;
    view.camera.eye.y=-1.f;
    rejected();
    view.camera.eye.y=1.1f;
    // Camera roll and a second view must not change the first view after returning.
    view.camera.up.x=.2f;
    require(render()!=mirror,"camera roll ignored");
    view.camera.up.x=0;
    require(render()==mirror,"camera change leaked");
    // A stationary highlight crosses a subpixel reflection boundary. An empty
    // neighbouring texel represents sky, never opaque black.
    // Modest contrast exposes a black contribution at partial coverage.
    items[1].emission_scale=.15f;
    auto solid=render();
    require(at(solid,cx,reflect_y)[0]>base[0]+4,"weak fringe test contrast");
    int worst=0;
    for(int i=-10;i<=10;++i) {
        items[1].pose.position.x=.61f+.014f*i;
        auto p=render();
        for(int x=cx-7;x<=cx+7;x++)
            worst=std::max(worst,int(at(open,x,reflect_y)[0])-at(p,x,reflect_y)[0]);
    }
    std::cout<<"red undershoot "<<worst<<"\n";
    require(worst<=2,"black fringe against the sky");
    items[1].emission_scale=1;
    // Put a bright panel between the virtual eye and the water, outside the
    // direct view so it cannot also change the sampled bottom depth.
    items[1].pose.position={0,-.87f,-1};
    auto deep=render();
    require(at(deep,cx,reflect_y)==at(open,cx,reflect_y),"submerged geometry appeared above water");
    items[1].pose.position={0,1.1f,-6};
    // Exercise local light, fog and cache reset in the reflected camera.
    items[1].emission_scale=0;
    const int unlit=at(render(),cx,reflect_y)[0];
    BwLamp lamp{{0,1,-5},{170,12,4},.08f,4,1};
    check(bw_lights(d,&lamp,1));
    const auto lamp_view=render();
    require(at(lamp_view,cx,reflect_y)[0]>unlit+30 && lamp_view==render(),"reflected lamp missing");
    view.fog=.15f;
    require(render()!=lamp_view,"fog ignored");
    view.fog=0;
    check(bw_lights(d,nullptr,0));
    require(at(render(),cx,reflect_y)[0]==unlit,"removed reflected lamp visible");
    items[1].emission_scale=1;
    water.slope=.052f;
    auto waves=render();
    view.time_seconds=.23f;
    require(waves!=render(),"water time ignored");
    view.time_seconds=0;
    view.camera.far_z=2000;
    int peak=0;
    for(int i=-10;i<=10;++i) {
        items[1].pose.position.x=.61f+.014f*i;
        auto motion=render();
        require(hit(cx,reflect_y).instance==id,"moving reflected edge changed the pick");
        peak=std::max(peak,int(at(motion,cx,reflect_y)[0]));
    }
    std::cout<<"moving reflection with far=2000 peak "<<peak<<"\n";
    require(peak>int(base[0])+20,"moving reflected object absent");
    items[1].pose.position.x=0;
    view.camera.far_z=8.f;
    require(waves==render(),"rewinding water changed the result");
    water.slope=0;
    quad(d,1,true,true);
    // Reversing vertices changes interpolation order. One final sRGB code
    // is permitted for this comparison only. Exact repeats still match.
    auto reverse=render();
    size_t different=0;
    for(size_t i=0;i<mirror.size();++i) if(mirror[i]!=reverse[i]) {
        ++different;
        for(int k=0;k<4;k++)
            require(std::abs(int(mirror[i][k])-reverse[i][k])<=1,"winding changed surface colour");
    }
    std::cout<<"winding difference "<<different<<" pixels of "<<mirror.size()<<"\n";
    require(different<=mirror.size()/1000 && hit(cx,reflect_y).instance==id,"water lost on rewind of triangles");
    require(reverse==render(),"reverse winding did not repeat");
    check(bw_clear(d));
    load();
    require(ordinary==rigid() && mirror==render(),"reset lost reflection state");
}

// Look directly down at a submerged deck. Move two overlapping convex
// regions through each other and completely beyond each side of the view.
void openings(uint64_t d,bool quality) {
    check(bw_clear(d));
    BwView view{{{0,3,-5},{0,0,-5},{0,0,-1},.92f,.04f,16.f},
                {0,1,0},{},{.44f,.55f,.72f},1,0,0,8,0,{},{}};
    BwWater water{id,0,.036f,.33f,1,{.012f,.068f,.125f},0};
    BwInstance items[]={{id,1,{{},{0,0,0,1},{},1},{1,1,1},1,0},
                        {id+1,2,{{0,-.45f,0},{0,0,0,1},{},1},{4.5f,.7f,.4f},1,0}};
    auto load=[&] { quad(d,1,true); quad(d,2,true); };
    auto pick=[&](int x) {
        BwHit hit{};
        check(bw_pick(d,x,height/2,&hit));
        return hit;
    };
    auto masked=[&](const std::vector<BwWaterCorner>& dry) {
        check(bw_draw_water_masked(d,&view,items,2,&water,dry.data(),dry.size()));
        state();
        return picture();
    };
    constexpr int cx=width/2,cy=height/2;
    auto reject=[&](const BwWaterCorner* data,size_t n) {
        check(bw_draw_water(d,&view,items,2,&water));
        require(pick(cx).instance==id,"bad control before rejected mask");
        require(bw_draw_water_masked(d,&view,items,2,&water,data,n)!=0,"accepted malformed opening");
        BwHit hit{};
        require(bw_pick(d,0,0,&hit)!=0,"stale water pick after invalid outline");
    };
    auto hitEqual=[](const BwHit& x,const BwHit& y) {
        return x.instance==y.instance && x.material==y.material && x.depth==y.depth &&
               bw::xyz(x.normal)==bw::xyz(y.normal);
    };
    auto box=[](float x,float radius,uint32_t group) {
        // Height is intentionally different at each corner. Ignore it.
        return std::vector<BwWaterCorner>{{{x-radius,-.2f,-5.6f},group},{{x+radius,.21f,-5.6f},group},
                                         {{x+radius,.22f,-4.4f},group},{{x-radius,-.4f,-4.4f},group}};
    };
    load();
    check(bw_draw(d,&view,items,2));
    auto plain=picture();
    check(bw_draw(d,&view,items+1,1));
    auto deck=picture();
    auto beneath=pick(cx);
    require(beneath.instance==id+1,"expected a submerged deck");
    check(bw_draw_water(d,&view,items,2,&water));
    auto full=picture();
    require(full==masked({}) && pick(cx).instance==id,"empty mask differs from uncut water");
    require(at(full,cx,cy)!=at(deck,cx,cy),"insufficient deck contrast");

    auto one=box(0,.38f,33);
    auto cut=masked(one);
    require(hitEqual(pick(cx),beneath) && at(cut,cx,cy)==at(deck,cx,cy),"lost deck in opening");
    std::reverse(one.begin(),one.end());
    require(cut==masked(one),"winding changed opening");
    check(bw_draw_water_masked(d,&view,items,1,&water,one.data(),one.size()));
    require(pick(cx).instance==0 && pick(cx).depth==0,"no sky through empty hole");
    // A shared boundary runs exactly through the centre.
    auto joint=box(-.375f,.375f,2),right=box(.375f,.375f,9);
    joint.insert(joint.end(),right.begin(),right.end());
    require(masked(joint)==masked(box(0,.75f,1)),"seam between adjacent regions");
    std::vector<BwWaterCorner> diagonal{
        {{-.75f,0,-5.6f},3},{{.75f,0,-5.6f},3},{{.75f,0,-4.4f},3},
        {{-.75f,0,-5.6f},8},{{.75f,0,-4.4f},8},{{-.75f,0,-4.4f},8}};
    require(masked(diagonal)==masked(box(0,.75f,1)),"diagonal seam between triangular regions");
    // Two sloping bows. Their bounding boxes overlap on this row. There
    // must still be water between their tips, including at the middle.
    std::vector<BwWaterCorner> bows{
        {{-.48f,0,-5.12f},0},{{-1.06f,0,-4.26f},0},{{.31f,0,-4.26f},0},
        {{.48f,0,-5.12f},4},{{1.06f,0,-4.26f},4},{{-.31f,0,-4.26f},4}};
    auto tapered=masked(bows);
    require(pick(cx).instance==id && pick(cx-25).instance==id+1 && pick(cx+25).instance==id+1,
            "convex water mask reduced to bounding box");
    require(at(tapered,cx,cy)==at(full,cx,cy),"water lost between angled tips");
    // Populate every slot, then shrink and remove the mask without a reset.
    std::vector<BwWaterCorner> many;
    for(uint32_t i=0;i<8;++i) for(int j=0;j<8;++j) {
        float r=j*.78539816f;
        many.push_back({{(7.f-i)+.33f*std::cos(r),0,-5.f+.33f*std::sin(r)},i});
    }
    masked(many);
    require(pick(cx).instance==id+1,"last dry region absent");
    masked(box(1,.25f,7));
    require(pick(cx).instance==id,"old region left behind");
    require(masked(one)==cut && masked({})==full,"empty outline failed after populated draw");
    masked(one);
    check(bw_draw_water(d,&view,items,2,&water));
    require(picture()==full && pick(cx).instance==id,"normal water retained opening");
    view.camera.eye={.3f,1.7f,-2.5f};
    view.camera.target={-.48f,0,-4.93f};
    view.camera.up={0,1,0};
    masked(bows);
    require(pick(cx).instance==id+1,"lost opening through oblique view");
    view.camera.target={0,0,-5};
    masked(bows);
    require(pick(cx).instance==id,"flooded gap between two bows disappeared");
    view.camera.up={0,0,-1};
    view.camera.eye={0,3,-5};
    require(masked(bows)==tapered,"previous view affected mask");
    // All offsets below are binary fractions, including at the far origin.
    auto coverage=[&](float offset) {
        auto dry=box(.125f,.5f,0);
        for(auto& p:dry) p.point.x+=offset;
        for(auto& item:items) item.pose.position.x=offset;
        view.camera.eye.x=view.camera.target.x=offset;
        masked(dry);
        pick(cx);
        const int scale=quality?2:1;
        std::vector<GLuint> row(4*width*scale);
        glReadBuffer(GL_COLOR_ATTACHMENT1);
        glReadPixels(0,cy*scale,width*scale,1,GL_RGBA_INTEGER,GL_UNSIGNED_INT,row.data());
        require(glGetError()==GL_NO_ERROR,"translated opening readback");
        return row;
    };
    auto origin=coverage(0);
    require(coverage(65536.f)==origin,"translated waterline lost precision");
    require(coverage(0)==origin,"return from translated origin failed");
    const float pixel=6.f*std::tan(.46f)/height;
    int checks=0,partial=0;
    for(int t=-12;t<=12;++t) {
        float a=t*.269f,b=-t*.235f;
        auto dry=box(a,.41f,0),other=box(b,.34f,27);
        dry.insert(dry.end(),other.begin(),other.end());
        auto frame=masked(dry);
        // Read the actual integer ID attachment across the entire scanline.
        // A four-sample pick chooses water if any subsample still covers it.
        pick(cx);
        glReadBuffer(GL_COLOR_ATTACHMENT1);
        const int scale=quality?2:1;
        std::array<GLuint,4*width*4> ids{};
        glReadPixels(0,cy*scale,width*scale,scale,GL_RGBA_INTEGER,GL_UNSIGNED_INT,ids.data());
        require(glGetError()==GL_NO_ERROR,"waterline readback");
        for(int x=0;x<width;++x) {
            bool all=true,none=true,clear=true;
            for(int sy=0;sy<scale;sy++) for(int sx=0;sx<scale;sx++) {
                float p=(x-cx+(quality?(.5f*sx-.25f):0))*pixel;
                if(std::abs(std::abs(p-a)-.41f)<.00001f || std::abs(std::abs(p-b)-.34f)<.00001f) {
                    all=none=clear=false;
                    continue;
                }
                bool inside=std::abs(p-a)<.41f || std::abs(p-b)<.34f;
                all=all && inside;
                none=none && !inside;
                auto q=4*((sy*width+x)*scale+sx);
                auto observed=ids[q]|(uint64_t(ids[q+1])<<32);
                require(observed==(inside?id+1:id),"unexpected opening boundary");
                ++checks;
            }
            if(all) require(at(frame,x,cy)==at(deck,x,cy),"deck colour changed inside opening");
            if(none) require(at(frame,x,cy)==at(full,x,cy),"water colour changed outside opening");
            if(clear && !all && !none) {
                require(pick(x).instance==id,"mixed pixel must pick nearer water");
                ++partial;
            }
        }
        auto chosen=pick(cx);
        require(chosen.instance==((std::abs(a)<.4f || std::abs(b)<.33f)?id+1:id),"moving pick mismatch");
        if(std::abs(t)==12) require(frame==full,"offscreen opening left a hole");
    }
    require(quality ? partial>0 : partial==0,"unexpected partial pixel count");
    check(bw_draw(d,&view,items,2));
    require(picture()==plain,"ordinary view changed");
    view.style=16;
    check(bw_draw(d,&view,items,2));
    auto albedo=picture();
    require(masked(one)==albedo,"albedo should show original water geometry");
    view.style=0;
    // Exercise malformed contours, including crossing edges, duplicate endpoints
    // and separated groups sharing an ID. All failures invalidate the picture.
    reject(nullptr,3);
    reject(one.data(),2);
    std::vector<BwWaterCorner> tooMany(65);
    reject(tooMany.data(),tooMany.size());
    auto bad=one;
    bad[0]=bad[1];
    reject(bad.data(),bad.size());
    bad=one;
    std::swap(bad[0],bad[1]);
    reject(bad.data(),bad.size());
    bad=one;
    bad[0].point={0,0,-5.f};
    reject(bad.data(),bad.size());
    bad.clear();
    for(int i:{0,2,4,1,3}) {
        float a=i*1.25663706f;
        bad.push_back({{std::cos(a),0,-5.f+std::sin(a)},0});
    }
    reject(bad.data(),bad.size());
    bad=one;
    bad[1].point.z=std::numeric_limits<float>::quiet_NaN();
    reject(bad.data(),bad.size());
    bad=joint;
    bad.insert(bad.end(),joint.begin(),joint.begin()+4);
    reject(bad.data(),bad.size());
    bad.clear();
    for(int i=0;i<9;++i) {
        auto group=box(0,.4f,i);
        bad.insert(bad.end(),group.begin(),group.end());
    }
    reject(bad.data(),bad.size());
    require(masked(one)==cut,"failed to recover after invalid outlines");
    check(bw_clear(d));
    load();
    require(masked({})==full && masked(one)==cut && hitEqual(pick(cx),beneath),"stale mask after reset");
    std::cout<<"dry regions "<<checks<<" sample checks, "<<partial
             <<" mixed pixels, movement, overlap, reset and ordinary view passed\n";
}
}

int main(int argc,char** argv) {
    const bool cpu=argc==2 && std::string_view(argv[1])=="--software";
    for(auto extra:{0u,32u}) {
        uint64_t d=bw_open(1,width,height,(cpu?16u:4u)|extra);
        try {
            check(!d);
            probe(d);
            openings(d,extra!=0);
        } catch(const std::exception& e) {
            std::cerr<<e.what()<<"\n";
            if(d) bw_close(d);
            return 1;
        }
        if(bw_close(d)) return 1;
    }
    std::cout<<"water native and four-sample passed\n";
}
