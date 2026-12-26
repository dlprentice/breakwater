// A blocker hides a point on the receiver from a lamp but never from the camera.
#include "geometry.hpp"
#include <epoxy/gl.h>
#include <glm/gtc/quaternion.hpp>
#include <array>
#include <iostream>

namespace {
using bw::require;
using glm::vec3;
using glm::quat;
using Pixel=std::array<uint8_t,4>;

void check(int code) {
    if(!code) return;
    uint8_t message[2048]{};
    auto count=bw_message(message,sizeof(message));
    throw std::runtime_error(std::string((char*)message,count));
}

void plane(uint64_t d,uint64_t asset,float half,float dx=0) {
    BwVertex vs[4]{};
    for(int i=0;i<4;++i) {
        float x=i&1?1:0, y=i&2?1:0;
        vs[i]={{dx+(2*x-1)*half,(2*y-1)*half,0},{0,0,1},x,y,{1,0,0},1,{1,1,1},1};
    }
    const uint32_t ix[]={0,1,2,2,1,3};
    const BwSurface surface{{.42f,.42f,.42f},.67f,{},0,0,0};
    check(bw_mesh(d,asset,vs,4,ix,6,&surface));
}

BwInstance instance(uint64_t id,quat q,vec3 pos) {
    return {100+id,id,{bw::pack(q*pos),{q.x,q.y,q.z,q.w},{},1},{1,1,1},1,0};
}

void probe(uint64_t d) {
    BwView view{{{0,0,3},{0,0,0},{0,1,0},.8f,.02f,100},{0,0,1},{},{},1,0,0,4,0,{},{}};
    const quat identity(1,0,0,0);
    BwInstance pair[]={instance(1,identity,{}),instance(2,identity,{.5,0,1})};
    const BwLamp lamp{{1,0,2},{9,1,.2f},.07f,6,1};
    BwLamp plain=lamp;
    plain.shadow=0;
    auto load=[&] { plane(d,1,3); plane(d,2,.18f); };
    auto draw=[&](int count=2) {
        check(bw_draw(d,&view,pair,count));
        Pixel color{};
        glReadBuffer(GL_COLOR_ATTACHMENT0);
        glReadPixels(128,128,1,1,GL_RGBA,GL_UNSIGNED_BYTE,color.data());
        require(glGetError()==GL_NO_ERROR,"cannot read projected light");
        BwHit hit{};
        check(bw_pick(d,128,128,&hit));
        require(hit.instance==101 && hit.material==1,"receiver identity changed");
        return color;
    };
    load();
    const auto dark=draw();
    check(bw_lights(d,&lamp,1));
    BwHit hit{};
    require(bw_pick(d,128,128,&hit)!=0,"stale pick after light change");
    glEnable(GL_INVALID_ENUM);
    require(bw_draw(d,&view,pair,2)!=0,"ignored error on initial shadow setup");
    require(bw_pick(d,128,128,&hit)!=0,"stale pick on shadow failure");
    check(bw_lights(d,&plain,1));
    const auto bright=draw();
    require(bright[0]>dark[0]+80,"no unshadowed light after allocation error");
    check(bw_lights(d,&lamp,1));
    const auto blocked=draw();
    require(blocked[0]<=dark[0]+2 && blocked==draw(),"shadow leaked through solid blocker");
    std::cout<<"centre red off "<<+dark[0]<<" open "<<+bright[0]<<" blocked "<<+blocked[0]<<"\n";
    auto bright_again=[&](Pixel p) { require(std::abs(int(p[0])-bright[0])<=3,"stale or incorrect shadow"); };
    pair[1].pose.position.y=1;
    bright_again(draw());
    pair[1].pose.position.y=0;
    require(draw()==blocked,"returning blocker did not cast");
    bright_again(draw(1));
    require(draw()==blocked,"restored blocker did not cast");
    plane(d,2,.18f,2);
    bright_again(draw());
    plane(d,2,.18f);
    require(draw()==blocked,"replaced blocker did not cast");

    // Keep pose and ID, move the source through a shadow boundary.
    auto moved=lamp;
    moved.position.x=-1;
    check(bw_lights(d,&moved,1));
    bright_again(draw());
    moved.range=1;
    check(bw_lights(d,&moved,1));
    require(draw()==dark,"lamp contributed outside range");
    moved.range=6;
    check(bw_lights(d,&moved,1));
    bright_again(draw());
    moved.range=3.5f;
    check(bw_lights(d,&moved,1));
    auto limited=draw();
    moved.shadow=0;
    check(bw_lights(d,&moved,1));
    require(limited==draw() && limited[0]>dark[0]+60,"stale depth after range change");
    auto bad=lamp;
    bad.radius=0;
    require(bw_lights(d,&bad,1)!=0,"zero radius");
    bad=lamp;
    bad.position.y=std::numeric_limits<float>::quiet_NaN();
    require(bw_lights(d,&bad,1)!=0,"nonfinite light");
    require(draw()==limited,"rejected batch mutated prior list");
    std::array<BwLamp,17> lights;
    lights.fill(lamp);
    for(size_t k=0;k<16;++k) {
        lights[k].shadow=k%4==0;
        if(k!=15) lights[k].intensity={};
    }
    check(bw_lights(d,lights.data(),16));
    bright_again(draw());
    lights[15].shadow=1;
    require(bw_lights(d,lights.data(),16)!=0,"fifth local shadow accepted");
    lights[15].shadow=lights[16].shadow=0;
    require(bw_lights(d,lights.data(),17)!=0,"seventeenth lamp accepted");
    bright_again(draw());
    // Each of the four cube slots alone supplies the visible lamp. All other
    // slots see the opposite side. Keep a non-shadow lamp between cube slots.
    for(int k=0;k<4;++k) {
        for(int side:{-1,1}) {
            for(int i=0;i<8;++i) {
                lights[i]=lamp;
                lights[i].shadow=i%2==0;
                lights[i].position.x=float(i==2*k?side:-side);
                if(i!=2*k) lights[i].intensity={};
            }
            check(bw_lights(d,lights.data(),8));
            if(side<0) bright_again(draw());
            else require(draw()==blocked,"power came from the wrong cube");
            lights[2*k].position.x*=-1;
            check(bw_lights(d,lights.data(),8));
            if(side>0) bright_again(draw());
            else require(draw()==blocked,"moved lamp used the wrong cube");
        }
    }
    for(size_t j=0;j<4;++j) {
        lights[j]=lamp;
        lights[j].intensity=bw::pack(bw::xyz(lamp.intensity)*.25f);
    }
    check(bw_lights(d,lights.data(),4));
    bright_again(draw(1));
    require(draw()==blocked,"combined lamps leaked through blocker");
    check(bw_lights(d,nullptr,0));
    require(draw()==dark,"lamps survived clearing");
    check(bw_lights(d,&plain,1));
    bright_again(draw());
    check(bw_clear(d));
    load();
    require(draw()==dark,"lamps survived reset");
    BwLamp graze{{1,0,.02f},{48,8,1},.07f,6,1};
    check(bw_lights(d,&graze,1));
    auto shallow=draw(1);
    graze.shadow=0;
    check(bw_lights(d,&graze,1));
    auto reference=draw(1);
    std::cout<<"grazing red open "<<+shallow[0]<<" control "<<+reference[0]<<"\n";
    require(reference[0]>dark[0]+30 && std::abs(int(shallow[0])-reference[0])<=2,"grazing receiver self-shadowed");

    // Rotate the entire arrangement so all faces and a cube seam carry the same test.
    const auto around=[](float angle) { return glm::angleAxis(angle,vec3(0,1,0)); };
    const auto tilt=[](float angle) { return glm::angleAxis(angle,vec3(1,0,0)); };
    float seam=glm::quarter_pi<float>()-std::atan(.5f);
    auto corner=around(glm::quarter_pi<float>())*tilt(-std::atan(1.f/std::sqrt(2.f)))*around(-std::atan(.5f));
    for(auto q:{corner,around(.003f)*corner,tilt(-.002f)*corner,around(0),around(1.5708f),around(3.14159f),around(-1.5708f),
                tilt(1.5708f),tilt(-1.5708f),around(seam-.016f),around(seam-.002f),
                around(seam),around(seam+.002f),around(seam+.016f)}) {
        pair[0]=instance(1,q,{});
        pair[1]=instance(2,q,{.5,0,1});
        view.camera.eye=bw::pack(q*vec3(0,0,3));
        view.camera.up=bw::pack(q*vec3(0,1,0));
        moved=lamp;
        moved.position=bw::pack(q*vec3(1,0,2));
        check(bw_lights(d,&moved,1));
        auto unlit=draw();
        require(draw()==unlit,"unstable local shadow");
        auto lit=draw(1);
        require(lit[0]>unlit[0]+80,"missing shadow face or seam");
        require(draw()==unlit,"cached and rebuilt shadows differ");
        moved.shadow=0;
        check(bw_lights(d,&moved,1));
        auto clear=draw(1);
        std::cout<<"face "<<q.x<<","<<q.y<<" open "<<+lit[0]<<" control "<<+clear[0]<<"\n";
        for(int c=0;c<3;++c)
            require(std::abs(int(lit[c])-clear[c])<=2,"unblocked point darkened near a cube edge");
    }
    // Isolate the centre of just the -X face's last corner texel. Cross all
    // three major-axis transitions by moving the light a fraction of a texel.
    const vec3 origin(1,0,2);
    const vec3 source=corner*origin;
    const vec3 toward=glm::inverse(corner)*vec3(-1,-511.f/512,-511.f/512);
    pair[0]=instance(1,corner,{});
    pair[1]=instance(2,corner,origin-toward/toward.z);
    plane(d,2,.00045f);
    view.camera.eye=bw::pack(corner*vec3(0,0,3));
    view.camera.up=bw::pack(corner*vec3(0,1,0));
    int lo=255,hi=0;
    for(int axis=0;axis<3;++axis) {
        auto offset=source;
        offset[axis]+=.00001f;
        moved=lamp;
        moved.position=bw::pack(offset);
        check(bw_lights(d,&moved,1));
        auto corner_red=draw()[0];
        std::cout<<"corner "<<axis<<" red "<<+corner_red<<"\n";
        lo=std::min(lo,int(corner_red));
        hi=std::max(hi,int(corner_red));
    }
    require(lo>50 && hi<140,"corner fixture did not cover exactly part of the filter");
    require(hi-lo<=2,"visibility jumped between cube faces");
    // A one-metre separation at 500 m exercises the far end of reversed-Z.
    // A grazing camera sees past the blocker, which fills several shadow texels.
    view.camera={{30,0,2},{0,0,0},{0,1,0},.06f,.1f,1000};
    plane(d,1,100);
    plane(d,2,6);
    pair[0]=instance(1,identity,{});
    pair[1]=instance(2,identity,{0,0,1});
    BwLamp distant{{0,0,500},{1000000,250000,0},.2f,1000,1};
    for(float a:{0.f,std::atan(247.5f/256.f),glm::quarter_pi<float>(),glm::quarter_pi<float>()+.016f}) {
        auto q=around(a);
        view.camera.eye=bw::pack(q*vec3(30,0,2));
        pair[0]=instance(1,q,{});
        pair[1]=instance(2,q,{0,0,1});
        distant.position=bw::pack(q*vec3(0,0,500));
        check(bw_lights(d,&distant,1));
        const auto far_blocked=draw();
        const auto far_open=draw(1);
        std::cout<<"500 m angle "<<a<<" red open "<<+far_open[0]<<" blocked "<<+far_blocked[0]<<"\n";
        require(far_open[0]>far_blocked[0]+80,"distant blocker lost to depth precision");
    }
}
}

int main(int argc,char** argv) {
    const bool sw=argc==2 && std::string(argv[1])=="--software";
    if(argc!=1 && !sw) return 2;
    auto d=bw_open(1,257,257,sw?16:4);
    try {
        if(!d) check(1);
        probe(d);
        check(bw_close(d));
    } catch(const std::exception& e) {
        if(d) bw_close(d);
        std::cerr<<e.what()<<"\n";
        return 1;
    }
    std::cout<<"local lamps, limits, reset, cube shadows and cache passed\n";
}
