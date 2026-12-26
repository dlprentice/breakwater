#include "geometry.hpp"
#include <cgltf.h>
#include <glm/gtc/type_ptr.hpp>
#include <json-c/json.h>
#include <png.h>
#include <algorithm>
#include <cstring>
#include <map>
#include <memory>
#include <unordered_set>

extern "C" int bw_png_bytes(const uint8_t*,size_t,uint32_t,uint32_t,uint8_t*);

namespace bw {
namespace {
using glm::vec2;
using glm::vec3;
using glm::vec4;
constexpr size_t vertex_limit=4'000'000, index_limit=12'000'000;
constexpr size_t pixels_limit=64*1024*1024;

void prepare(Geometry& g, Part& p) {
    const auto& m=p.surface;
    require(finite(xyz(m.color)) && finite(xyz(m.emission)) &&
            m.roughness>=0 && m.roughness<=1 && m.metallic>=0 && m.metallic<=1 &&
            std::isfinite(p.normal_scale), "invalid material factors");
    require(!p.vertices.empty() && !p.indices.empty() && p.indices.size()%3==0,"expected complete triangles");
    std::vector<vec3> tangents(p.vertices.size(),vec3(0)), bitangents(p.vertices.size(),vec3(0));
    for(auto& v:p.vertices) {
        const vec3 x=xyz(v.position), n=xyz(v.normal);
        require(finite(x) && finite(n) && finite(xyz(v.color)) && std::isfinite(v.alpha) &&
                std::isfinite(v.u) && std::isfinite(v.v) && finite(xyz(v.tangent)) &&
                (v.sign==1 || v.sign==-1) && glm::dot(n,n)>1e-16f,"invalid vertex");
        v.normal=pack(glm::normalize(n));
        g.low=glm::min(g.low,x);
        g.high=glm::max(g.high,x);
    }
    // A mirrored UV seam cannot share a single generated tangent sign.
    std::vector<int> signs(p.vertices.size());
    std::vector<uint32_t> opposite(p.vertices.size(),UINT32_MAX);
    for(size_t i=0;i<p.indices.size();i+=3) {
        const auto a=p.indices[i], b=p.indices[i+1], c=p.indices[i+2];
        require(std::max({a,b,c})<signs.size(),"triangle references a missing vertex");
        const auto& va=p.vertices[a];
        const auto& vb=p.vertices[b];
        const auto& vc=p.vertices[c];
        const vec3 x=xyz(vb.position)-xyz(va.position), y=xyz(vc.position)-xyz(va.position);
        const vec2 u(vb.u-va.u,vb.v-va.v), v(vc.u-va.u,vc.v-va.v);
        float det=u.x*v.y-u.y*v.x;
        if(std::abs(det)<1e-12f) continue;
        const vec3 t=(x*v.y-y*u.y)/det, bt=(y*u.x-x*v.x)/det;
        for(size_t corner=i;corner<i+3;++corner) {
            auto& j=p.indices[corner];
            const auto& src=p.vertices[j];
            if(glm::dot(xyz(src.tangent),xyz(src.tangent))<1e-12f) {
                int sign=glm::dot(glm::cross(xyz(src.normal),t),bt)<0?-1:1;
                if(!signs[j]) signs[j]=sign;
                if(signs[j]!=sign) {
                    if(opposite[j]==UINT32_MAX) {
                        require(p.vertices.size()<vertex_limit,"tangent seam budget exceeded");
                        opposite[j]=uint32_t(p.vertices.size());
                        auto copy=src;
                        p.vertices.push_back(copy);
                        tangents.emplace_back(0);
                        bitangents.emplace_back(0);
                    }
                    j=opposite[j];
                }
            }
            tangents[j]+=t;
            bitangents[j]+=bt;
        }
    }
    for(size_t i=0;i<p.vertices.size();++i) {
        auto& v=p.vertices[i];
        vec3 n=xyz(v.normal), t=xyz(v.tangent);
        const bool generate=glm::dot(t,t)<1e-12f;
        if(generate) t=tangents[i];
        t-=n*glm::dot(n,t);
        if(glm::dot(t,t)<1e-12f)
            t=glm::cross(std::abs(n.y)<0.9f?vec3(0,1,0):vec3(1,0,0),n);
        v.tangent=pack(glm::normalize(t));
        if(generate) v.sign=glm::dot(glm::cross(n,t),bitangents[i])<0?-1.f:1.f;
        require(finite(xyz(v.tangent)), "degenerate tangent");
    }
}

struct Reader {
    Geometry g;
    std::map<const cgltf_image*,int> images;
    std::map<const cgltf_material*,size_t> groups;
    std::unordered_set<const cgltf_node*> active;
    std::unordered_set<std::string> ids;
    size_t pixels=0, vertices=0, indices=0;
    const cgltf_data& data;
    const std::string& selector;

    Reader(const cgltf_data& d,const std::string& s) : data(d),selector(s) {}

    int image(const cgltf_texture_view& view, Sampler& sampler) {
        if(!view.texture) return -1;
        if(auto a=view.texture->sampler) {
            if(a->wrap_s) sampler.s=a->wrap_s;
            if(a->wrap_t) sampler.t=a->wrap_t;
            if(a->min_filter) sampler.min_filter=a->min_filter;
            if(a->mag_filter) sampler.mag_filter=a->mag_filter;
            auto wrap=[](int v) { return v==10497 || v==33071 || v==33648; };
            auto filter=[](int v) { return v==9728 || v==9729; };
            require(wrap(sampler.s) && wrap(sampler.t) && filter(sampler.mag_filter) &&
                    (filter(sampler.min_filter) || (sampler.min_filter>=9984 && sampler.min_filter<=9987)),
                    "invalid texture sampler");
        }
        auto* img=view.texture->image;
        require(view.texcoord==0 && !view.has_transform,"expected untransformed UV0");
        require(img && img->buffer_view && img->mime_type && std::strcmp(img->mime_type,"image/png")==0,
                "textures must be embedded PNGs");
        if(auto i=images.find(img);i!=images.end()) return i->second;
        png_image info{};
        info.version=PNG_IMAGE_VERSION;
        auto release=[](png_image* p) { png_image_free(p); };
        std::unique_ptr<png_image,decltype(release)> guard(&info,release);
        auto* v=img->buffer_view;
        require(png_image_begin_read_from_memory(&info,cgltf_buffer_view_data(v),v->size),"PNG header failed");
        require(info.width && info.height && info.width<=8192 && info.height<=8192,"unsupported texture size");
        pixels+=size_t(info.width)*info.height;
        require(pixels<=pixels_limit,"texture budget exceeded");
        info.format=PNG_FORMAT_RGBA;
        Pixels& out=g.images.emplace_back();
        out.width=info.width;
        out.height=info.height;
        out.rgba.resize(PNG_IMAGE_SIZE(info));
        require(bw_png_bytes(cgltf_buffer_view_data(v),v->size,out.width,out.height,out.rgba.data()),
                "PNG decode failed");
        return images.emplace(img,int(g.images.size()-1)).first->second;
    }

    Part& part(const cgltf_material* m) {
        auto [it,added]=groups.emplace(m,g.parts.size());
        if(!added) return g.parts[it->second];
        auto& p=g.parts.emplace_back();
        p.surface={{1,1,1},1,{0,0,0},1,0,0};
        if(!m) return p;
        require(m->alpha_mode==cgltf_alpha_mode_opaque && !m->has_transmission && !m->unlit &&
                !m->has_pbr_specular_glossiness,"only opaque metallic-roughness materials are available");
        const auto& a=m->pbr_metallic_roughness;
        const auto strength=m->has_emissive_strength?m->emissive_strength.emissive_strength:1.f;
        p.material=uint32_t(m-data.materials)+1;
        p.surface={pack(glm::make_vec3(a.base_color_factor)),a.roughness_factor,
                   pack(glm::make_vec3(m->emissive_factor)*strength),a.metallic_factor,
                   uint32_t(m->double_sided),0};
        p.maps={image(a.base_color_texture,p.samplers[0]),image(m->normal_texture,p.samplers[1]),
                image(a.metallic_roughness_texture,p.samplers[2]),image(m->emissive_texture,p.samplers[3])};
        p.normal_scale=m->normal_texture.scale;
        return p;
    }

    void primitive(const cgltf_primitive& prim,const glm::mat4& world) {
        require(prim.type==cgltf_primitive_type_triangles && !prim.targets_count &&
                !prim.has_draco_mesh_compression,"expected uncompressed rigid triangles");
        auto& p=part(prim.material);
        const auto attribute=[&](cgltf_attribute_type t) { return cgltf_find_accessor(&prim,t,0); };
        auto pos=attribute(cgltf_attribute_type_position);
        auto normal=attribute(cgltf_attribute_type_normal);
        auto tex=attribute(cgltf_attribute_type_texcoord);
        auto tangent=attribute(cgltf_attribute_type_tangent);
        auto color=attribute(cgltf_attribute_type_color);
        require(pos && normal && pos->type==cgltf_type_vec3 && normal->type==cgltf_type_vec3,
                "expected POSITION and NORMAL");
        require(!tex || tex->type==cgltf_type_vec2,"invalid UV0");
        require(tex || *std::max_element(p.maps.begin(),p.maps.end())<0,"textured surface has no UV0");
        require(!tangent || tangent->type==cgltf_type_vec4,"expected tangent with sign");
        require(!color || color->type==cgltf_type_vec3 || color->type==cgltf_type_vec4,"invalid COLOR_0");
        for(auto a:{pos,normal,tex,tangent,color}) {
            require(!a || (a->count==pos->count && !a->is_sparse && a->buffer_view),
                    "missing, mismatched or sparse attribute");
        }
        const auto count=prim.indices?prim.indices->count:pos->count;
        require(count && count%3==0 && (!prim.indices || (!prim.indices->is_sparse && prim.indices->buffer_view)),
                "invalid triangle list");
        vertices+=pos->count;
        indices+=count;
        require(vertices<=vertex_limit && indices<=index_limit,"geometry budget exceeded");
        const auto linear=glm::mat3(world);
        const float det=glm::determinant(linear);
        require(std::isfinite(det) && std::abs(det)>1e-15f,"singular node transform");
        auto normal_matrix=glm::transpose(glm::inverse(linear));
        auto offset=uint32_t(p.vertices.size());
        for(size_t i=0;i<pos->count;++i) {
            const auto read=[i](const cgltf_accessor* a,vec4 fallback) {
                if(a) {
                    float values[4]{};
                    require(cgltf_accessor_read_float(a,i,values,4),"invalid vertex read");
                    for(size_t k=0;k<cgltf_num_components(a->type);++k) fallback[k]=values[k];
                }
                return fallback;
            };
            const auto x=read(pos,vec4(0,0,0,1)), n=read(normal,vec4(0)), uv=read(tex,vec4(0));
            const auto t=read(tangent,vec4(0,0,0,1)), rgb=read(color,vec4(1));
            p.vertices.push_back({pack(world*x),pack(normal_matrix*vec3(n)),uv.x,uv.y,
                                  pack(linear*vec3(t)),det<0?-t.w:t.w,pack(rgb),rgb.w});
        }
        for(size_t i=0;i<count;i+=3) {
            for(size_t j=0;j<3;++j) {
                const size_t k=i+(det<0 && j?3-j:j);
                const size_t index=prim.indices?cgltf_accessor_read_index(prim.indices,k):k;
                require(index<pos->count,"invalid index");
                p.indices.push_back(offset+uint32_t(index));
            }
        }
    }

    bool select(const cgltf_node& node) {
        std::string_view name=node.name?node.name:"";
        if(selector.empty()) return true;
        if(selector.front()=='=') return name==std::string_view(selector).substr(1);
        if(selector.front()!='#') return name.starts_with(selector);
        if(!node.extras.data) return false;
        std::unique_ptr<json_object,decltype(&json_object_put)> extras(
            json_tokener_parse(node.extras.data),json_object_put);
        json_object *id=nullptr;
        if(!extras || !json_object_object_get_ex(extras.get(),"breakwater_id",&id)) return false;
        require(json_object_is_type(id,json_type_string),"breakwater_id must be a nonempty string");
        std::string key=json_object_get_string(id);
        require(!key.empty() && ids.insert(key).second,"empty or duplicate breakwater_id");
        return key==std::string_view(selector).substr(1);
    }

    void visit(const cgltf_node* n,glm::mat4 parent,bool inherited,int depth) {
        require(n && depth<128 && active.insert(n).second,"invalid node hierarchy");
        glm::mat4 local;
        cgltf_node_transform_local(n,glm::value_ptr(local));
        auto world=parent*local;
        bool selected=select(*n) || inherited;
        if(selected && n->mesh) {
            require(!n->skin && !n->has_mesh_gpu_instancing,"expected rigid mesh nodes");
            for(size_t i=0;i<n->mesh->primitives_count;++i) primitive(n->mesh->primitives[i],world);
        }
        for(size_t i=0;i<n->children_count;++i) visit(n->children[i],world,selected,depth+1);
    }
};
}

Geometry mesh(std::span<const BwVertex> vertices,std::span<const uint32_t> indices,const BwSurface& surface) {
    require(vertices.size()<=vertex_limit && indices.size()<=index_limit,"geometry budget exceeded");
    Geometry g;
    Part& p=g.parts.emplace_back();
    p.surface=surface;
    p.material=1;
    p.vertices.assign(vertices.begin(),vertices.end());
    p.indices.assign(indices.begin(),indices.end());
    prepare(g,p);
    return g;
}

Geometry load_glb(std::span<const uint8_t> bytes,const std::string& selector) {
    require(bytes.size()>=20 && bytes.size()<=512*1024*1024,"invalid GLB size");
    cgltf_options opt{};
    opt.type=cgltf_file_type_glb;
    cgltf_data* raw=nullptr;
    require(cgltf_parse(&opt,bytes.data(),bytes.size(),&raw)==cgltf_result_success,"GLB decode failed");
    std::unique_ptr<cgltf_data,decltype(&cgltf_free)> d(raw,cgltf_free);
    require(d->buffers_count==1 && !d->buffers[0].uri && d->bin && d->buffers[0].size<=d->bin_size,
            "expected a single embedded GLB buffer");
    require(cgltf_load_buffers(&opt,d.get(),nullptr)==cgltf_result_success,"missing embedded mesh data");
    require(cgltf_validate(d.get())==cgltf_result_success,"GLB validation failed");
    for(size_t i=0;i<d->extensions_required_count;++i)
        require(std::strcmp(d->extensions_required[i],"KHR_materials_emissive_strength")==0,
                "unavailable required glTF extension");
    const auto scene=d->scene?d->scene:d->scenes;
    require(scene && scene->nodes_count,"expected a nonempty scene");
    Reader reader(*d,selector);
    for(size_t i=0;i<scene->nodes_count;++i) reader.visit(scene->nodes[i],glm::mat4(1.f),false,0);
    require(!reader.g.parts.empty(),"no matching mesh nodes");
    for(auto& p:reader.g.parts) prepare(reader.g,p);
    return std::move(reader.g);
}
}
