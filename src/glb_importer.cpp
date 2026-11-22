#include "engine/performance_timeline.hpp"
#include "engine/glb_importer.hpp"
#include "engine/mesh_optimizer.hpp"
#include <cgltf.h>
#include "material_delivery.hpp"
#include <optional>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <unordered_map>
#include <unordered_set>
#ifndef __EMSCRIPTEN__
#include <fstream>
#endif

namespace engine {
namespace {
using Clock=std::chrono::steady_clock;
double elapsed(Clock::time_point t) { return std::chrono::duration<double,std::milli>(Clock::now()-t).count(); }
void require(bool ok,const char* message) { if(!ok) throw std::runtime_error(std::string("GLB: ")+message); }
float finite(float f) { require(std::isfinite(f),"non-finite attribute");return f; }
Vec3 vec(const float* p) { return {finite(p[0]),finite(p[1]),finite(p[2])}; }
struct Budget {
    std::size_t used=0,limit;
    struct alignas(std::max_align_t) Header { std::size_t size; };
    static void* alloc(void* user,std::size_t size) {
        auto& b=*static_cast<Budget*>(user);
        if(size>b.limit-b.used || size>SIZE_MAX-sizeof(Header)) return nullptr;
        auto* p=static_cast<Header*>(std::malloc(sizeof(Header)+size));if(!p) return nullptr;
        p->size=size;b.used+=size;return p+1;
    }
    static void free(void* user,void* ptr) {
        if(!ptr) return;
        auto* p=static_cast<Header*>(ptr)-1;static_cast<Budget*>(user)->used-=p->size;std::free(p);
    }
};
void validate(const GlbImportOptions& o) {
    require(o.maxFileBytes&&o.maxVertices&&o.maxIndices&&o.parserMemoryBytes&&o.maxTextureBytes&&o.maxAnimationBytes&&o.maxMorphBytes&&o.maxMorphTargets,
        "invalid resource limits");
    require(o.maxVertices<=UINT32_MAX&&o.maxIndices<=UINT32_MAX&&std::isfinite(o.animationSampleRate)&&o.animationSampleRate>=1&&o.animationSampleRate<=120,
        "invalid geometry limits or sample rate");
    require(o.textureLimits.maxFileBytes&&o.textureLimits.maxDimension&&o.textureLimits.maxDecodedBytes,"invalid texture limits");
}
std::vector<float> unpack(const cgltf_accessor* a,cgltf_type type,std::size_t limit) {
    require(a&&a->type==type,"missing or incorrectly typed accessor");
    const auto width=cgltf_num_components(type);
    require(a->count<=limit/sizeof(float)/width,"accessor exceeds decoded memory limit");
    std::vector<float> out(a->count*width);
    require(cgltf_accessor_unpack_floats(a,out.data(),out.size())==out.size(),"cannot read accessor");
    for(auto f:out) finite(f);
    return out;
}
const cgltf_accessor* attribute(const cgltf_attribute* attrs,std::size_t count,cgltf_attribute_type type,int index=0) {
    for(std::size_t i=0;i<count;++i) if(attrs[i].type==type&&attrs[i].index==index) return attrs[i].data;
    return nullptr;
}
JointPose localPose(const cgltf_node& n) {
    if(!n.has_matrix) return {vec(n.translation),vec(n.scale),{n.rotation[0],n.rotation[1],n.rotation[2],n.rotation[3]}};
    Mat4 m;std::copy_n(n.matrix,16,m.m.begin());
    JointPose p;p.translation={m.m[12],m.m[13],m.m[14]};
    Vec3 axes[3]={{m.m[0],m.m[1],m.m[2]},{m.m[4],m.m[5],m.m[6]},{m.m[8],m.m[9],m.m[10]}};
    p.scale={std::sqrt(dot(axes[0],axes[0])),std::sqrt(dot(axes[1],axes[1])),std::sqrt(dot(axes[2],axes[2]))};
    if(dot(axes[0],cross(axes[1],axes[2]))<0) p.scale.x=-p.scale.x;
    require(std::abs(p.scale.x)>1e-8f&&p.scale.y>1e-8f&&p.scale.z>1e-8f,"singular node matrix");
    axes[0]=axes[0]*(1/p.scale.x);axes[1]=axes[1]*(1/p.scale.y);axes[2]=axes[2]*(1/p.scale.z);
    float r[3][3]={{axes[0].x,axes[1].x,axes[2].x},{axes[0].y,axes[1].y,axes[2].y},{axes[0].z,axes[1].z,axes[2].z}};
    float q[4]{};const float trace=r[0][0]+r[1][1]+r[2][2];
    if(trace>0) { const float s=std::sqrt(trace+1)*2;q[3]=s/4;q[0]=(r[2][1]-r[1][2])/s;q[1]=(r[0][2]-r[2][0])/s;q[2]=(r[1][0]-r[0][1])/s; }
    else { int i=0;if(r[1][1]>r[i][i]) i=1;if(r[2][2]>r[i][i]) i=2;int j=(i+1)%3,k=(i+2)%3;
        const float s=std::sqrt(1+r[i][i]-r[j][j]-r[k][k])*2;q[i]=s/4;q[j]=(r[i][j]+r[j][i])/s;q[k]=(r[i][k]+r[k][i])/s;q[3]=(r[k][j]-r[j][k])/s; }
    p.rotation={q[0],q[1],q[2],q[3]};const auto rebuilt=p.matrix();
    for(int i=0;i<16;++i) require(std::abs(rebuilt.m[i]-finite(m.m[i]))<0.002f*std::max(1.f,std::abs(m.m[i])),"unsupported sheared node matrix");
    return p;
}
std::vector<std::byte> dataUri(std::string_view uri,std::size_t limit) {
    const auto comma=uri.find(',');require(comma!=uri.npos&&uri.substr(0,comma).ends_with(";base64"),"unsupported image data URI");
    auto s=uri.substr(comma+1);require(s.size()%4==0&&s.size()/4<=limit/3+1,"invalid or oversized base64 image");
    std::vector<std::byte> out;out.reserve(std::min(limit,s.size()/4*3));
    unsigned value=0,bits=0;bool padding=false;
    for(char c:s) {
        if(c=='=') { padding=true;continue; }
        require(!padding,"invalid base64 padding");
        const auto index=std::string_view("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/").find(c);
        require(index!=std::string_view::npos,"invalid base64 image");value=(value<<6)|unsigned(index);bits+=6;
        if(bits>=8) { bits-=8;require(out.size()<limit,"image exceeds file limit");out.push_back(std::byte((value>>bits)&255)); }
    }
    return out;
}
struct UvMapping {
    int set=0;Vec2 offset{},scale{1,1};float rotation=0;
    bool operator==(const UvMapping& b) const {return set==b.set&&offset.x==b.offset.x&&offset.y==b.offset.y&&scale.x==b.scale.x&&scale.y==b.scale.y&&rotation==b.rotation;}
};
UvMapping mapping(const cgltf_texture_view& view) {
    UvMapping m;m.set=view.texcoord;
    if(view.has_transform) {const auto& t=view.transform;m.offset={finite(t.offset[0]),finite(t.offset[1])};m.scale={finite(t.scale[0]),finite(t.scale[1])};m.rotation=finite(t.rotation);if(t.has_texcoord)m.set=t.texcoord;}
    require(m.set>=0,"invalid texture coordinate set");return m;
}
struct Import {
    const GlbImportOptions& o;cgltf_data& d;Mesh& mesh;
    std::shared_ptr<Skeleton> skeleton;
    std::unordered_map<const cgltf_node*,std::uint32_t> joints;
    std::unordered_map<const cgltf_node*,std::size_t> morphBases;
    std::unordered_map<const cgltf_texture*,std::shared_ptr<const Texture>> textures;
    std::unordered_map<const cgltf_material*,std::uint32_t> materials;
    std::unordered_map<const cgltf_material*,std::size_t> remainingMaterialUses;
    std::vector<UvMapping> materialUvs;
    std::vector<bool> materialAtlas;
    std::vector<std::array<std::shared_ptr<const Texture>,17>> rawMaterialMaps;
    std::map<std::size_t,material_delivery::Json> manifestBindings;
    std::size_t textureBytes=0;double decodeMs=0;
    Import(const GlbImportOptions& options,cgltf_data& data,Mesh& result):o(options),d(data),mesh(result) {}
    void warn(std::string message) { if(std::find(mesh.warnings.begin(),mesh.warnings.end(),message)==mesh.warnings.end()) mesh.warnings.push_back(std::move(message)); }
    std::uint32_t joint(const cgltf_node* n) {
        if(auto it=joints.find(n);it!=joints.end()) return it->second;
        const auto parent=n->parent ? std::int32_t(joint(n->parent)) : -1;
        require(joints.size()<256,"skeleton exceeds 256 hierarchy joints");const auto id=std::uint32_t(joints.size());
        joints[n]=id;skeleton->joints.push_back({n->name?n->name:"Node",parent,localPose(*n)});return id;
    }
    std::uint32_t binding(const cgltf_node* n,const Mat4& inverse) {
        require(skeleton->bindings.size()<1024,"exceeds 1024 skin bindings");
        auto id=std::uint32_t(skeleton->bindings.size());skeleton->bindings.push_back({joint(n),inverse});return id;
    }
    std::shared_ptr<const Texture> texture(const cgltf_texture_view& view,const UvMapping& primary) {
        if(!view.texture) return {};
        (void)primary; // Independent mappings are retained and rebaked per primitive below.
        if(auto it=textures.find(view.texture);it!=textures.end()) return it->second;
        const auto* image=view.texture->image;
        if(!image) { warn("Texture has no supported PNG/JPEG source");return {}; }
        std::vector<std::byte> owned;std::span<const std::byte> bytes;
        if(image->buffer_view) { auto* v=image->buffer_view;bytes={reinterpret_cast<const std::byte*>(cgltf_buffer_view_data(v)),v->size}; }
        else if(image->uri) {
            const std::string_view uri(image->uri);
            if(uri.starts_with("data:")) owned=dataUri(uri,o.textureLimits.maxFileBytes);
            else if(o.resolveTexture) {std::string decoded(uri);cgltf_decode_uri(decoded.data());decoded.resize(std::strlen(decoded.c_str()));owned=o.resolveTexture(decoded);}
            bytes=owned;
        }
        if(bytes.empty()) { warn(std::string("Missing companion texture: ")+(image->uri?image->uri:"unnamed"));return {}; }
        require(textureBytes<o.maxTextureBytes,"textures exceed total decoded memory limit");
        auto limits=o.textureLimits;limits.maxDecodedBytes=std::min(limits.maxDecodedBytes,o.maxTextureBytes-textureBytes);
        const auto start=Clock::now();auto decoded=Texture::loadMemory(bytes,image->name?image->name:"GLB texture",limits);
        auto result=std::make_shared<Texture>(*decoded);
        if(const auto* s=view.texture->sampler) {
            result->wrapU=s->wrap_s==cgltf_wrap_mode_clamp_to_edge?TextureWrap::Clamp:TextureWrap::Repeat;
            result->wrapV=s->wrap_t==cgltf_wrap_mode_clamp_to_edge?TextureWrap::Clamp:TextureWrap::Repeat;
            // Mirrored repeat is retained by the bounded per-primitive atlas path.
        }
        decodeMs+=elapsed(start);textureBytes+=result->pixels.size();textures[view.texture]=result;return result;
    }
    std::uint32_t material(const cgltf_material* m) {
        if(auto it=materials.find(m);it!=materials.end()) return it->second;
        auto result=std::make_shared<Material>();result->roughness=1;result->metallic=1;UvMapping primary;
        if(m) {
            result->name=m->name?m->name:"GLB material";const auto& p=m->pbr_metallic_roughness;
            for(const auto* view:{&p.base_color_texture,&p.metallic_roughness_texture,&m->normal_texture,&m->occlusion_texture,&m->emissive_texture}) if(view->texture) {primary=mapping(*view);break;}
            result->baseColor=vec(p.base_color_factor);result->opacity=p.base_color_factor[3];result->roughness=p.roughness_factor;result->metallic=p.metallic_factor;
            result->baseColorTexture=texture(p.base_color_texture,primary);result->metallicRoughnessTexture=texture(p.metallic_roughness_texture,primary);
            result->normalTexture=texture(m->normal_texture,primary);result->normalScale=m->normal_texture.scale;
            result->occlusionTexture=texture(m->occlusion_texture,primary);result->occlusionStrength=m->occlusion_texture.scale;
            result->emissive=vec(m->emissive_factor)*(m->has_emissive_strength?m->emissive_strength.emissive_strength:1);
            result->emissiveTexture=texture(m->emissive_texture,primary);result->doubleSided=m->double_sided;
            result->alphaMode=m->alpha_mode==cgltf_alpha_mode_blend?AlphaMode::Blend:m->alpha_mode==cgltf_alpha_mode_mask?AlphaMode::Mask:AlphaMode::Opaque;
            result->alphaCutoff=m->alpha_cutoff;result->shader=m->unlit?MaterialShader::Unlit:MaterialShader::Pbr;
            auto& a=result->advanced;
            if(m->has_clearcoat){a.clearcoat=m->clearcoat.clearcoat_factor;a.clearcoatRoughness=m->clearcoat.clearcoat_roughness_factor;if(m->clearcoat.clearcoat_normal_texture.texture)a.clearcoatNormalScale=m->clearcoat.clearcoat_normal_texture.scale;}
            if(m->has_transmission)a.transmission=m->transmission.transmission_factor;
            if(m->has_volume){a.thickness=m->volume.thickness_factor;a.attenuationColor=vec(m->volume.attenuation_color);a.attenuationDistance=std::isfinite(m->volume.attenuation_distance)&&m->volume.attenuation_distance<=1000000?m->volume.attenuation_distance:0;}
            if(m->has_ior)a.ior=m->ior.ior;
            if(m->has_specular){a.specular=.5f*m->specular.specular_factor;if(m->specular.specular_color_factor[0]!=1||m->specular.specular_color_factor[1]!=1||m->specular.specular_color_factor[2]!=1)warn("Colored dielectric specular is approximated by neutral specular reflectance");}
            if(m->has_sheen){a.sheenColor=vec(m->sheen.sheen_color_factor);a.sheen=std::max({a.sheenColor.x,a.sheenColor.y,a.sheenColor.z})>0?1:0;a.sheenRoughness=m->sheen.sheen_roughness_factor;}
            if(m->has_anisotropy){a.anisotropy=m->anisotropy.anisotropy_strength;a.anisotropyRotation=m->anisotropy.anisotropy_rotation;}
            if(m->has_diffuse_transmission){a.subsurface=m->diffuse_transmission.diffuse_transmission_factor;a.subsurfaceColor=vec(m->diffuse_transmission.diffuse_transmission_color_factor);warn("Diffuse transmission uses the portable wrapped/backlit subsurface approximation");}
            if(m->has_pbr_specular_glossiness||m->has_iridescence||m->has_dispersion)warn("Unsupported advanced optical model approximated by the portable material recipe");
            if(a.clearcoat||a.transmission||a.subsurface||a.sheen||a.anisotropy)warn("Advanced material uses WebEngine's portable shading approximation");
            const auto sourceIndex=std::size_t(m-d.materials);
            if(auto found=manifestBindings.find(sourceIndex);found!=manifestBindings.end())material_delivery::apply(found->second,*result,mesh.warnings);
        }
        bool atlas=false;MapTextures source{};
        if(m){auto views=mapViews(m);for(std::size_t i=0;i<mapCount;++i)if(views[i]->texture){source[i]=texture(*views[i],primary);if(!(mapping(*views[i])==primary)||(views[i]->texture->sampler&&(views[i]->texture->sampler->wrap_s==cgltf_wrap_mode_mirrored_repeat||views[i]->texture->sampler->wrap_t==cgltf_wrap_mode_mirrored_repeat)))atlas=true;}
            for(auto group:{std::array<int,4>{5,6,8,9},std::array<int,4>{10,11,15,16},std::array<int,4>{12,13,14,-1}}){const Texture* first=nullptr;for(auto index:group)if(index>=0&&source[index]){if(first&&(source[index]->wrapU!=first->wrapU||source[index]->wrapV!=first->wrapV))atlas=true;first=source[index].get();}}
            if(!atlas)packDirect(m,*result,source);
        }
        result->validate();auto id=std::uint32_t(mesh.materials.size());materials[m]=id;mesh.materials.push_back(result);materialUvs.push_back(primary);materialAtlas.push_back(atlas);if(!atlas)source={};rawMaterialMaps.push_back(std::move(source));releaseUnusedTextures();return id;
    }
    static constexpr std::size_t mapCount=17;
    using MapTextures=std::array<std::shared_ptr<const Texture>,mapCount>;
    static std::array<const cgltf_texture_view*,mapCount> mapViews(const cgltf_material* m){
        const auto& p=m->pbr_metallic_roughness;
        return {&p.base_color_texture,&p.metallic_roughness_texture,&m->normal_texture,&m->occlusion_texture,&m->emissive_texture,
            &m->clearcoat.clearcoat_texture,&m->clearcoat.clearcoat_roughness_texture,&m->clearcoat.clearcoat_normal_texture,
            &m->transmission.transmission_texture,&m->volume.thickness_texture,&m->sheen.sheen_color_texture,&m->sheen.sheen_roughness_texture,
            &m->anisotropy.anisotropy_texture,&m->specular.specular_texture,&m->specular.specular_color_texture,
            &m->diffuse_transmission.diffuse_transmission_color_texture,&m->diffuse_transmission.diffuse_transmission_texture};
    }
    static bool colorMap(std::size_t i){return i==0||i==4||i==10||i==14||i==15;}
    static float toLinear(float v){return v<=.04045f?v/12.92f:std::pow((v+.055f)/1.055f,2.4f);}
    static float toSrgb(float v){v=std::clamp(v,0.f,1.f);return v<=.0031308f?v*12.92f:1.055f*std::pow(v,1/2.4f)-.055f;}
    static std::array<float,4> sampleMap(const Texture& t,const cgltf_texture_view& view,Vec2 uv,bool color){
        const auto* sampler=view.texture->sampler;const auto wrapU=sampler?sampler->wrap_s:cgltf_wrap_mode_repeat,wrapV=sampler?sampler->wrap_t:cgltf_wrap_mode_repeat;
        auto address=[](float value,cgltf_wrap_mode mode){if(mode==cgltf_wrap_mode_clamp_to_edge)return std::clamp(value,0.f,1.f);if(mode==cgltf_wrap_mode_mirrored_repeat){float x=std::fmod(value,2.f);if(x<0)x+=2;return x>1?2-x:x;}return value-std::floor(value);};
        const float x=address(uv.x,wrapU)*t.width-.5f,y=address(uv.y,wrapV)*t.height-.5f;const int x0=int(std::floor(x)),y0=int(std::floor(y));const float fx=x-x0,fy=y-y0;
        auto pixel=[&](int px,int py,int channel){auto index=[](int v,int size,cgltf_wrap_mode mode){if(mode==cgltf_wrap_mode_repeat){v%=size;if(v<0)v+=size;return v;}return std::clamp(v,0,size-1);};const float value=t.pixels[(std::size_t(index(py,int(t.height),wrapV))*t.width+index(px,int(t.width),wrapU))*4+channel]/255.f;return color&&channel<3?toLinear(value):value;};
        std::array<float,4> result{};for(int c=0;c<4;++c)result[c]=(pixel(x0,y0,c)*(1-fx)+pixel(x0+1,y0,c)*fx)*(1-fy)+(pixel(x0,y0+1,c)*(1-fx)+pixel(x0+1,y0+1,c)*fx)*fy;return result;
    }
    using Outputs=std::array<std::shared_ptr<Texture>,9>;
    Outputs allocateMaps(const MapTextures& source,std::size_t dimension,bool atlas){
        Outputs output;std::array<bool,9> needed{};for(std::size_t i=0;i<5;++i)needed[i]=atlas&&bool(source[i]);
        needed[5]=bool(source[5]||source[6]||source[8]||source[9]);needed[6]=bool(source[7]);needed[7]=bool(source[10]||source[11]||source[15]||source[16]);needed[8]=bool(source[12]||source[13]||source[14]);
        for(std::size_t i=0;i<9;++i)if(needed[i]){const auto height=dimension*(i==7?2:1),size=dimension*height*4;require(dimension<=o.textureLimits.maxDimension&&height<=o.textureLimits.maxDimension,"packed material texture exceeds dimension limit");require(textureBytes<=o.maxTextureBytes&&size<=o.maxTextureBytes-textureBytes,"packed material textures exceed total texture memory limit");auto t=std::make_shared<Texture>();t->name="GLB packed material channel "+std::to_string(i);t->width=std::uint32_t(dimension);t->height=std::uint32_t(height);t->wrapU=t->wrapV=atlas?TextureWrap::Clamp:TextureWrap::Repeat;t->pixels.resize(size);textureBytes+=size;output[i]=std::move(t);}
        return output;
    }
    static void pixel(Texture& texture,std::size_t x,std::size_t y,std::array<float,4> color,bool srgb){for(std::size_t c=0;c<4;++c){float v=color[c];if(srgb&&c<3)v=toSrgb(v);texture.pixels[(y*texture.width+x)*4+c]=std::uint8_t(std::lround(std::clamp(v,0.f,1.f)*255));}}
    static void packPixel(Outputs& output,std::size_t x,std::size_t y,const std::array<std::array<float,4>,mapCount>& raw){
        for(std::size_t i=0;i<5;++i)if(output[i])pixel(*output[i],x,y,raw[i],colorMap(i));
        if(output[5])pixel(*output[5],x,y,{raw[5][0],raw[6][1],raw[8][0],raw[9][1]},false);
        if(output[6])pixel(*output[6],x,y,raw[7],false);
        if(output[7]){pixel(*output[7],x,y,{raw[10][0],raw[10][1],raw[10][2],raw[11][3]},true);pixel(*output[7],x,y+output[7]->height/2,{raw[15][0],raw[15][1],raw[15][2],raw[16][0]},true);}
        if(output[8])pixel(*output[8],x,y,{raw[12][0],raw[12][1],raw[12][2],raw[13][3]*(raw[14][0]*.2126f+raw[14][1]*.7152f+raw[14][2]*.0722f)},false);
    }
    static std::array<std::array<float,4>,mapCount> neutralSamples(){std::array<std::array<float,4>,mapCount> result;for(auto& c:result)c={1,1,1,1};result[2]=result[7]={.5f,.5f,1,1};result[12]={1,.5f,1,1};return result;}
    static void bindMaps(Material& m,const Outputs& output,bool atlas){if(atlas){m.baseColorTexture=output[0];m.metallicRoughnessTexture=output[1];m.normalTexture=output[2];m.occlusionTexture=output[3];m.emissiveTexture=output[4];}m.advanced.surfaceTexture=output[5];m.advanced.coatNormalTexture=output[6];m.advanced.colorTexture=output[7];m.advanced.anisotropyTexture=output[8];}
    void releaseUnusedTextures(){for(auto it=textures.begin();it!=textures.end();){if(it->second.use_count()==1){require(textureBytes>=it->second->pixels.size(),"texture budget accounting underflow");textureBytes-=it->second->pixels.size();it=textures.erase(it);}else ++it;}}
    void packDirect(const cgltf_material* m,Material& material,const MapTextures& source){
        bool any=false;for(std::size_t i=5;i<mapCount;++i)any=any||bool(source[i]);if(!any)return;
        const auto views=mapViews(m);Outputs outputs;
        const std::array<std::array<int,4>,4> groups={std::array<int,4>{5,6,8,9},std::array<int,4>{7,-1,-1,-1},std::array<int,4>{10,11,15,16},std::array<int,4>{12,13,14,-1}};
        for(std::size_t group=0;group<4;++group){MapTextures subset{};std::size_t dimension=1;bool needed=false;
            for(int index:groups[group])if(index>=0&&source[index]){needed=true;subset[index]=source[index];dimension=std::max<std::size_t>(dimension,std::max(source[index]->width,source[index]->height));}
            if(!needed)continue;
            dimension=std::min<std::size_t>(dimension,std::min<std::size_t>(2048,o.textureLimits.maxDimension/(group==2?2:1)));require(dimension>0,"packed material dimension limit is zero");
            auto output=allocateMaps(subset,dimension,false);
            for(std::size_t y=0;y<dimension;++y)for(std::size_t x=0;x<dimension;++x){auto raw=neutralSamples();const Vec2 uv{(x+.5f)/dimension,(y+.5f)/dimension};for(int index:groups[group])if(index>=0&&source[index])raw[index]=sampleMap(*source[index],*views[index],uv,colorMap(index));packPixel(output,x,y,raw);}
            outputs[group+5]=output[group+5];
            for(int index:groups[group])if(index>=0&&source[index]){outputs[group+5]->wrapU=source[index]->wrapU;outputs[group+5]->wrapV=source[index]->wrapV;break;}
        }
        bindMaps(material,outputs,false);
        warn("Advanced material maps repacked to portable channels; filtering and colored dielectric specular may be approximated");
    }

    bool rebakeRectangle(const cgltf_primitive& primitive,std::uint32_t materialId,std::size_t base){
        const auto& source=rawMaterialMaps.at(materialId);const auto views=mapViews(primitive.material);const auto primary=materialUvs[materialId];
        if(std::abs(primary.scale.x)<1e-8f||std::abs(primary.scale.y)<1e-8f)return false;
        for(std::size_t i=0;i<mapCount;++i)if(source[i]){const auto m=mapping(*views[i]);if(m.set!=primary.set)return false;if((i==2||i==7||i==12)&&(m.rotation!=primary.rotation||m.scale.x*primary.scale.x<=0||m.scale.y*primary.scale.y<=0))return false;}
        require(attribute(primitive.attributes,primitive.attributes_count,cgltf_attribute_type_texcoord,primary.set),"independent material mapping is missing its UV set");
        Vec2 low=mesh.vertices[base].uv,high=low;for(std::size_t i=base;i<mesh.vertices.size();++i){const auto uv=mesh.vertices[i].uv;low.x=std::min(low.x,uv.x);low.y=std::min(low.y,uv.y);high.x=std::max(high.x,uv.x);high.y=std::max(high.y,uv.y);}
        const Vec2 extent{std::max(1e-6f,high.x-low.x),std::max(1e-6f,high.y-low.y)};
        std::size_t dimension=1;for(auto& t:source)if(t)dimension=std::max<std::size_t>(dimension,std::max(t->width,t->height));const bool bands=source[10]||source[11]||source[15]||source[16];dimension=std::min<std::size_t>(dimension,std::min<std::size_t>(2048,o.textureLimits.maxDimension/(bands?2:1)));
        std::size_t units=0;for(std::size_t i=0;i<5;++i)units+=bool(source[i]);units+=bool(source[5]||source[6]||source[8]||source[9])+bool(source[7])+2*bool(bands)+bool(source[12]||source[13]||source[14]);require(textureBytes<=o.maxTextureBytes,"material texture budget exceeded");while(dimension>1&&dimension*dimension*4*units>o.maxTextureBytes-textureBytes)dimension/=2;require(dimension>=8,"independent material mapping cannot fit minimum detail in texture budget");
        auto output=allocateMaps(source,dimension,true);const float c=std::cos(primary.rotation),s=std::sin(primary.rotation);
        for(std::size_t y=0;y<dimension;++y)for(std::size_t x=0;x<dimension;++x){const float u=low.x+(x+.5f)/dimension*extent.x-primary.offset.x,v=low.y+(y+.5f)/dimension*extent.y-primary.offset.y;const Vec2 original{(c*u+s*v)/primary.scale.x,(-s*u+c*v)/primary.scale.y};auto raw=neutralSamples();
            for(std::size_t i=0;i<mapCount;++i)if(source[i]){const auto m=mapping(*views[i]);const float a=original.x*m.scale.x,b=original.y*m.scale.y,mc=std::cos(m.rotation),ms=std::sin(m.rotation);raw[i]=sampleMap(*source[i],*views[i],{m.offset.x+mc*a-ms*b,m.offset.y+ms*a+mc*b},colorMap(i));}packPixel(output,x,y,raw);
        }
        for(std::size_t i=base;i<mesh.vertices.size();++i){auto& uv=mesh.vertices[i].uv;uv={(uv.x-low.x)/extent.x,(uv.y-low.y)/extent.y};}
        auto material=std::make_shared<Material>(*mesh.materials[materialId]);bindMaps(*material,output,true);if(material->advanced.uvSpeed.x||material->advanced.uvSpeed.y){material->advanced.uvSpeed={};warn("UV animation frozen for independently mapped textures; rectangular bake preserves exported static appearance");}
        material->validate();mesh.parts.back().materialIndex=std::uint32_t(mesh.materials.size());mesh.materials.push_back(material);materialUvs.push_back({});materialAtlas.push_back(false);rawMaterialMaps.push_back({});
        warn("Independent transforms sharing a UV set rebaked over the primitive UV bounds; filtering and texture detail are approximated");return true;
    }

    void rebakeMappings(const cgltf_primitive& primitive,std::uint32_t materialId,std::size_t base,std::size_t first){
        if(!materialAtlas[materialId])return;
        if(rebakeRectangle(primitive,materialId,base))return;
        const auto& original=*mesh.materials[materialId];auto material=std::make_shared<Material>(original);
        const auto views=mapViews(primitive.material);const auto source=rawMaterialMaps.at(materialId);
        std::array<std::vector<float>,mapCount> coordinates;std::array<UvMapping,mapCount> mappings;
        const auto vertexCount=mesh.vertices.size()-base;
        for(std::size_t i=0;i<mapCount;++i)if(source[i]){mappings[i]=mapping(*views[i]);auto* uv=attribute(primitive.attributes,primitive.attributes_count,cgltf_attribute_type_texcoord,mappings[i].set);require(uv&&uv->count==vertexCount,"independent material mapping is missing its UV set");coordinates[i]=unpack(uv,cgltf_type_vec2,o.parserMemoryBytes);}
        const auto triangleCount=(mesh.indices.size()-first)/3;require(triangleCount>0,"empty material atlas");
        const std::size_t grid=std::size_t(std::ceil(std::sqrt(double(triangleCount))));
        const bool bands=source[10]||source[11]||source[15]||source[16];const std::size_t dimensionLimit=std::min<std::size_t>(2048,o.textureLimits.maxDimension/(bands?2:1));
        require(grid<=dimensionLimit/8,"independent material UV atlas exceeds triangle budget");std::size_t sourceSize=256;for(auto& t:source)if(t)sourceSize=std::max<std::size_t>(sourceSize,std::max(t->width,t->height));
        auto cell=std::clamp<std::size_t>(std::min(sourceSize,dimensionLimit)/grid,8,128);std::size_t dimension=1;while(dimension<grid*cell)dimension*=2;require(dimension<=dimensionLimit,"independent material UV atlas exceeds dimension limit");
        std::size_t units=0;for(std::size_t i=0;i<5;++i)units+=bool(source[i]);units+=bool(source[5]||source[6]||source[8]||source[9])+bool(source[7])+2*bool(bands)+bool(source[12]||source[13]||source[14]);
        require(textureBytes<=o.maxTextureBytes,"material texture budget exceeded");while(dimension>1&&dimension*dimension*4*units>o.maxTextureBytes-textureBytes){dimension/=2;cell=std::min(cell,dimension/grid);}
        require(cell>=8,"independent UV atlas cannot fit minimum detail in the texture budget");
        require(triangleCount<=(o.maxVertices-base)/3,"independent UV seams exceed vertex limit");require(mesh.morphTargets.empty()||base+triangleCount*3<=o.maxMorphBytes/sizeof(Vec3)/3/mesh.morphTargets.size(),"independent UV seams exceed morph memory limit");
        auto output=allocateMaps(source,dimension,true);
        const std::vector<Vertex> oldVertices(mesh.vertices.begin()+base,mesh.vertices.end());std::vector<SkinVertex> oldSkin;if(skeleton)oldSkin.assign(mesh.skin.begin()+base,mesh.skin.end());const std::vector<std::uint32_t> oldIndices(mesh.indices.begin()+first,mesh.indices.end());
        std::vector<std::vector<Vec3>> morphPositions,morphNormals;for(auto& target:mesh.morphTargets){morphPositions.emplace_back(target.positions.begin()+base,target.positions.end());morphNormals.emplace_back(target.normals.begin()+base,target.normals.end());target.positions.resize(base);target.normals.resize(base);}
        mesh.vertices.resize(base);if(skeleton)mesh.skin.resize(base);
        auto coordinate=[&](std::size_t map,std::size_t index){const auto& m=mappings[map];const auto& a=coordinates[map];const float u=a[index*2]*m.scale.x,v=a[index*2+1]*m.scale.y,c=std::cos(m.rotation),s=std::sin(m.rotation);return Vec2{finite(m.offset.x+c*u-s*v),finite(m.offset.y+s*u+c*v)};};
        auto basis=[](Vec3 normal,Vec3 u,Vec3 v){Vec3 t=normalized(u-normal*dot(normal,u));if(dot(t,t)<.5f)t=normalized(cross(std::abs(normal.y)<.9f?Vec3{0,1,0}:Vec3{1,0,0},normal));Vec3 b=normalized(cross(normal,t));if(dot(b,v)<0)b=b*-1;return std::array<Vec3,2>{t,b};};
        for(std::size_t triangle=0;triangle<triangleCount;++triangle){const std::array<std::size_t,3> ids={oldIndices[triangle*3]-base,oldIndices[triangle*3+1]-base,oldIndices[triangle*3+2]-base};const auto x=(triangle%grid)*cell,y=(triangle/grid)*cell;const float pad=2,extent=float(cell)-2*pad-1;
            const std::array<Vec2,3> uv={Vec2{(x+pad+.5f)/dimension,(y+pad+.5f)/dimension},Vec2{(x+pad+.5f+extent)/dimension,(y+pad+.5f)/dimension},Vec2{(x+pad+.5f)/dimension,(y+pad+.5f+extent)/dimension}};
            for(std::size_t k=0;k<3;++k){auto vertex=oldVertices[ids[k]];vertex.uv=uv[k];mesh.indices[first+triangle*3+k]=std::uint32_t(mesh.vertices.size());mesh.vertices.push_back(vertex);if(skeleton)mesh.skin.push_back(oldSkin[ids[k]]);for(std::size_t t=0;t<mesh.morphTargets.size();++t){mesh.morphTargets[t].positions.push_back(morphPositions[t][ids[k]]);mesh.morphTargets[t].normals.push_back(morphNormals[t][ids[k]]);}}
            const Vec3 e1=oldVertices[ids[1]].position-oldVertices[ids[0]].position,e2=oldVertices[ids[2]].position-oldVertices[ids[0]].position;
            std::array<std::array<Vec2,3>,mapCount> oldUv;std::array<Vec3,mapCount> oldU,oldV;
            for(std::size_t map=0;map<mapCount;++map)if(source[map]){oldUv[map]={coordinate(map,ids[0]),coordinate(map,ids[1]),coordinate(map,ids[2])};oldU[map]=e1;oldV[map]=e2;if(map==2||map==7){const auto& u=oldUv[map];const float du1=u[1].x-u[0].x,dv1=u[1].y-u[0].y,du2=u[2].x-u[0].x,dv2=u[2].y-u[0].y,det=du1*dv2-du2*dv1;if(std::abs(det)>1e-12f){oldU[map]=(e1*dv2-e2*dv1)*(1/det);oldV[map]=(e2*du1-e1*du2)*(1/det);}else warn("Degenerate source normal-map UV triangle uses the geometric tangent frame");}}
            for(std::size_t py=0;py<cell;++py)for(std::size_t px=0;px<cell;++px){float b=std::max(0.f,(float(px)-pad)/extent),c=std::max(0.f,(float(py)-pad)/extent);if(b+c>1){const float scale=1/(b+c);b*=scale;c*=scale;}const float a=1-b-c;auto raw=neutralSamples();
                for(std::size_t map=0;map<mapCount;++map)if(source[map]){const auto& u=oldUv[map];raw[map]=sampleMap(*source[map],*views[map],{u[0].x*a+u[1].x*b+u[2].x*c,u[0].y*a+u[1].y*b+u[2].y*c},colorMap(map));if(map==2||map==7){auto& color=raw[map];const auto n=normalized(oldVertices[ids[0]].normal*a+oldVertices[ids[1]].normal*b+oldVertices[ids[2]].normal*c);const auto oldFrame=basis(n,oldU[map],oldV[map]),newFrame=basis(n,e1,e2);const auto tangent=normalized(Vec3{color[0]*2-1,color[1]*2-1,color[2]*2-1});const auto world=oldFrame[0]*tangent.x+oldFrame[1]*tangent.y+n*tangent.z;color[0]=dot(world,newFrame[0])*.5f+.5f;color[1]=dot(world,newFrame[1])*.5f+.5f;color[2]=dot(world,n)*.5f+.5f;}}
                packPixel(output,x+px,y+py,raw);
            }
        }
        bindMaps(*material,output,true);if(material->advanced.uvSpeed.x||material->advanced.uvSpeed.y){material->advanced.uvSpeed={};warn("UV animation frozen for a material with independently mapped textures; atlas preserves its exported static appearance");}
        material->validate();mesh.parts.back().materialIndex=std::uint32_t(mesh.materials.size());mesh.materials.push_back(material);materialUvs.push_back({});materialAtlas.push_back(false);rawMaterialMaps.push_back({});
        warn("Independent texture UV sets/transforms rebaked into a bounded per-triangle atlas; texture detail and filtering are approximated");
    }

    void geometry(const cgltf_node& node) {
        if(!node.mesh) return;
        require(!node.has_mesh_gpu_instancing,"EXT_mesh_gpu_instancing is unsupported");
        Mat4 world;cgltf_node_transform_world(&node,world.m.data());for(auto f:world.m) finite(f);
        const auto inv=inverseAffine(world),normal=transpose(inv);
        const bool mirrored=dot(Vec3{world.m[0],world.m[1],world.m[2]},cross(Vec3{world.m[4],world.m[5],world.m[6]},Vec3{world.m[8],world.m[9],world.m[10]}))<0;
        std::vector<std::uint32_t> skinBindings;std::uint32_t rigid=0;
        if(skeleton) {
            rigid=binding(&node,inv);
            if(node.skin) {
                const auto* skin=node.skin;std::vector<float> ib;
                if(skin->inverse_bind_matrices) {require(skin->inverse_bind_matrices->count==skin->joints_count,"inverse bind count mismatch");ib=unpack(skin->inverse_bind_matrices,cgltf_type_mat4,o.parserMemoryBytes);}
                for(std::size_t j=0;j<skin->joints_count;++j) {
                    auto matrix=Mat4::identity();if(!ib.empty()) std::copy_n(ib.data()+j*16,16,matrix.m.begin());
                    skinBindings.push_back(binding(skin->joints[j],matrix*inv));
                }
            }
        }
        const auto morphBase=mesh.morphTargets.size();
        const auto targetCount=node.mesh->primitives_count?node.mesh->primitives[0].targets_count:0;
        if(targetCount) morphBases.emplace(&node,morphBase);
        require(targetCount<=o.maxMorphTargets-morphBase,"morph target count exceeds limit");
        require(morphBase+targetCount==0||mesh.vertices.size()<=o.maxMorphBytes/sizeof(Vec3)/3/(morphBase+targetCount),"morph memory limit exceeded");
        for(std::size_t t=0;t<targetCount;++t) {
            MorphTarget target;target.name=std::string(node.name?node.name:"Mesh")+"/"+(t<node.mesh->target_names_count?node.mesh->target_names[t]:std::to_string(t));
            for(auto& existing:mesh.morphTargets) if(existing.name==target.name) target.name+="/"+std::to_string(morphBase+t);
            target.defaultWeight=finite(t<node.weights_count?node.weights[t]:t<node.mesh->weights_count?node.mesh->weights[t]:0);
            target.positions.resize(mesh.vertices.size());target.normals.resize(mesh.vertices.size());mesh.morphTargets.push_back(std::move(target));
        }
        for(std::size_t pi=0;pi<node.mesh->primitives_count;++pi) {
            const auto& p=node.mesh->primitives[pi];require(!p.has_draco_mesh_compression,"Draco compression is unsupported");
            require(p.targets_count==targetCount,"inconsistent morph target counts");
            if(p.type!=cgltf_primitive_type_triangles&&p.type!=cgltf_primitive_type_triangle_strip&&p.type!=cgltf_primitive_type_triangle_fan) {warn("Non-triangle primitive omitted");continue;}
            auto attr=[&](cgltf_attribute_type type,int index=0){return attribute(p.attributes,p.attributes_count,type,index);};
            auto* positions=attr(cgltf_attribute_type_position);require(positions,"primitive has no positions");const auto count=positions->count;
            require(count<=o.maxVertices-mesh.vertices.size(),"vertex count exceeds limit");
            require(!p.indices||!p.indices->is_sparse,"sparse index accessors are unsupported");
            const auto sourceCount=p.indices?p.indices->count:count;
            require(sourceCount>=3,"primitive has fewer than three indices");
            const auto triangleCount=p.type==cgltf_primitive_type_triangles?sourceCount/3:sourceCount-2;
            require(p.type!=cgltf_primitive_type_triangles||sourceCount%3==0,"invalid triangle index count");
            require(triangleCount<=(o.maxIndices-mesh.indices.size())/3,"index count exceeds limit");
            require(mesh.morphTargets.empty()||(mesh.vertices.size()+count)<=o.maxMorphBytes/sizeof(Vec3)/3/mesh.morphTargets.size(),"morph memory limit exceeded");
            auto stream=[&](const cgltf_accessor* a,cgltf_type type){if(!a)return std::vector<float>{};require(a->count==count,"vertex attribute counts differ");return unpack(a,type,o.parserMemoryBytes);};
            const auto mat=material(p.material);const auto& mapping=materialUvs[mat];
            const auto pos=stream(positions,cgltf_type_vec3),norm=stream(attr(cgltf_attribute_type_normal),cgltf_type_vec3),uv=stream(attr(cgltf_attribute_type_texcoord,mapping.set),cgltf_type_vec2);
            const auto& materialAsset=*mesh.materials[mat];
            if(uv.empty()&&(materialAsset.baseColorTexture||materialAsset.metallicRoughnessTexture||materialAsset.normalTexture||materialAsset.occlusionTexture||materialAsset.emissiveTexture)) warn("Primitive is missing the material texture coordinate set; using (0,0)");
            const auto js=stream(attr(cgltf_attribute_type_joints),cgltf_type_vec4),ws=stream(attr(cgltf_attribute_type_weights),cgltf_type_vec4);
            const auto js1=stream(attr(cgltf_attribute_type_joints,1),cgltf_type_vec4),ws1=stream(attr(cgltf_attribute_type_weights,1),cgltf_type_vec4);
            for(std::size_t a=0;a<p.attributes_count;++a) if(p.attributes[a].type==cgltf_attribute_type_joints&&p.attributes[a].index>1) warn("Skin influence sets beyond JOINTS_1 are unsupported and omitted");
            require(js.empty()==ws.empty()&&js1.empty()==ws1.empty(),"joints/weights streams must be paired");
            require(!node.skin||!js.empty(),"skinned primitive is missing weights");
            const auto base=std::uint32_t(mesh.vertices.size()),first=std::uint32_t(mesh.indices.size());
            for(std::size_t v=0;v<count;++v) {
                const auto position=transformPoint(world,vec(pos.data()+v*3));finite(position.x);finite(position.y);finite(position.z);
                auto n=norm.empty()?Vec3{}:normalized(transformDirection(normal,vec(norm.data()+v*3)));
                if(!norm.empty()) require(dot(n,n)>0.5f,"degenerate vertex normal");
                Vec2 texcoord;
                if(!uv.empty()) {const float u=uv[v*2]*mapping.scale.x,w=uv[v*2+1]*mapping.scale.y,c=std::cos(mapping.rotation),s=std::sin(mapping.rotation);texcoord={finite(mapping.offset.x+c*u-s*w),finite(mapping.offset.y+s*u+c*w)};}
                mesh.vertices.push_back({position,n,texcoord});
                if(skeleton) {
                    SkinVertex sk;sk.joints[0]=rigid;
                    if(node.skin) {
                        std::vector<std::pair<float,std::uint32_t>> influences;
                        auto add=[&](const std::vector<float>& j,const std::vector<float>& w) { if(j.empty()) return;for(int k=0;k<4;++k) {
                            const auto index=j[v*4+k],weight=w[v*4+k];require(index>=0&&std::floor(index)==index&&index<skinBindings.size()&&weight>=0,"invalid skin influence");
                            if(weight>0) influences.emplace_back(weight,skinBindings[std::size_t(index)]);
                        }};add(js,ws);add(js1,ws1);
                        std::stable_sort(influences.begin(),influences.end(),[](auto a,auto b){return a.first>b.first;});
                        if(influences.size()>4) { influences.resize(4);warn("Skin influences reduced to the four strongest weights and normalized"); }
                        double sum=0;for(auto [w,j]:influences) sum+=w;
                        if(sum>0) {sk.weights={};for(std::size_t k=0;k<influences.size();++k){sk.weights[k]=float(influences[k].first/sum);sk.joints[k]=influences[k].second;}}
                    }
                    mesh.skin.push_back(sk);
                }
            }
            auto index=[&](std::size_t i) {const auto value=p.indices?cgltf_accessor_read_index(p.indices,i):i;require(value<count,"index outside vertex array");return base+std::uint32_t(value);};
            for(std::size_t t=0;t<triangleCount;++t) {
                std::uint32_t a,b,c;
                if(p.type==cgltf_primitive_type_triangles){a=index(t*3);b=index(t*3+1);c=index(t*3+2);}
                else if(p.type==cgltf_primitive_type_triangle_fan){a=index(0);b=index(t+1);c=index(t+2);}
                else {a=index(t);b=index(t+1);c=index(t+2);if(t%2) std::swap(a,b);}
                if(mirrored) std::swap(b,c);
                mesh.indices.insert(mesh.indices.end(),{a,b,c});
                if(norm.empty()) {const auto n=cross(mesh.vertices[b].position-mesh.vertices[a].position,mesh.vertices[c].position-mesh.vertices[a].position);for(auto i:{a,b,c}) mesh.vertices[i].normal=mesh.vertices[i].normal+n;}
            }
            if(norm.empty()) for(std::size_t v=base;v<mesh.vertices.size();++v) {auto& n=mesh.vertices[v].normal;n=normalized(n);if(dot(n,n)<0.5f)n={0,1,0};}
            mesh.parts.push_back({first,std::uint32_t(mesh.indices.size()-first),mat});
            for(auto& target:mesh.morphTargets) {target.positions.resize(mesh.vertices.size());target.normals.resize(mesh.vertices.size());}
            for(std::size_t t=0;t<targetCount;++t) {
                const auto& source=p.targets[t];auto& target=mesh.morphTargets[morphBase+t];
                const auto dp=stream(attribute(source.attributes,source.attributes_count,cgltf_attribute_type_position),cgltf_type_vec3);
                const auto dn=stream(attribute(source.attributes,source.attributes_count,cgltf_attribute_type_normal),cgltf_type_vec3);
                for(std::size_t v=0;v<count;++v) {
                    if(!dp.empty()) target.positions[base+v]=transformDirection(world,vec(dp.data()+v*3));
                    if(!dn.empty()&&!norm.empty()) target.normals[base+v]=normalized(transformDirection(normal,vec(norm.data()+v*3)+vec(dn.data()+v*3)))-mesh.vertices[base+v].normal;
                }
            }
            rebakeMappings(p,mat,base,first);
            auto& remaining=remainingMaterialUses.at(p.material);require(remaining>0,"invalid material use accounting");
            if(--remaining==0&&materialAtlas[mat]){rawMaterialMaps[mat]={};mesh.materials[mat]=Material::standard();releaseUnusedTextures();}
            if(attr(cgltf_attribute_type_color)) warn("Vertex colors are unsupported by the material vertex format");
        }
    }
    void animations() {
        if(!skeleton) return;
        require(d.animations_count<=64,"exceeds 64 animation clips");std::size_t bytes=0;
        for(std::size_t ai=0;ai<d.animations_count;++ai) {
            const auto& a=d.animations[ai];
            struct Channel {std::uint32_t joint;cgltf_animation_path_type path;cgltf_interpolation_type interpolation;std::vector<float> times,values;std::size_t width;};
            std::vector<Channel> channels;double end=0;std::size_t decoded=0;
            std::vector<MorphAnimationChannel> morphs;
            std::unordered_set<const cgltf_node*> morphNodes;
            std::unordered_set<std::uint64_t> targets;
            for(std::size_t ci=0;ci<a.channels_count;++ci) {
                const auto& c=a.channels[ci];require(c.target_node&&c.sampler,"invalid animation channel");
                if(c.target_path==cgltf_animation_path_type_weights) {
                    const auto base=morphBases.find(c.target_node);
                    if(base==morphBases.end()) continue; // Animation can also address nodes outside this scene.
                    require(morphNodes.insert(c.target_node).second,"duplicate morph animation channel");
                    const auto& sampler=*c.sampler;
                    require(sampler.input&&sampler.output&&sampler.input->component_type==cgltf_component_type_r_32f,
                        "morph animation time must use floating point seconds");
                    const auto type=sampler.output->component_type;
                    const bool normalizedInteger=sampler.output->normalized&&(type==cgltf_component_type_r_8||
                        type==cgltf_component_type_r_8u||type==cgltf_component_type_r_16||type==cgltf_component_type_r_16u);
                    require(type==cgltf_component_type_r_32f||normalizedInteger,"invalid morph weight component type");
                    MorphAnimationChannel channel;
                    switch(sampler.interpolation) {
                    case cgltf_interpolation_type_step:channel.interpolation=MorphInterpolation::Step;break;
                    case cgltf_interpolation_type_linear:break;
                    case cgltf_interpolation_type_cubic_spline:channel.interpolation=MorphInterpolation::CubicSpline;break;
                    default:require(false,"unsupported morph interpolation");
                    }
                    const auto count=c.target_node->mesh->primitives[0].targets_count;
                    for(std::size_t i=0;i<count;++i) channel.targets.push_back(mesh.morphTargets[base->second+i].name);
                    channel.times=unpack(sampler.input,cgltf_type_scalar,std::min(o.maxAnimationBytes-bytes,o.maxAnimationBytes-decoded));
                    decoded+=channel.times.size()*sizeof(float);bytes+=channel.times.size()*sizeof(float);
                    channel.values=unpack(sampler.output,cgltf_type_scalar,std::min(o.maxAnimationBytes-bytes,o.maxAnimationBytes-decoded));
                    // cgltf divides signed normalized integers by the positive
                    // maximum; both negative endpoint encodings denote -1.
                    if(type==cgltf_component_type_r_8||type==cgltf_component_type_r_16)
                        for(auto& value:channel.values) value=std::max(value,-1.f);
                    decoded+=channel.values.size()*sizeof(float);bytes+=channel.values.size()*sizeof(float);
                    require(!channel.times.empty(),"empty morph animation");
                    end=std::max(end,double(channel.times.back()));
                    channel.validate(end);
                    morphs.push_back(std::move(channel));
                    continue;
                }
                auto it=joints.find(c.target_node);if(it==joints.end()) continue;
                require(!c.target_node->has_matrix,"animation targets a matrix node");
                require(targets.insert(std::uint64_t(it->second)*8+c.target_path).second,"duplicate animation channel");
                require(c.target_path==cgltf_animation_path_type_translation||c.target_path==cgltf_animation_path_type_rotation||c.target_path==cgltf_animation_path_type_scale,"unsupported animation path");
                const auto& s=*c.sampler;const std::size_t width=c.target_path==cgltf_animation_path_type_rotation?4:3;
                require(s.interpolation==cgltf_interpolation_type_linear||s.interpolation==cgltf_interpolation_type_step||s.interpolation==cgltf_interpolation_type_cubic_spline,"unsupported interpolation");
                auto times=unpack(s.input,cgltf_type_scalar,o.maxAnimationBytes-decoded);decoded+=times.size()*sizeof(float);
                auto values=unpack(s.output,width==4?cgltf_type_vec4:cgltf_type_vec3,o.maxAnimationBytes-decoded);decoded+=values.size()*sizeof(float);
                require(!times.empty()&&times.front()>=0,"invalid animation timestamps");
                for(std::size_t i=1;i<times.size();++i) require(times[i]>times[i-1],"animation timestamps must increase");
                require(values.size()/width/(s.interpolation==cgltf_interpolation_type_cubic_spline?3:1)==times.size()&&values.size()==times.size()*width*(s.interpolation==cgltf_interpolation_type_cubic_spline?3:1),"animation output count mismatch");
                end=std::max(end,double(times.back()));channels.push_back({it->second,c.target_path,s.interpolation,std::move(times),std::move(values),width});
            }
            if(channels.empty()&&morphs.empty()) continue;
            const double frameCount=std::max(1.0,std::ceil(end*o.animationSampleRate)+1);const auto frameBytes=skeleton->joints.size()*sizeof(JointPose);
            require(frameCount<=UINT32_MAX&&frameCount<=double((o.maxAnimationBytes-bytes)/frameBytes),"sampled animation exceeds memory limit");
            AnimationClip clip{a.name?a.name:"Animation",end,std::uint32_t(frameCount),{}};
            clip.morphs=std::move(morphs);
            clip.frames.reserve(clip.frameCount*skeleton->joints.size());bytes+=clip.frameCount*frameBytes;
            for(std::uint32_t frame=0;frame<clip.frameCount;++frame) {
                const auto offset=clip.frames.size();for(auto& j:skeleton->joints) clip.frames.push_back(j.bindPose);
                const double time=clip.frameCount>1?end*frame/(clip.frameCount-1):0;
                for(const auto& c:channels) {
                    auto upper=std::upper_bound(c.times.begin(),c.times.end(),float(time));
                    const auto left=upper==c.times.begin()?0:std::size_t(upper-c.times.begin()-1),right=std::min(left+1,c.times.size()-1);
                    const float dt=c.times[right]-c.times[left],u=dt>0?std::clamp(float((time-c.times[left])/dt),0.f,1.f):0;
                    const bool cubic=c.interpolation==cgltf_interpolation_type_cubic_spline;const auto stride=c.width*(cubic?3:1);
                    const float* av=c.values.data()+left*stride+(cubic?c.width:0);const float* bv=c.values.data()+right*stride+(cubic?c.width:0);
                    float v[4]{};
                    for(std::size_t k=0;k<c.width;++k) {
                        if(c.interpolation==cgltf_interpolation_type_step) v[k]=av[k];
                        else if(cubic) v[k]=(2*u*u*u-3*u*u+1)*av[k]+(u*u*u-2*u*u+u)*dt*av[c.width+k]+(-2*u*u*u+3*u*u)*bv[k]+(u*u*u-u*u)*dt*(bv-c.width)[k];
                        else v[k]=av[k]*(1-u)+bv[k]*u;
                    }
                    auto& pose=clip.frames[offset+c.joint];
                    if(c.path==cgltf_animation_path_type_translation) pose.translation=vec(v);
                    else if(c.path==cgltf_animation_path_type_scale) pose.scale=vec(v);
                    else if(c.interpolation==cgltf_interpolation_type_linear) {JointPose pa,pb;pa.rotation={av[0],av[1],av[2],av[3]};pb.rotation={bv[0],bv[1],bv[2],bv[3]};pose.rotation=blendPose(pa,pb,u).rotation;}
                    else {const auto length=std::sqrt(v[0]*v[0]+v[1]*v[1]+v[2]*v[2]+v[3]*v[3]);require(length>1e-8f,"invalid animated quaternion");pose.rotation={v[0]/length,v[1]/length,v[2]/length,v[3]/length};}
                }
            }
            skeleton->clips.push_back(std::move(clip));
        }
        skeleton->validate();mesh.skeleton=skeleton;
    }
};
}
std::shared_ptr<const Mesh> GlbImporter::loadMemory(std::span<const std::byte> bytes,const GlbImportOptions& o) {
    ProfileScope profile(ProfileCategory::Loading,"GLB import");
    const auto start=Clock::now();if(o.measurements)*o.measurements={};
    struct Timer {GlbImportMeasurements* m;Clock::time_point start;~Timer(){if(m)m->totalMs=elapsed(start);}} timer{o.measurements,start};
    validate(o);require(!bytes.empty()&&bytes.size()<=o.maxFileBytes,"empty file or file size limit exceeded");
    std::optional<material_delivery::Bundle> delivery;
    if(bytes.size()>=4&&material_delivery::u32(bytes,0)==0x04034b50){delivery=material_delivery::bundle(bytes,o.maxFileBytes);bytes=delivery->glb;}
    Budget budget{0,o.parserMemoryBytes};cgltf_options opts{};opts.type=cgltf_file_type_glb;opts.memory={Budget::alloc,Budget::free,&budget};
    cgltf_data* raw=nullptr;const auto parsed=cgltf_parse(&opts,bytes.data(),bytes.size(),&raw);
    std::unique_ptr<cgltf_data,decltype(&cgltf_free)> data(raw,cgltf_free);require(parsed==cgltf_result_success,"invalid binary glTF 2.0 container or parser memory limit");
    auto& d=*data;
    if(delivery){for(std::size_t i=0;i<d.images_count;++i)require(!d.images[i].uri,"bundle images must be embedded buffer views");}
    for(std::size_t i=0;i<d.extensions_required_count;++i) {
        const std::string_view e=d.extensions_required[i];require(e=="KHR_materials_unlit"||e=="KHR_materials_emissive_strength"||e=="KHR_mesh_quantization"||e=="KHR_texture_transform"||e=="KHR_materials_clearcoat"||e=="KHR_materials_transmission"||e=="KHR_materials_volume"||e=="KHR_materials_ior"||e=="KHR_materials_specular"||e=="KHR_materials_sheen"||e=="KHR_materials_anisotropy"||e=="KHR_materials_diffuse_transmission","unsupported required glTF extension");
    }
    require(d.buffers_count==1&&!d.buffers[0].uri&&d.bin&&d.buffers[0].size<=d.bin_size,"GLB must contain one embedded geometry buffer");
    d.buffers[0].data=const_cast<void*>(d.bin);
    // Validate all byte ranges before cgltf's validator reads index data.
    for(std::size_t i=0;i<d.buffer_views_count;++i) {auto& v=d.buffer_views[i];require(!v.has_meshopt_compression,"meshopt compression is unsupported");require(v.buffer&&v.offset<=v.buffer->size&&v.size<=v.buffer->size-v.offset,"buffer view outside buffer");}
    for(std::size_t i=0;i<d.accessors_count;++i) {
        const auto& a=d.accessors[i];const auto size=cgltf_calc_size(a.type,a.component_type);
        require(a.count&&size&&a.stride>=size,"invalid accessor layout");
        if(a.buffer_view) require(a.offset<=a.buffer_view->size&&(a.count==0||(size<=a.buffer_view->size-a.offset&&(a.count-1)<=(a.buffer_view->size-a.offset-size)/a.stride)),"accessor outside buffer view");
        if(a.is_sparse) {
            const auto& s=a.sparse;const auto indexSize=cgltf_component_size(s.indices_component_type);
            require(indexSize&&s.count<=a.count&&s.indices_buffer_view&&s.values_buffer_view,"invalid sparse accessor");
            require(s.indices_byte_offset<=s.indices_buffer_view->size&&s.count<=(s.indices_buffer_view->size-s.indices_byte_offset)/indexSize&&s.values_byte_offset<=s.values_buffer_view->size&&s.count<=(s.values_buffer_view->size-s.values_byte_offset)/size,"sparse accessor outside buffer view");
        }
    }
    for(std::size_t i=0;i<d.nodes_count;++i) {auto* n=&d.nodes[i];std::size_t depth=0;for(auto* p=n;p;p=p->parent) require(++depth<=256,"cyclic or excessively deep node hierarchy");}
    require(cgltf_validate(&d)==cgltf_result_success,"invalid glTF data");
    if(o.measurements)o.measurements->parseMs=elapsed(start);
    const auto convert=Clock::now();auto result=std::make_shared<Mesh>();Import import{o,d,*result};
    std::optional<material_delivery::Json> manifest;
    if(d.extras.data){auto extras=material_delivery::Parser(d.extras.data).parse();if(extras.type==material_delivery::Json::Type::Object)if(auto* value=extras.find("WEBENGINE_materials"))manifest=*value;}
    if(delivery){require(manifest.has_value(),"bundle GLB is missing embedded material manifest");material_delivery::check(*manifest==delivery->manifest,"embedded and sidecar material manifests differ");}
    if(manifest)import.manifestBindings=material_delivery::bindings(*manifest,d.materials_count);
    const auto* scene=d.scene?d.scene:d.scenes_count?&d.scenes[0]:nullptr;
    std::vector<const cgltf_node*> nodes;std::unordered_set<const cgltf_node*> visited;
    std::function<void(const cgltf_node*)> visit=[&](const cgltf_node* n){require(visited.insert(n).second,"duplicate node in scene");nodes.push_back(n);for(std::size_t i=0;i<n->children_count;++i)visit(n->children[i]);};
    if(scene) {for(std::size_t i=0;i<scene->nodes_count;++i) visit(scene->nodes[i]);}
    else for(std::size_t i=0;i<d.nodes_count;++i) if(!d.nodes[i].parent) visit(&d.nodes[i]);
    const bool animated=d.animations_count||std::any_of(nodes.begin(),nodes.end(),[](auto* n){return n->skin!=nullptr;});
    if(animated) {import.skeleton=std::make_shared<Skeleton>();import.skeleton->bindings.push_back({});}
    for(auto* n:nodes)if(n->mesh)for(std::size_t i=0;i<n->mesh->primitives_count;++i){const auto& primitive=n->mesh->primitives[i];if(primitive.type==cgltf_primitive_type_triangles||primitive.type==cgltf_primitive_type_triangle_strip||primitive.type==cgltf_primitive_type_triangle_fan)++import.remainingMaterialUses[primitive.material];}
    for(auto* n:nodes) import.geometry(*n);
    // Temporary source materials are not runtime slots after a primitive-specific bake.
    std::vector<std::shared_ptr<const Material>> activeMaterials;std::vector<std::uint32_t> remap(result->materials.size(),UINT32_MAX);
    for(auto& part:result->parts){auto& target=remap.at(part.materialIndex);if(target==UINT32_MAX){target=std::uint32_t(activeMaterials.size());activeMaterials.push_back(result->materials[part.materialIndex]);}part.materialIndex=target;}result->materials=std::move(activeMaterials);
    import.rawMaterialMaps.clear();import.releaseUnusedTextures();
    require(!result->indices.empty(),"no triangle meshes in selected scene");import.animations();
    result->generateTangents();require(result->vertices.size()<=o.maxVertices,"tangent seams exceed vertex limit");
    require(result->morphTargets.empty()||result->vertices.size()<=o.maxMorphBytes/sizeof(Vec3)/3/result->morphTargets.size(),"morph memory limit exceeded");
    for(auto& target:result->morphTargets) {
        Mesh shape;shape.vertices=result->vertices;shape.indices=result->indices;
        for(std::size_t i=0;i<shape.vertices.size();++i) {shape.vertices[i].position=shape.vertices[i].position+target.positions[i];shape.vertices[i].normal=normalized(shape.vertices[i].normal+target.normals[i]);}
        shape.generateTangents();require(shape.vertices.size()==result->vertices.size(),"morph tangent topology differs from base");target.tangents.resize(shape.vertices.size());
        for(std::size_t i=0;i<shape.vertices.size();++i) {const auto& a=shape.vertices[i].tangent;const auto& b=result->vertices[i].tangent;target.tangents[i]={a[0]-b[0],a[1]-b[1],a[2]-b[2]};}
    }
    result->validateMorphTargets();
    if(o.measurements) {o.measurements->convertMs=std::max(0.0,elapsed(convert)-import.decodeMs);o.measurements->textureDecodeMs=import.decodeMs;o.measurements->decodedTextureBytes=import.textureBytes;o.measurements->decodedTextures=import.textures.size();o.measurements->inputVertices=result->vertices.size();}
    const auto optimize=Clock::now();if(o.optimizeMeshes) MeshOptimizer::optimize(*result);
    if(o.measurements) {o.measurements->optimizeMs=o.optimizeMeshes?elapsed(optimize):0;o.measurements->outputVertices=result->vertices.size();}
    return result;
}
#ifndef __EMSCRIPTEN__
std::shared_ptr<const Mesh> GlbImporter::loadFile(const std::filesystem::path& path,const GlbImportOptions& options) {
    validate(options);std::ifstream file(path,std::ios::binary|std::ios::ate);require(bool(file),"cannot open file");
    const auto size=file.tellg();require(size>=0&&std::uintmax_t(size)<=options.maxFileBytes,"file exceeds size limit");
    std::vector<std::byte> bytes(static_cast<std::size_t>(size));file.seekg(0);require(bool(file.read(reinterpret_cast<char*>(bytes.data()),std::streamsize(bytes.size()))),"cannot read file");
    auto configured=options;
    if(!configured.resolveTexture) {
        const auto root=std::filesystem::weakly_canonical(path.parent_path().empty()?std::filesystem::path("."):path.parent_path());
        configured.resolveTexture=[root,limit=options.textureLimits.maxFileBytes](std::string_view uri) {
            std::filesystem::path relative{std::string(uri)};if(relative.is_absolute()||relative.has_root_name())return std::vector<std::byte>{};
            const auto candidate=std::filesystem::weakly_canonical(root/relative);auto r=root.begin(),c=candidate.begin();
            for(;r!=root.end()&&c!=candidate.end()&&*r==*c;++r,++c){}if(r!=root.end())return std::vector<std::byte>{};
            std::ifstream image(candidate,std::ios::binary|std::ios::ate);if(!image)return std::vector<std::byte>{};
            const auto length=image.tellg();require(length>=0&&std::uintmax_t(length)<=limit,"companion image exceeds size limit");
            std::vector<std::byte> result(static_cast<std::size_t>(length));image.seekg(0);require(bool(image.read(reinterpret_cast<char*>(result.data()),std::streamsize(result.size()))),"cannot read image");return result;
        };
    }
    return loadMemory(bytes,configured);
}
#endif
}
