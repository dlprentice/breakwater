#include "renderer.hpp"
#include "shaders.h"
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <png.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <tuple>

namespace bw {
namespace {
using namespace glm;
void check(const char* op) {
    GLenum first=glGetError();
    if(first==GL_NO_ERROR) return;
    while(glGetError()!=GL_NO_ERROR) {}
    throw std::runtime_error(std::string(op)+": GL error "+std::to_string(first));
}
void attached() {
    require(glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE,"incomplete framebuffer");
}
GLuint compile(GLenum type,const char* source) {
    GLuint shader=glCreateShader(type);
    require(shader!=0,"cannot create shader");
    glShaderSource(shader,1,&source,nullptr);
    glCompileShader(shader);
    GLint ok=0;
    glGetShaderiv(shader,GL_COMPILE_STATUS,&ok);
    if(!ok) {
        char log[1536]{};
        glGetShaderInfoLog(shader,sizeof(log),nullptr,log);
        glDeleteShader(shader);
        throw std::runtime_error(std::string(type==GL_VERTEX_SHADER?"vertex: ":"fragment: ")+log);
    }
    return shader;
}
void unit(int index,GLuint id) {
    glActiveTexture(GL_TEXTURE0+index);
    glBindTexture(GL_TEXTURE_2D,id);
}
void clamp_to_edge() {
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
}
int levels(int w,int h) {
    return 1+int(std::floor(std::log2(std::max(w,h))));
}
mat4 matrix(const BwPose& p) {
    const auto& q=p.rotation;
    const mat4 r=mat4_cast(normalize(quat(q.w,q.x,q.y,q.z)));
    return translate(mat4(1.f),xyz(p.position))*scale(r,vec3(p.scale))*translate(mat4(1.f),-xyz(p.pivot));
}
// Conservatively bound all eight projected corners. Adapted from the engine trial.
bool culled(const mat4& transform,const Asset& a) {
    const vec4 c=transform*vec4(a.center,1);
    const vec4 r=abs(transform[0])*a.half.x+abs(transform[1])*a.half.y+abs(transform[2])*a.half.z;
    const float w=c.w+r.w+.05f;
    return std::abs(c.x)>w+r.x || std::abs(c.y)>w+r.y || c.z>w+r.z || c.z+r.z<-.000001f;
}
}

Resources::~Resources() {
    if(!frames.empty()) glDeleteFramebuffers(GLsizei(frames.size()),frames.data());
    if(!arrays.empty()) glDeleteVertexArrays(GLsizei(arrays.size()),arrays.data());
    if(!buffers.empty()) glDeleteBuffers(GLsizei(buffers.size()),buffers.data());
    if(!textures.empty()) glDeleteTextures(GLsizei(textures.size()),textures.data());
}
GLuint Resources::texture() { glGenTextures(1,&textures.emplace_back()); return textures.back(); }
GLuint Resources::buffer() { glGenBuffers(1,&buffers.emplace_back()); return buffers.back(); }
GLuint Resources::vao() { glGenVertexArrays(1,&arrays.emplace_back()); return arrays.back(); }
GLuint Resources::framebuffer() { glGenFramebuffers(1,&frames.emplace_back()); return frames.back(); }

Program::~Program() { if(id) glDeleteProgram(id); }
void Program::build(const char* vert,const char* frag) {
    id=glCreateProgram();
    require(id!=0,"cannot create program");
    for(auto [stage,src]:{std::pair{GL_VERTEX_SHADER,vert},std::pair{GL_FRAGMENT_SHADER,frag}}) {
        auto shader=compile(stage,src);
        glAttachShader(id,shader);
        glDeleteShader(shader);
    }
    glLinkProgram(id);
    GLint ok=0;
    glGetProgramiv(id,GL_LINK_STATUS,&ok);
    if(!ok) {
        char log[1536]{};
        glGetProgramInfoLog(id,sizeof(log),nullptr,log);
        throw std::runtime_error(std::string("program link: ")+log);
    }
}
GLint Program::loc(const char* name) {
    auto known=uniforms.find(name);
    if(known!=uniforms.end()) return known->second;
    return uniforms.emplace(name,glGetUniformLocation(id,name)).first->second;
}
void Program::mat(const char* name,const mat4& m) { glUniformMatrix4fv(loc(name),1,GL_FALSE,value_ptr(m)); }
void Program::vec(const char* name,vec3 v) { glUniform3fv(loc(name),1,value_ptr(v)); }

Asset::Asset(const Geometry& g) {
    center=(g.low+g.high)*.5f;
    half=(g.high-g.low)*.5f;
    std::map<std::tuple<int,bool,int,int,int,int>,GLuint> textures;
    for(const auto& p:g.parts) {
        auto& s=parts.emplace_back();
        s.surface=p.surface;
        s.material=p.material;
        s.normal_scale=p.normal_scale;
        s.count=GLsizei(p.indices.size());
        s.array=owned.vao();
        glBindVertexArray(s.array);
        glBindBuffer(GL_ARRAY_BUFFER,owned.buffer());
        glBufferData(GL_ARRAY_BUFFER,GLsizeiptr(p.vertices.size()*sizeof(BwVertex)),p.vertices.data(),GL_STATIC_DRAW);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,owned.buffer());
        glBufferData(GL_ELEMENT_ARRAY_BUFFER,GLsizeiptr(p.indices.size()*sizeof(uint32_t)),p.indices.data(),GL_STATIC_DRAW);
        const auto attribute=[](GLuint index,GLint count,size_t offset) {
            glEnableVertexAttribArray(index);
            glVertexAttribPointer(index,count,GL_FLOAT,GL_FALSE,sizeof(BwVertex),reinterpret_cast<const void*>(offset));
        };
        attribute(0,3,offsetof(BwVertex,position));
        attribute(1,3,offsetof(BwVertex,normal));
        attribute(2,2,offsetof(BwVertex,u));
        attribute(3,4,offsetof(BwVertex,tangent));
        attribute(4,4,offsetof(BwVertex,color));
        for(int i=0;i<4;++i) if(p.maps[i]>=0) {
            const auto& sample=p.samplers[i];
            const bool srgb=i==0 || i==3;
            auto key=std::tuple{p.maps[i],srgb,sample.s,sample.t,sample.min_filter,sample.mag_filter};
            auto [it,added]=textures.emplace(key,0);
            if(added) {
                auto& img=g.images.at(size_t(p.maps[i]));
                it->second=owned.texture();
                unit(i+1,it->second);
                glTexStorage2D(GL_TEXTURE_2D,levels(img.width,img.height),srgb?GL_SRGB8_ALPHA8:GL_RGBA8,img.width,img.height);
                glTexSubImage2D(GL_TEXTURE_2D,0,0,0,img.width,img.height,GL_RGBA,GL_UNSIGNED_BYTE,img.rgba.data());
                glGenerateMipmap(GL_TEXTURE_2D);
                glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,sample.s);
                glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,sample.t);
                glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,sample.min_filter);
                glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,sample.mag_filter);
            }
            s.textures[i]=it->second;
            s.mask|=1u<<i;
        }
        check("upload");
    }
    glBindVertexArray(0);
}

GLuint Renderer::target(GLenum format,int w,int h,int mips) {
    auto id=owned.texture();
    unit(0,id);
    glTexStorage2D(GL_TEXTURE_2D,mips,format,w,h);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,mips>1?GL_LINEAR_MIPMAP_LINEAR:GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,mips>1?GL_LINEAR:GL_NEAREST);
    clamp_to_edge();
    return id;
}

void Renderer::start(int w,int h,int scale,bool filter) {
    width=w;
    height=h;
    sample_scale=scale;
    GLint limit=0;
    glGetIntegerv(GL_MAX_TEXTURE_SIZE,&limit);
    require((scale==1 || scale==2) && std::max(w,h)*scale<=limit,
            "sample grid exceeds device dimensions");
    glClipControl(GL_LOWER_LEFT,GL_ZERO_TO_ONE);
    glFrontFace(GL_CCW);
    glDisable(GL_DITHER);
    scene.build(shader::scene_vert,shader::scene_frag);
    lamp_scene.build(shader::scene_vert,shader::local_frag);
    sun.build(shader::shadow_vert,shader::shadow_frag);
    post.build(shader::screen_vert,shader::post_frag);
    flat.build(shader::overlay_vert,shader::overlay_frag);
    flat_array=owned.vao();
    flat_vertices=owned.buffer();
    flat_indices=owned.buffer();
    glBindVertexArray(flat_array);
    glBindBuffer(GL_ARRAY_BUFFER,flat_vertices);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,flat_indices);
    glVertexAttribPointer(0,2,GL_FLOAT,GL_FALSE,sizeof(BwOverlay),nullptr);
    glVertexAttribPointer(1,4,GL_FLOAT,GL_FALSE,sizeof(BwOverlay),reinterpret_cast<void*>(offsetof(BwOverlay,color)));
    glEnableVertexAttribArray(0);
    glEnableVertexAttribArray(1);
    glBindVertexArray(0);
    empty=owned.vao();
    shadow=target(GL_DEPTH_COMPONENT32F,resolution,resolution);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_COMPARE_MODE,GL_COMPARE_REF_TO_TEXTURE);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_COMPARE_FUNC,GL_LEQUAL);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
    shadow_fbo=owned.framebuffer();
    glBindFramebuffer(GL_FRAMEBUFFER,shadow_fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,GL_TEXTURE_2D,shadow,0);
    glDrawBuffer(GL_NONE);
    glReadBuffer(GL_NONE);
    attached();
    int sw=w*scale, sh=h*scale;
    hdr=target(GL_RGBA16F,sw,sh,std::min(6,levels(sw,sh)));
    normal=target(GL_RGBA16F,sw,sh);
    ids=target(GL_RGBA32UI,sw,sh);
    depth=target(GL_DEPTH_COMPONENT32F,sw,sh);
    scene_fbo=owned.framebuffer();
    glBindFramebuffer(GL_FRAMEBUFFER,scene_fbo);
    constexpr GLenum attachments[]={GL_COLOR_ATTACHMENT0,GL_COLOR_ATTACHMENT1,GL_COLOR_ATTACHMENT2};
    glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,hdr,0);
    glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT1,GL_TEXTURE_2D,ids,0);
    glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT2,GL_TEXTURE_2D,normal,0);
    glFramebufferTexture2D(GL_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,GL_TEXTURE_2D,depth,0);
    glDrawBuffers(3,attachments);
    attached();
    screen=target(GL_SRGB8_ALPHA8,w,h);
    final_fbo=owned.framebuffer();
    glBindFramebuffer(GL_FRAMEBUFFER,final_fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,screen,0);
    attached();
    if(filter) {
        edge.build(shader::screen_vert,shader::edge_frag);
        encoded=target(GL_RGBA8,w,h);
        edge_fbo=owned.framebuffer();
        glBindFramebuffer(GL_FRAMEBUFFER,edge_fbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,encoded,0);
        attached();
    }
    check("create targets");
}

void Renderer::replace(uint64_t id,const Geometry& geometry) {
    require(id!=0,"asset ID 0 is reserved");
    auto it=assets.find(id);
    require(it==assets.end() || !it->second->retained,"sealed asset, reset to replace");
    auto candidate=std::make_unique<Asset>(geometry);
    assets.insert_or_assign(id,std::move(candidate));
    invalidate_shadows();
    ready=false;
}
void Renderer::drop(uint64_t id) {
    auto it=assets.find(id);
    require(it!=assets.end(),"asset is not resident");
    require(!it->second->retained,"sealed asset, reset to drop");
    assets.erase(it);
    invalidate_shadows();
}
void Renderer::seal_assets() {
    require(!sealed,"assets already sealed");
    for(auto& pair:assets) pair.second->retained=true;
    retained_sky=sky;
    retained_mist=mist;
    sealed=true;
}
void Renderer::rewind() {
    require(sealed,"seal assets before rewind");
    std::erase_if(assets,[](const auto& pair) { return !pair.second->retained; });
    sky=retained_sky;
    mist=retained_mist;
    clear_frame();
}
void Renderer::reset() {
    sealed=false;
    assets.clear();
    sky={};
    retained_sky={};
    mist=retained_mist={};
    clear_frame();
}
void Renderer::clear_frame() {
    ready=false;
    lamps.clear();
    batch.clear();
    rings.clear();
    invalidate_shadows();
    vertices.clear();
    indices.clear();
}

void Renderer::overlay(std::span<const BwOverlay> v,std::span<const uint32_t> ix) {
    require(v.size()<=262144 && ix.size()<=1048576 && ix.size()%3==0 && v.empty()==ix.empty(),
            "expected a bounded batch of indexed triangles or two empty arrays");
    for(const auto& p:v) {
        auto unit_float=[](float x){ return x>=0 && x<=1; };
        require(std::abs(p.x)<=1e7f && std::abs(p.y)<=1e7f && unit_float(p.color.x) &&
                unit_float(p.color.y) && unit_float(p.color.z) && unit_float(p.alpha),"invalid pixel vertex");
    }
    for(auto i:ix) require(i<v.size(),"overlay index out of range");
    std::vector<BwOverlay> next;
    std::vector<uint32_t> order;
    if(!v.empty()) {
        next.assign(v.begin(),v.end());
        order.assign(ix.begin(),ix.end());
    }
    vertices.swap(next);
    indices.swap(order);
    ready=false;
}

void Renderer::lights(std::span<const BwLamp> next) {
    size_t shadows=0;
    for(const auto& l:next) {
        auto intensity=[](float i) { return i>=0 && i<=1e6f; };
        auto position=[](float x) { return std::abs(x)<=1e5f; };
        require(position(l.position.x) && position(l.position.y) && position(l.position.z) &&
                intensity(l.intensity.x) && intensity(l.intensity.y) && intensity(l.intensity.z) &&
                l.radius>=.005f && l.radius<l.range && l.range>=.05f && l.range<=1000 &&
                l.shadow<=1,"invalid lamp position, intensity, radius, range or shadow setting");
        shadows+=l.shadow;
    }
    require(next.size()<=16 && shadows<=shadow_limit,"expected up to 16 lamps and four local shadows");
    std::vector<BwLamp> copy;
    if(!next.empty()) copy.assign(next.begin(),next.end());
    lamps.swap(copy);
    ready=false;
}

// Keep ordinary clients on the original programs. Creating the optional
// shader set belongs to installation, never to the camera transition.
void Renderer::prepare_weather() {
    if(weather) return;
    auto next=std::make_unique<Weather>();
    auto build=[](Program& program,const char* vertex,const char* fragment) {
        std::string source(fragment);
        source.insert(source.find('\n')+1,"#define WEATHER\n");
        program.build(vertex,source.c_str());
    };
    build(next->ordinary,shader::scene_vert,shader::scene_frag);
    build(next->lamps,shader::scene_vert,shader::local_frag);
    build(next->reflection,shader::mirror_vert,shader::local_frag);
    build(next->water,shader::water_vert,shader::water_frag);
    build(next->composite,shader::screen_vert,shader::post_frag);
    check("prepare atmospheric shaders");
    weather=std::move(next);
}

void Renderer::ripples(std::span<const BwRipple> input) {
    require(input.size()<=ripple_limit,"water ring count exceeds limit");
    for(auto& r:input) {
        auto distance=[](float x){return x>=.001f && x<=1000.f;};
        require(std::abs(r.x)<=100000.f && std::abs(r.z)<=100000.f &&
                r.radius>=0 && r.radius<=10000.f && distance(r.half_width) &&
                distance(r.wavelength) && r.slope>=0 && r.slope<=1 &&
                std::abs(r.phase)<=10000.f && r.foam>=0 && r.foam<=1,
                "invalid water ring");
    }
    rings.assign(input.begin(),input.end());
    ready=false;
}

void Renderer::particles(std::span<const BwParticle> input) {
    require(input.size()<=particle_limit,"particle count exceeds limit");
    for(auto& p:input) {
        auto extent=[](float x){return x>0 && x<=100000.f;};
        auto channel=[](float x){return x>=0 && x<=64.f;};
        auto fraction=[](float x){return x>=0 && x<=1.f;};
        require(std::abs(p.position.x)<=1e6f && std::abs(p.position.y)<=1e6f &&
                std::abs(p.position.z)<=1e6f && extent(p.half_width) && extent(p.half_height) &&
                std::abs(p.rotation)<=1000.f && channel(p.color.x) && channel(p.color.y) &&
                channel(p.color.z) && fraction(p.alpha) && p.softness>=0 && p.softness<=100000.f &&
                fraction(p.feather) && fraction(p.turbulence) && std::abs(p.phase)<=10000.f,
                "invalid world particle");
    }
    if(!input.empty() && !sprites) prepare_particles();
    batch.assign(input.begin(),input.end());
    ready=false;
}

void Renderer::prepare_particles() {
    auto next=std::make_unique<Sprites>();
    auto& state=*next;
    state.billboards.build(shader::particles_vert,shader::particles_frag);
    state.reduce.build(shader::screen_vert,shader::particle_glow_frag);
    for(int i=0;i<2;++i) {
        auto special=[&](Program& program,const char* vertex,const char* fragment) {
            std::string source(fragment);
            source.insert(source.find('\n')+1,i?"#define WEATHER\n#define PARTICLES\n":"#define PARTICLES\n");
            program.build(vertex,source.c_str());
        };
        special(state.water[i],shader::water_vert,shader::water_frag);
        special(state.post[i],shader::screen_vert,shader::post_frag);
    }
    // The mirror uses only the lower-left subrectangle. Its colour is
    // consumed by liquid() before the main view reuses the entire layer.
    int w=width*sample_scale,h=height*sample_scale;
    auto target=[&](int x,int y,int count,GLuint& fbo) {
        GLuint image=state.owned.texture();
        unit(9,image);
        glTexStorage2D(GL_TEXTURE_2D,count,GL_RGBA16F,x,y);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,count>1?GL_LINEAR_MIPMAP_LINEAR:GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,count>1?GL_LINEAR:GL_NEAREST);
        clamp_to_edge();
        fbo=state.owned.framebuffer();
        glBindFramebuffer(GL_FRAMEBUFFER,fbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,image,0);
        check("allocate particle images");
        attached();
        return image;
    };
    state.layer=target(w,h,1,state.layer_fbo);
    state.glow=target(w,h,std::min(6,levels(w,h)),state.glow_fbo);
    // Before bloom, this image can hold the optical path of the reflected
    // particles. Water consumes both attachments before they are reused.
    glBindFramebuffer(GL_FRAMEBUFFER,state.layer_fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT1,GL_TEXTURE_2D,state.glow,0);
    check("attach reflected particle path");
    attached();
    // The four bands share a lattice. Preparing the values once keeps a
    // large smoke bank from evaluating 32 hashes per fragment per view.
    // XY spans all four octaves of a unit disc, Z wraps the phase.
    constexpr int side=52, count=640;
    std::vector<float> lattice;
    lattice.reserve(side*side*count);
    for(int z=0;z<count;z++) for(int y=-side/2;y<side/2;y++) for(int x=-side/2;x<side/2;x++) {
        vec3 p=fract(vec3(x,y,z)*vec3(.1031f,.1030f,.0973f));
        p+=dot(p,vec3(p.y,p.z,p.x)+33.33f);
        lattice.push_back(fract((p.x+p.y)*p.z));
    }
    state.density=state.owned.texture();
    glActiveTexture(GL_TEXTURE13);
    glBindTexture(GL_TEXTURE_3D,state.density);
    glTexStorage3D(GL_TEXTURE_3D,1,GL_R16F,side,side,count);
    glTexSubImage3D(GL_TEXTURE_3D,0,0,0,0,side,side,count,GL_RED,GL_FLOAT,lattice.data());
    glTexParameteri(GL_TEXTURE_3D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
    glTexParameteri(GL_TEXTURE_3D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
    glTexParameteri(GL_TEXTURE_3D,GL_TEXTURE_WRAP_R,GL_REPEAT);
    check("prepare particle noise");
    state.array=state.owned.vao();
    state.buffer=state.owned.buffer();
    glBindVertexArray(state.array);
    glBindBuffer(GL_ARRAY_BUFFER,state.buffer);
    auto field=[](GLuint index,int n,size_t offset) {
        glVertexAttribPointer(index,n,GL_FLOAT,GL_FALSE,sizeof(BwParticle),reinterpret_cast<void*>(offset));
        glEnableVertexAttribArray(index);
        glVertexAttribDivisor(index,1);
    };
    field(0,3,offsetof(BwParticle,position));
    field(1,3,offsetof(BwParticle,half_width));
    field(2,4,offsetof(BwParticle,color));
    field(3,4,offsetof(BwParticle,softness));
    glBindVertexArray(0);
    check("prepare particle targets");
    sprites=std::move(next);
}

void Renderer::paint_particles(const BwView& v,const mat4& clip,const BwWater* water,bool mirror) {
    auto& state=*sprites;
    auto& program=state.billboards;
    auto eye=xyz(v.camera.eye);
    auto forward=normalize(xyz(v.camera.target)-eye);
    auto right=normalize(cross(forward,xyz(v.camera.up)));
    auto up=cross(right,forward);
    if(mirror) {
        eye.y=2*water->level-eye.y;
        forward.y=-forward.y;
        right.y=-right.y;
        up.y=-up.y;
        up=-up;
    }
    // Camera-facing planes have one exact axial depth each. Sort from the
    // original submission every time so ties survive two different views.
    auto sorted=batch;
    std::stable_sort(sorted.begin(),sorted.end(),[forward](const auto& a,const auto& b) {
        return dot(xyz(a.position),forward)>dot(xyz(b.position),forward);
    });
    glBindFramebuffer(GL_FRAMEBUFFER,state.layer_fbo);
    int w=mirror?pool->width:width*sample_scale, h=mirror?pool->height:height*sample_scale;
    glViewport(0,0,w,h);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    constexpr float clear[4]{};
    const bool paths=mirror && mist.enabled;
    constexpr GLenum outputs[]{GL_COLOR_ATTACHMENT0,GL_COLOR_ATTACHMENT1};
    glDrawBuffers(paths?2:1,outputs);
    glClearBufferfv(GL_COLOR,0,clear);
    if(paths) glClearBufferfv(GL_COLOR,1,clear);
    program.use();
    lighting(program,v);
    if(!custom_air()) program.vec("airProfile",{-1.f,0.f,0.f});
    program.vec("eye",eye);
    program.vec("axisX",right);
    program.vec("axisY",up);
    program.vec("halfGrid",{w*.5f,h*.5f,0.f});
    program.mat("clip",clip);
    program.scalar("nearZ",v.camera.near_z);
    program.scalar("farZ",v.camera.far_z);
    program.scalar("fogDensity",v.fog);
    program.scalar("waterLevel",water?water->level:0.f);
    program.integer("wet",water?1u:0u);
    if(water && !mirror) unit(8,pool->behind);
    program.integer("mirrored",mirror?1u:0u);
    glActiveTexture(GL_TEXTURE13);
    glBindTexture(GL_TEXTURE_3D,state.density);
    unit(9,mirror?pool->distance:depth);
    glBindVertexArray(state.array);
    glBindBuffer(GL_ARRAY_BUFFER,state.buffer);
    glBufferData(GL_ARRAY_BUFFER,sorted.size()*sizeof(BwParticle),sorted.data(),GL_STREAM_DRAW);
    check("upload particle instances");
    glEnable(GL_BLEND);
    glBlendFuncSeparate(GL_ONE,GL_ONE_MINUS_SRC_ALPHA,GL_ONE,GL_ONE_MINUS_SRC_ALPHA);
    glDrawArraysInstanced(GL_TRIANGLE_STRIP,0,4,GLsizei(sorted.size()));
    glDisable(GL_BLEND);
    glEnable(GL_DEPTH_TEST);
    glBindFramebuffer(GL_FRAMEBUFFER,scene_fbo);
    glViewport(0,0,width*sample_scale,height*sample_scale);
    unit(9,state.layer);
    if(paths) unit(12,state.glow);
    check("particle layer");
}

void Renderer::reduce_particles() {
    auto& state=*sprites;
    glBindFramebuffer(GL_FRAMEBUFFER,state.glow_fbo);
    glViewport(0,0,width*sample_scale,height*sample_scale);
    state.reduce.use();
    unit(0,hdr);
    glBindVertexArray(empty);
    glDrawArrays(GL_TRIANGLES,0,3);
    glBindFramebuffer(GL_FRAMEBUFFER,final_fbo);
    unit(12,state.glow);
    glGenerateMipmap(GL_TEXTURE_2D);
    check("particle bloom");
}

void Renderer::haze(const BwHaze& h) {
    auto valid=[](float c) { return c>=0.f && c<=64.f; };
    require(h.enabled<=1 && valid(h.color.x) && valid(h.color.y) && valid(h.color.z) &&
            valid(h.sun_glow) && h.start_distance>=0.f && h.start_distance<=1000000.f &&
            std::abs(h.base_height)<=1000000.f && h.falloff>=0.f && h.falloff<=10.f,
            "invalid haze settings");
    if(h.enabled) prepare_weather();
    mist=h;
    ready=false;
}

void Renderer::sky_image(uint32_t w,uint32_t h,std::span<const BwVec3> pixels,bool second) {
    require(w<=4096 && h<=2048 && w==2*h && size_t(w)*h==pixels.size(),
            "expected a 2:1 panorama up to 4096x2048 or empty 0x0");
    if(second)
        require(sky.image && (!h || int(h)==sky.image->height),"second sky must match the first");
    Sky next=second ? sky : Sky{};
    next.pose.blend=0.f;
    auto& target=second ? next.second : next.image;
    target.reset();
    if(!pixels.empty()) {
        auto linear=[](float c) { return c>=0.f && c<=60000.f; };
        for(auto c:pixels)
            require(linear(c.x) && linear(c.y) && linear(c.z),"expected linear sky channels in [0,60000]");
        prepare_weather();
        auto image=std::make_shared<Panorama>();
        image->height=int(h);
        // A pole has no longitude. Average the polar cap in double precision
        // before the radiance is quantized into the display texture.
        auto mean=[&](size_t start) {
            dvec3 sum(0.);
            for(auto p:pixels.subspan(start,w)) sum+=dvec3(xyz(p));
            return vec3(sum/double(w));
        };
        image->north=mean(0);
        image->south=mean(pixels.size()-w);
        image->texture=image->owned.texture();
        auto texture=image->texture;
        int levels=1;
        for(auto n=w;n>1;n>>=1) ++levels;
        // Allocate independently. A failed upload leaves the last usable map in place.
        unit(second?11:10,texture);
        glTexStorage2D(GL_TEXTURE_2D,levels,GL_RGBA16F,GLsizei(w),GLsizei(h));
        glTexSubImage2D(GL_TEXTURE_2D,0,0,0,GLsizei(w),GLsizei(h),GL_RGB,GL_FLOAT,pixels.data());
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_REPEAT);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR_MIPMAP_LINEAR);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
        glGenerateMipmap(GL_TEXTURE_2D);
        check("upload sky");
        target=std::move(image);
    }
    sky=std::move(next);
    ready=false;
}

void Renderer::sky_view(const BwSkyView& pose) {
    require(sky.image!=nullptr,"install a sky image before changing its view");
    require(std::abs(pose.yaw)<=1000.f && pose.energy>=0.f && pose.energy<=64.f &&
            pose.sun_disc>=0.f && pose.sun_disc<=1.f,
            "invalid sky yaw, energy or sun disc");
    require(pose.blend>=0.f && pose.blend<=1.f && (!pose.blend || sky.second),
            "expected a sky blend in [0,1] with a second image for a nonzero weight");
    sky.pose=pose;
    ready=false;
}

void Renderer::invalidate_shadows() {
    for(auto& cube:cubes) {
        cube.valid=false;
        cube.casters.clear();
    }
}

// Cache the exact in-range occluder set per shadow, independent of the camera,
// light intensity and material colour. Uploads invalidate every cache entry.
void Renderer::local_shadows(std::span<const BwInstance> items) {
    int layer=0;
    for(const auto& lamp:lamps) {
        if(!lamp.shadow) continue;
        const auto pos=xyz(lamp.position);
        auto& cube=cubes[layer];
        std::vector<BwInstance> casters;
        casters.reserve(cube.casters.size());
        for(const auto& item:items) {
            const auto& asset=*assets.at(item.asset);
            const vec3 center=matrix(item.pose)*vec4(asset.center,1.f);
            float radius=length(asset.half)*item.pose.scale;
            if(distance(center,pos)<=lamp.range+radius) casters.push_back(item);
        }
        auto equal=[](const BwInstance& a,const BwInstance& b) {
            return a.asset==b.asset && a.id==b.id && !std::memcmp(&a.pose,&b.pose,sizeof(BwPose));
        };
        if(cube.valid && pos==xyz(cube.position) && lamp.range==cube.range &&
           std::equal(cube.casters.begin(),cube.casters.end(),casters.begin(),casters.end(),equal)) {
            ++layer;
            continue;
        }
        cube.valid=false;
        if(!cube_storage) {
            auto storage=std::make_unique<Resources>();
            const GLuint frame=storage->framebuffer();
            const GLuint texture=storage->texture();
            glActiveTexture(GL_TEXTURE5);
            const GLenum target=GL_TEXTURE_CUBE_MAP_ARRAY;
            glBindTexture(target,texture);
            glTexStorage3D(target,1,GL_DEPTH_COMPONENT32F,cube_size,cube_size,6*shadow_limit);
            glTexParameteri(target,GL_TEXTURE_COMPARE_MODE,GL_NONE);
            glTexParameteri(target,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
            glTexParameteri(target,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
            for(auto axis:{GL_TEXTURE_WRAP_S,GL_TEXTURE_WRAP_T,GL_TEXTURE_WRAP_R})
                glTexParameteri(target,axis,GL_CLAMP_TO_EDGE);
            glEnable(GL_TEXTURE_CUBE_MAP_SEAMLESS);
            glBindFramebuffer(GL_FRAMEBUFFER,frame);
            glDrawBuffer(GL_NONE);
            glReadBuffer(GL_NONE);
            check("allocate local shadow maps");
            cube_storage=std::move(storage);
            cube_fbo=frame;
            cube_texture=texture;
        }
        glViewport(0,0,cube_size,cube_size);
        glBindFramebuffer(GL_FRAMEBUFFER,cube_fbo);
        const vec3 faces[]={{1,0,0},{-1,0,0},{0,1,0},{0,-1,0},{0,0,1},{0,0,-1}};
        const vec3 tops[]={{0,-1,0},{0,-1,0},{0,0,1},{0,0,-1},{0,-1,0},{0,-1,0}};
        // Reversed depth keeps precision at the far end of a long throw.
        const mat4 projection=perspectiveRH_ZO(half_pi<float>(),1.f,lamp.range,.005f);
        for(int face=0;face<6;++face) {
            glFramebufferTextureLayer(GL_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,cube_texture,0,6*layer+face);
            attached();
            glClear(GL_DEPTH_BUFFER_BIT);
            submit(sun,casters,projection*lookAtRH(pos,pos+faces[face],tops[face]),true,true);
        }
        check("render local shadow maps");
        cube.position=lamp.position;
        cube.range=lamp.range;
        cube.casters.swap(casters);
        cube.valid=true;
        ++layer;
    }
}

void Renderer::light_uniforms(Program& program) {
    float positions[16][4]{}, powers[16][4]{};
    GLint indices[16]{};
    int layer=0;
    for(size_t i=0;i<lamps.size();++i) {
        const auto& l=lamps[i];
        auto& p=positions[i];
        auto& e=powers[i];
        p[0]=l.position.x; p[1]=l.position.y; p[2]=l.position.z; p[3]=l.range;
        e[0]=l.intensity.x; e[1]=l.intensity.y; e[2]=l.intensity.z; e[3]=l.radius;
        indices[i]=l.shadow?layer++:-1;
    }
    GLsizei n=GLsizei(lamps.size());
    program.integer("lampCount",uint32_t(n));
    glUniform4fv(program.loc("lampPosition[0]"),n,positions[0]);
    glUniform4fv(program.loc("lampPower[0]"),n,powers[0]);
    glUniform1iv(program.loc("lampCube[0]"),n,indices);
    glActiveTexture(GL_TEXTURE5);
    glBindTexture(GL_TEXTURE_CUBE_MAP_ARRAY,layer && cube_storage?cube_texture:0);
}

void Renderer::lighting(Program& program,const BwView& v,float projected_height) {
    program.vec("eye",xyz(v.camera.eye));
    program.vec("towardSun",normalize(xyz(v.sun_direction)));
    program.vec("irradiance",xyz(v.sunlight));
    program.vec("skyLight",xyz(v.sky));
    program.vec("point",xyz(v.point));
    program.vec("intensity",xyz(v.intensity));
    program.scalar("seconds",v.time_seconds);
    program.integer("style",v.style);
    if(!custom_air()) return;
    program.vec("airColor",xyz(mist.color));
    program.vec("airProfile",vec3(mist.enabled?mist.start_distance:-1.f,mist.base_height,mist.falloff));
    program.scalar("airGlow",mist.sun_glow);
    if(sky.image) {
        unit(10,sky.image->texture);
        if(projected_height<=0.f) projected_height=float(height*sample_scale);
        float angular=2.f*std::tan(.5f*v.camera.vertical_fov)/projected_height;
        float row=3.14159265f/float(sky.image->height);
        float footprint=angular/row;
        float t=sky.pose.blend;
        auto& b=t>0 ? *sky.second : *sky.image;
        if(t>0.f) unit(11,b.texture);
        program.scalar("skyMix",t);
        program.scalar("polarRadius",std::min(.25f,1.5f*std::max(angular,row)));
        program.vec("northPole",mix(sky.image->north,b.north,t));
        program.vec("southPole",mix(sky.image->south,b.south,t));
        auto yaw=float(std::remainder(double(sky.pose.yaw)/6.283185307179586,1.));
        program.vec("panorama",vec3(yaw,sky.pose.energy,footprint));
    } else {
        program.vec("panorama",vec3(0.f,0.f,-1.f));
    }
    program.scalar("solarDisc",float(sky.pose.sun_disc));
}

void Renderer::submit(Program& program,std::span<const BwInstance> items,const mat4& clip,bool shadows,bool two_sided) {
    program.mat("clip",clip);
    for(const auto& item:items) {
        auto it=assets.find(item.asset);
        require(it!=assets.end(),"unknown mesh ID");
        const auto& asset=*it->second;
        const mat4 model=matrix(item.pose);
        if(culled(clip*model,asset)) continue;
        program.mat("model",model);
        if(!shadows) {
            glUniform2ui(program.loc("objectID"),uint32_t(item.id),uint32_t(item.id>>32));
            program.scalar("wear",item.wear);
        }
        for(const auto& s:asset.parts) {
            const auto& m=s.surface;
            if(two_sided || m.double_sided) glDisable(GL_CULL_FACE);
            else glEnable(GL_CULL_FACE);
            if(!shadows) {
                program.vec("base",xyz(m.color)*xyz(item.tint));
                program.vec("emission",xyz(m.emission)*item.emission_scale);
                program.scalar("metallic",m.metallic);
                program.scalar("roughness",m.roughness);
                program.scalar("normalScale",s.normal_scale);
                program.integer("material",s.material);
                program.integer("finish",m.finish);
                program.integer("maps",s.mask);
                for(int i=0;i<4;++i) if(s.textures[i]) unit(i+1,s.textures[i]);
            }
            glBindVertexArray(s.array);
            glDrawElements(GL_TRIANGLES,s.count,GL_UNSIGNED_INT,nullptr);
        }
    }
}

// One planar reflection. Half the output pixel density plus an overscan
// margin for displaced coordinates. A second depth texture holds the
// nearest opaque fragment before the water is drawn.
void Renderer::ensure_pool() {
    if(pool) return;
    auto p=std::make_unique<Pool>();
    p->width=(5*width+7)/8;
    p->height=(5*height+7)/8;
    auto image=[&](int w,int h,GLenum format) {
        auto id=p->owned.texture();
        unit(0,id);
        glTexStorage2D(GL_TEXTURE_2D,1,format,w,h);
        GLint filter=format==GL_RGBA16F?GL_LINEAR:GL_NEAREST;
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,filter);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,filter);
        clamp_to_edge();
        return id;
    };
    p->surface.build(shader::water_vert,shader::water_frag);
    p->reflection.build(shader::mirror_vert,shader::local_frag);
    p->mirror=image(p->width,p->height,GL_RGBA16F);
    p->distance=image(p->width,p->height,GL_DEPTH_COMPONENT32F);
    p->behind=image(width*sample_scale,height*sample_scale,GL_DEPTH_COMPONENT32F);
    p->fbo=p->owned.framebuffer();
    glBindFramebuffer(GL_FRAMEBUFFER,p->fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,p->mirror,0);
    glFramebufferTexture2D(GL_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,GL_TEXTURE_2D,p->distance,0);
    check("allocate reflection targets");
    attached();
    pool=std::move(p);
}

void Renderer::reflect(const BwView& v,std::span<const BwInstance> items,
                       const mat4& mirror_clip,const mat4& light_clip,float level) {
    auto& program=sky.image?weather->reflection:pool->reflection;
    program.use();
    lighting(program,v,pool->height*mirror_scale);
    light_uniforms(program);
    program.mat("lightClip",light_clip);
    program.scalar("shadowScale",2*v.shadow_extent/resolution);
    glBindFramebuffer(GL_FRAMEBUFFER,pool->fbo);
    glViewport(0,0,pool->width,pool->height);
    constexpr float zero[4]{};
    glClearBufferfv(GL_COLOR,0,zero);
    glClearDepth(0.);
    glClear(GL_DEPTH_BUFFER_BIT);
    struct Restore {
        ~Restore() {
            glFrontFace(GL_CCW);
            glDisable(GL_CLIP_DISTANCE0);
        }
    } restore;
    glFrontFace(GL_CW);
    glEnable(GL_CLIP_DISTANCE0);
    vec3 eye=xyz(v.camera.eye);
    eye.y=2*level-eye.y;
    program.vec("eye",eye);
    program.scalar("reflectionHeight",level);
    submit(program,items,mirror_clip,false);
    check("reflected scene");
}

// Bound the work per pixel. Prepare world XZ half-planes once per view.
// The common case (no dry regions) sends only a zero region count.
struct WaterMask {
    static constexpr int limit=8;
    int count=0;
    GLint ends[limit];
    vec4 bounds[limit],edges[water_corner_limit];

    WaterMask(std::span<const BwWaterCorner> dry,BwVec3 eye) {
        require(dry.size()<=water_corner_limit,"expected at most 64 water corners");
        for(auto c:dry) {
            require(finite(xyz(c.point)) && std::abs(c.point.x)<=100000.f && std::abs(c.point.z)<=100000.f,
                    "expected finite water corners within the world");
        }
        const dvec2 origin(eye.x,eye.z);
        auto point=[&](size_t i) { return dvec2(dry[i].point.x,dry[i].point.z)-origin; };
        for(size_t start=0;start<dry.size();) {
            require(count<limit,"expected at most eight dry regions");
            size_t end=start+1;
            auto group=dry[start].group;
            while(end<dry.size() && dry[end].group==group) ++end;
            require(end-start>=3,"expected at least three water corners per dry region");
            for(int j=0;j<count;++j)
                require(dry[ends[j]-1].group!=group,"keep each dry region contiguous");
            dvec2 low=point(start),high=low;
            // Check every other point against every edge. Adjacent turns
            // alone would also accept a self-intersecting star.
            double winding=0.;
            for(size_t i=start;i<end;++i) {
                const size_t next=i+1==end?start:i+1;
                auto a=point(i),b=point(next);
                low=min(low,a);
                high=max(high,a);
                auto direction=b-a;
                require(length(direction)>=1.e-6,"duplicate or collapsed water corners");
                dvec2 normal(-direction.y,direction.x);
                for(size_t k=start;k<end;++k) {
                    if(k==i || k==next) continue;
                    const double side=dot(point(k)-a,normal);
                    if(!winding) winding=side>0.?1.:-1.;
                    require(side*winding>0.,"expected a strictly convex water outline in either winding");
                }
                // Shared edges use the same anchor even with reversed winding.
                if(std::tie(a.x,a.y)>std::tie(b.x,b.y)) a=b;
                edges[i]=vec4(a,normal*winding);
            }
            bounds[count]=vec4(low,high);
            ends[count++]=GLint(end);
            start=end;
        }
    }

    void upload(Program& program) const {
        program.integer("dryCount",uint32_t(count));
        if(!count) return;
        glUniform1iv(program.loc("dryEnd[0]"),count,ends);
        glUniform4fv(program.loc("dryBounds[0]"),count,value_ptr(bounds[0]));
        glUniform4fv(program.loc("dryEdge[0]"),ends[count-1],value_ptr(edges[0]));
    }
};

void Renderer::liquid(const BwView& v,const BwWater& water,const BwInstance& surface,
                      const mat4& clip,const mat4& mirror_clip,const WaterMask& mask) {
    glCopyImageSubData(depth,GL_TEXTURE_2D,0,0,0,0,pool->behind,GL_TEXTURE_2D,0,0,0,0,
                       width*sample_scale,height*sample_scale,1);
    auto& program=!batch.empty()?sprites->water[custom_air()]:
                  custom_air()?weather->water:pool->surface;
    program.use();
    mask.upload(program);
    program.integer("rippleCount",uint32_t(rings.size()));
    if(!rings.empty()) {
        vec4 radius[ripple_limit], wave[ripple_limit];
        for(size_t i=0;i<rings.size();++i) {
            const auto& r=rings[i];
            radius[i]={r.x-v.camera.eye.x,r.z-v.camera.eye.z,r.radius,r.half_width};
            wave[i]={r.wavelength,r.slope,r.phase,r.foam};
        }
        glUniform4fv(program.loc("rings[0]"),GLsizei(rings.size()),value_ptr(radius[0]));
        glUniform4fv(program.loc("waveshape[0]"),GLsizei(rings.size()),value_ptr(wave[0]));
    }
    lighting(program,v);
    program.mat("mirrorClip",mirror_clip);
    if(custom_air()) program.mat("worldFromMirror",inverse(mirror_clip));
    program.scalar("mirrorScale",mirror_scale);
    program.vec("body",xyz(water.body));
    program.scalar("slope",water.slope);
    program.scalar("azimuth",water.azimuth);
    program.scalar("speed",water.speed);
    program.scalar("foam",water.foam);
    program.scalar("fogDensity",v.fog);
    program.scalar("nearZ",v.camera.near_z);
    program.scalar("farZ",v.camera.far_z);
    unit(6,pool->mirror);
    unit(7,pool->distance);
    unit(8,pool->behind);
    submit(program,{&surface,1},clip,false,true);
}

GLuint Renderer::draw(const BwView& v,std::span<const BwInstance> items,const BwWater* water,
                      std::span<const BwWaterCorner> dry) {
    ready=false;
    const WaterMask mask(dry,v.camera.eye);
    const bool effects=!batch.empty() && !(v.style&16u);
    for(const auto& item:items) require(assets.contains(item.asset),"unknown mesh ID");
    const auto& c=v.camera;
    require(c.near_z>0 && c.near_z<c.far_z && c.vertical_fov>0 && c.vertical_fov<3.14159f,
            "invalid frustum");
    const vec3 center=xyz(c.target);
    // The trial's finite reversed-Z camera. Both clipping and culling use [0,1].
    const mat4 view=lookAtRH(xyz(c.eye),center,xyz(c.up));
    const mat4 projection=perspectiveRH_ZO(c.vertical_fov,float(width)/height,c.far_z,c.near_z);
    const mat4 clip=projection*view;
    mat4 mirror_clip(1.f);
    std::vector<BwInstance> rest;
    const BwInstance* surface=nullptr;
    if(water) {
        require(water->instance && std::abs(water->level)<=100000.f && c.eye.y>water->level &&
                water->slope>=0 && water->slope<=.4f && water->speed>=0 && water->speed<=20 &&
                std::abs(water->azimuth)<=1000 && water->foam>=0 && water->foam<=1 &&
                all(greaterThanEqual(xyz(water->body),vec3(0))) && all(lessThanEqual(xyz(water->body),vec3(1))),
                "invalid water description or camera below surface");
        rest.reserve(items.size());
        for(const auto& item:items) {
            if(item.id!=water->instance) {
                rest.push_back(item);
                continue;
            }
            require(!surface,"duplicate water instance");
            surface=&item;
            const auto& mesh=*assets.at(item.asset);
            const mat4 model=matrix(item.pose);
            const float radius=dot(abs(vec3(model[0].y,model[1].y,model[2].y)),mesh.half);
            const float offset=std::abs((model*vec4(mesh.center,1)).y-water->level);
            require(radius+offset<=.001f,"expected a horizontal mesh at the water level");
        }
        require(surface,"missing water instance");
        if(v.style&16u) surface=nullptr; // Albedo diagnostic shows the authored surface.
        if(surface) {
            items=rest;
            mat4 reflection(1.f);
            reflection[1].y=-1.f;
            reflection[3].y=2*water->level;
            mirror_clip=scale(mat4(1.f),vec3(mirror_scale,mirror_scale,1.f))*clip*reflection;
            ensure_pool();
        }
    }
    vec3 light=normalize(xyz(v.sun_direction));
    float r=v.shadow_extent;
    vec3 up=std::abs(light.y)>.98f?vec3(1,0,0):vec3(0,1,0);
    mat4 light_clip=orthoRH_ZO(-r,r,-r,r,.01f,r*6)*lookAtRH(center+light*(r*3.f),center,up);

    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    glDepthFunc(GL_LESS);
    glViewport(0,0,resolution,resolution);
    glBindFramebuffer(GL_FRAMEBUFFER,shadow_fbo);
    glClearDepth(1.);
    glClear(GL_DEPTH_BUFFER_BIT);
    glEnable(GL_POLYGON_OFFSET_FILL);
    glPolygonOffset(1.05f,1.f);
    sun.use();
    submit(sun,items,light_clip,true);
    if(!lamps.empty()) {
        glDepthFunc(GL_GREATER);
        glClearDepth(0.);
        glPolygonOffset(0.f,-1.f);
        local_shadows(items);
    }
    glDisable(GL_POLYGON_OFFSET_FILL);

    glViewport(0,0,width*sample_scale,height*sample_scale);
    glDepthFunc(GL_GREATER);
    glBindFramebuffer(GL_FRAMEBUFFER,scene_fbo);
    constexpr float zero[4]{};
    constexpr GLuint zero_ui[4]{};
    glClearBufferfv(GL_COLOR,0,zero);
    glClearBufferuiv(GL_COLOR,1,zero_ui);
    glClearBufferfv(GL_COLOR,2,zero);
    glClearDepth(0.);
    // The Mesa CPU worker can defer a framebuffer depth clear past a direct
    // image copy when no opaque fragments are drawn. Make the storage clear explicit.
    if(surface) glClearTexImage(depth,0,GL_DEPTH_COMPONENT,GL_FLOAT,zero);
    else glClear(GL_DEPTH_BUFFER_BIT);
    auto& main_pass=sky.image ? (lamps.empty()?weather->ordinary:weather->lamps)
                               : (lamps.empty()?scene:lamp_scene);
    main_pass.use();
    lighting(main_pass,v);
    if(!lamps.empty()) light_uniforms(main_pass);
    main_pass.mat("lightClip",light_clip);
    main_pass.scalar("shadowScale",2*r/resolution);
    unit(0,shadow);
    unit(1,0);
    unit(2,0);
    if(surface) {
        reflect(v,items,mirror_clip,light_clip,water->level);
        if(effects) paint_particles(v,mirror_clip,water,true);
        main_pass.use();
        glBindFramebuffer(GL_FRAMEBUFFER,scene_fbo);
        glViewport(0,0,width*sample_scale,height*sample_scale);
    }
    submit(main_pass,items,clip,false);
    if(surface) liquid(v,*water,*surface,clip,mirror_clip,mask);
    if(effects) paint_particles(v,clip,surface?water:nullptr,false);

    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    if(effects) reduce_particles();
    glViewport(0,0,width,height);
    const bool filter=edge_fbo && !(v.style&16u);
    glBindFramebuffer(GL_FRAMEBUFFER,filter?edge_fbo:final_fbo);
    unit(0,hdr);
    if(!effects) glGenerateMipmap(GL_TEXTURE_2D);
    unit(1,depth);
    unit(2,normal);
    auto& composite=effects?sprites->post[custom_air()]:
                    custom_air()?weather->composite:post;
    composite.use();
    lighting(composite,v);
    composite.mat("worldFromClip",inverse(clip));
    composite.scalar("exposure",v.exposure);
    composite.scalar("fogDensity",v.fog);
    composite.integer("sampleScale",sample_scale);
    glBindVertexArray(empty);
    glDrawArrays(GL_TRIANGLES,0,3);
    if(filter) {
        glBindFramebuffer(GL_FRAMEBUFFER,final_fbo);
        unit(0,encoded);
        edge.use();
        glDrawArrays(GL_TRIANGLES,0,3);
    }
    if(!indices.empty()) {
        // The scene already contains display-encoded pixels. Blend the UI in linear light.
        flat.use();
        glUniform2f(flat.loc("extent"),float(width),float(height));
        glBindVertexArray(flat_array);
        glBindBuffer(GL_ARRAY_BUFFER,flat_vertices);
        glBufferData(GL_ARRAY_BUFFER,vertices.size()*sizeof(BwOverlay),vertices.data(),GL_STREAM_DRAW);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER,indices.size()*sizeof(uint32_t),indices.data(),GL_STREAM_DRAW);
        glEnable(GL_FRAMEBUFFER_SRGB);
        glEnable(GL_BLEND);
        glBlendFuncSeparate(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA,GL_ONE,GL_ONE_MINUS_SRC_ALPHA);
        glDrawElements(GL_TRIANGLES,GLsizei(indices.size()),GL_UNSIGNED_INT,nullptr);
        glDisable(GL_BLEND);
        glDisable(GL_FRAMEBUFFER_SRGB);
    }
    check("frame");
    return final_fbo;
}

void Renderer::read_rgba(uint8_t* bytes,size_t count) {
    require(ready,"no completed frame");
    const size_t stride=size_t(width)*4;
    require(bytes && count==stride*height,"expected width * height * 4 RGBA bytes");
    glBindFramebuffer(GL_READ_FRAMEBUFFER,final_fbo);
    glReadBuffer(GL_COLOR_ATTACHMENT0);
    glReadnPixels(0,0,width,height,GL_RGBA,GL_UNSIGNED_BYTE,GLsizei(count),bytes);
    check("read pixels");
}

void Renderer::pixels(uint8_t* bytes,size_t count) {
    read_rgba(bytes,count);
    const size_t stride=size_t(width)*4;
    // OpenGL starts at the bottom left. Reuse the caller's storage.
    for(int y=0;y<height/2;++y) {
        auto* a=bytes+y*stride;
        std::swap_ranges(a,a+stride,bytes+(height-1-y)*stride);
    }
}

void Renderer::capture(const std::string& path) {
    require(ready,"no completed frame");
    std::vector<uint8_t> bytes(size_t(width)*height*4);
    read_rgba(bytes.data(),bytes.size());
    png_image image{};
    image.version=PNG_IMAGE_VERSION;
    image.width=width;
    image.height=height;
    image.format=PNG_FORMAT_RGBA;
    image.flags|=PNG_IMAGE_FLAG_FAST;
    FILE* file=std::fopen(path.c_str(),"wbx");
    require(file!=nullptr,"capture needs a new path in a writable directory");
    int ok=png_image_write_to_stdio(&image,file,0,bytes.data(),-4*width,nullptr);
    png_image_free(&image);
    int closed=std::fclose(file);
    require(ok && closed==0,"PNG output failed");
}

BwHit Renderer::pick(uint32_t x,uint32_t y) {
    require(ready,"no completed frame");
    require(x<uint32_t(width) && y<uint32_t(height),"pixel outside view");
    const int row=sample_scale*(height-1-int(y));
    const int col=sample_scale*int(x);
    const int n=sample_scale;
    glBindFramebuffer(GL_READ_FRAMEBUFFER,scene_fbo);
    glReadBuffer(GL_COLOR_ATTACHMENT1);
    uint32_t names[4][4]{};
    glReadPixels(col,row,n,n,GL_RGBA_INTEGER,GL_UNSIGNED_INT,names);
    float depths[4]{};
    glReadPixels(col,row,n,n,GL_DEPTH_COMPONENT,GL_FLOAT,depths);
    glReadBuffer(GL_COLOR_ATTACHMENT2);
    float normals[4][4]{};
    glReadPixels(col,row,n,n,GL_RGBA,GL_FLOAT,normals);
    check("pick");
    // Reversed depth. Preserve the nearest covered subsample and its own metadata.
    auto i=std::max_element(depths,depths+n*n)-depths;
    const auto& id=names[i];
    const auto& pixel=normals[i];
    return {id[0]|(uint64_t(id[1])<<32),depths[i],id[2],{pixel[0],pixel[1],pixel[2]}};
}
}
