#pragma once
#include "platform.hpp"
#include <map>
#include <memory>
#include <unordered_map>

namespace bw {
inline constexpr size_t water_corner_limit=64;
inline constexpr size_t ripple_limit=16;
inline constexpr size_t particle_limit=8192;
struct WaterMask;

struct Resources {
    Resources()=default;
    Resources(const Resources&)=delete;
    ~Resources();
    GLuint texture();
    GLuint buffer();
    GLuint vao();
    GLuint framebuffer();
    std::vector<GLuint> textures,buffers,arrays,frames;
};

struct Program {
    Program()=default;
    Program(const Program&)=delete;
    ~Program();
    void build(const char* vertex,const char* fragment);
    GLint loc(const char* name);
    void use() const { glUseProgram(id); }
    void mat(const char*,const glm::mat4&);
    void vec(const char*,glm::vec3);
    void scalar(const char* name,float x) { glUniform1f(loc(name),x); }
    void integer(const char* name,uint32_t x) { glUniform1ui(loc(name),x); }
private:
    GLuint id=0;
    std::map<std::string,GLint,std::less<>> uniforms;
};

struct Section {
    GLuint array=0;
    GLsizei count=0;
    BwSurface surface{};
    uint32_t material=0, mask=0;
    float normal_scale=1;
    GLuint textures[4]{};
};

struct Asset {
    Resources owned;
    std::vector<Section> parts;
    glm::vec3 center{}, half{};
    bool retained=false;
    explicit Asset(const Geometry&);
};

class Renderer {
public:
    void start(int w,int h,int scale,bool filter);
    void replace(uint64_t id,const Geometry& geometry);
    void drop(uint64_t id);
    void overlay(std::span<const BwOverlay>,std::span<const uint32_t>);
    void ripples(std::span<const BwRipple>);
    void particles(std::span<const BwParticle>);
    void lights(std::span<const BwLamp>);
    void sky_image(uint32_t,uint32_t,std::span<const BwVec3>,bool);
    void sky_view(const BwSkyView&);
    void haze(const BwHaze&);
    void reset();
    void seal_assets();
    void rewind();
    GLuint draw(const BwView& view,std::span<const BwInstance> items,const BwWater* water=nullptr,
                std::span<const BwWaterCorner> dry={});
    void readback_ready(bool value) { ready=value; }
    void capture(const std::string& path);
    void pixels(uint8_t* bytes,size_t count);
    BwHit pick(uint32_t x,uint32_t y);
private:
    void read_rgba(uint8_t* bytes,size_t count);
    int width=0, height=0, sample_scale=1;
    static constexpr int resolution=2048;
    bool ready=false;
    Resources owned;
    Program sun, scene, lamp_scene, post, flat, edge;
    static constexpr int cube_size=512, shadow_limit=4;
    struct Cube {
        bool valid=false;
        BwVec3 position{};
        float range=0;
        std::vector<BwInstance> casters;
    } cubes[shadow_limit];
    std::vector<BwLamp> lamps;
    struct Sprites {
        Resources owned;
        Program billboards,reduce;
        Program water[2],post[2];
        GLuint layer=0,glow=0,layer_fbo=0,glow_fbo=0,array=0,buffer=0;
        GLuint density=0;
    };
    std::unique_ptr<Sprites> sprites;
    std::vector<BwParticle> batch;
    std::vector<BwRipple> rings;
    void prepare_particles();
    void paint_particles(const BwView&,const glm::mat4&,const BwWater*,bool);
    void reduce_particles();
    struct Panorama {
        Resources owned;
        GLuint texture=0;
        int height=0;
        glm::vec3 north{},south{};
    };
    struct Sky {
        std::shared_ptr<Panorama> image,second;
        BwSkyView pose{0.f,1.f,1,0.f};
    } sky, retained_sky;
    BwHaze mist{},retained_mist{};
    struct Weather {
        Program ordinary,lamps,reflection,water,composite;
    };
    std::unique_ptr<Weather> weather;
    void prepare_weather();
    bool custom_air() const { return sky.image || mist.enabled; }
    std::unique_ptr<Resources> cube_storage;
    GLuint cube_fbo=0, cube_texture=0;
    void local_shadows(std::span<const BwInstance>);
    void light_uniforms(Program&);
    void invalidate_shadows();
    static constexpr float mirror_scale=.8f;
    struct Pool {
        Resources owned;
        Program surface, reflection;
        GLuint mirror=0, behind=0, distance=0, fbo=0;
        int width=0, height=0;
    };
    std::unique_ptr<Pool> pool;
    void ensure_pool();
    void reflect(const BwView&,std::span<const BwInstance>,const glm::mat4&,const glm::mat4&,float);
    void liquid(const BwView&,const BwWater&,const BwInstance&,const glm::mat4&,const glm::mat4&,const WaterMask&);
    GLuint encoded=0, edge_fbo=0;
    GLuint flat_array=0, flat_vertices=0, flat_indices=0;
    std::vector<BwOverlay> vertices;
    std::vector<uint32_t> indices;
    GLuint shadow=0, hdr=0, normal=0, ids=0, depth=0, screen=0, empty=0;
    GLuint shadow_fbo=0, scene_fbo=0, final_fbo=0;
    std::unordered_map<uint64_t,std::unique_ptr<Asset>> assets;
    bool sealed=false;
    void clear_frame();
    GLuint target(GLenum format,int w,int h,int levels=1);
    void lighting(Program&,const BwView&,float projected_height=0.f);
    void submit(Program&,std::span<const BwInstance>,const glm::mat4&, bool, bool two_sided=false);
};
}
