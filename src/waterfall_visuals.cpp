#include "waterfall_visuals.hpp"
#include "engine/mesh_component.hpp"
#include "engine/actor.hpp"
#include "engine/waterfall.hpp"
#include <stdexcept>

namespace engine {
namespace {
constexpr float spillwayWaveSpan = 9.4f;
}

std::array<float,2> spillwayMorphWeights(const WaterfallSettings& settings, double seconds) {
    settings.validate();
    if (settings.profile != WaterfallProfile::ClearSpillway || !std::isfinite(seconds))
        throw std::invalid_argument("Spillway motion needs a clear sheet and finite simulation time");
    if (settings.flowSpeed == 0) return {};
    // The fold traverses a standard flow over the free-fall time of the drop.
    const double rate = spillwayWaveSpan * std::sqrt((9.81 * settings.flowSpeed) / (3.0 * settings.dropHeight));
    const double angle = std::remainder(seconds, 2.0*pi/rate) * rate;
    return {static_cast<float>(std::cos(angle)), static_cast<float>(std::sin(angle))};
}
}

namespace engine::detail {
namespace {

// Periodic along V so both scrolling surfaces can run indefinitely without a seam.
float noise(float x, float v, int period) {
    const float y = v * period;
    const int ix = static_cast<int>(std::floor(x)), iy = static_cast<int>(std::floor(y));
    const auto sample = [period](int cx, int cy) {
        std::uint32_t h = static_cast<std::uint32_t>(cx) * 0x9e3779b9u
            + static_cast<std::uint32_t>((cy % period + period) % period) * 0x85ebca6bu;
        h ^= h >> 16;
        h *= 0x7feb352du;
        h ^= h >> 15;
        return static_cast<float>(h >> 8) / 16777215.f;
    };
    const auto smooth = [](float t) { return t*t*(3-2*t); };
    const float fx = smooth(x-std::floor(x)), fy = smooth(y-std::floor(y));
    return std::lerp(std::lerp(sample(ix, iy), sample(ix+1, iy), fx),
                     std::lerp(sample(ix, iy+1), sample(ix+1, iy+1), fx), fy);
}

template<class Sample>
std::shared_ptr<Texture> makeTexture(const char* name, unsigned width, unsigned height, Sample sample) {
    auto texture = std::make_shared<Texture>();
    texture->name = name;
    texture->width = width;
    texture->height = height;
    texture->wrapU = TextureWrap::Clamp;
    texture->pixels.reserve(width*height*4);
    for (unsigned y=0; y<height; ++y) {
        for (unsigned x=0; x<width; ++x) {
            const auto rgba = sample((x+.5f)/width, (y+.5f)/height);
            for (float channel : rgba)
                texture->pixels.push_back(static_cast<std::uint8_t>(std::clamp(channel, 0.f, 1.f)*255+.5f));
        }
    }
    return texture;
}

float sheetTileLength(const WaterfallSettings& settings) {
    return std::clamp(std::sqrt(settings.dropHeight), .6f, 3.f);
}

std::shared_ptr<Material> sheetMaterial(const WaterfallSettings& settings) {
    const float lanes = std::clamp(settings.width*3.f, 3.f, 32.f);
    auto color = makeTexture("Waterfall rivulets", static_cast<unsigned>(lanes*16)+128, 128,
        [lanes](float u, float v) {
            const float across = u*lanes;
            const float bend = noise(across*.65f, v, 2)-.5f;
            const float strand = noise(across*2+1.4f*bend, v, 3);
            const float filament = noise(across*6+2*bend, v, 5);
            // Thin aerated strands meander within the broader clear channels.
            // Each strand thins and breaks along the fall as its coverage varies.
            const float path = across*2.85f+.8f*bend+.68f*strand;
            const float core = std::max(0.f, 1-4.3f*std::abs(std::remainder(path,1.f)));
            const float aeration = core*core*std::clamp(1.7f*noise(across*2.7f+4, v, 4)-.25f, 0.f, 1.f);
            const float body = std::clamp((strand-.22f)*.96f+filament*.21f, 0.f, 1.f);
            const float white = std::min(1.f, body+.78f*aeration);
            const float edge = std::min(u, 1-u)*lanes;
            const float cover = std::clamp((edge-.055f-(1-strand)*.24f)*5.f, 0.f, 1.f);
            return std::array<float,4>{.26f+.61f*white, .54f+.40f*white, .60f+.36f*white,
                                       cover*std::min(1.f, .31f+.48f*body+.38f*aeration)};
        });
    auto material = std::make_shared<Material>();
    material->name = "Flowing water";
    material->baseColorTexture = color;
    material->normalTexture = Texture::normalHeightFromBump(*color, .15f/lanes);
    material->advanced.uvSpeed.y = -settings.flowSpeed/sheetTileLength(settings);
    material->advanced.clearcoat = .52f;
    material->roughness = .18f;
    material->alphaMode = AlphaMode::Blend;
    material->doubleSided = true;
    return material;
}

float smoothRamp(float x) {
    x = std::clamp(x, 0.f, 1.f);
    return x*x*(3-2*x);
}

void connectRows(Mesh& mesh, unsigned top, unsigned bottom, unsigned columns) {
    for (unsigned c=0; c<columns; ++c)
        mesh.indices.insert(mesh.indices.end(), {top+c,bottom+c,top+c+1, top+c+1,bottom+c,bottom+c+1});
}

void finishPart(Mesh& mesh, unsigned first, std::shared_ptr<Material> material) {
    mesh.parts.push_back({first, static_cast<unsigned>(mesh.indices.size())-first,
                          static_cast<unsigned>(mesh.materials.size())});
    mesh.materials.push_back(std::move(material));
}

void surfaceNormals(Mesh& mesh) {
    for (std::size_t i=0; i<mesh.indices.size(); i+=3) {
        auto& a = mesh.vertices[mesh.indices[i]];
        auto& b = mesh.vertices[mesh.indices[i+1]];
        auto& c = mesh.vertices[mesh.indices[i+2]];
        const Vec3 normal = cross(b.position-a.position, c.position-a.position);
        for (auto* vertex : {&a,&b,&c}) vertex->normal = vertex->normal+normal;
    }
    for (auto& vertex : mesh.vertices)
        vertex.normal = vertex.position.y == 0 ? Vec3{0,1,0} : normalized(vertex.normal);
}

Vec3 sheetPosition(const WaterfallSettings& settings, float t, float across) {
    const float reach = waterfallImpactOffset(settings);
    const float corrugation = std::sin(across*8*pi+.6f*t) + .36f*std::sin(across*17*pi-t);
    const float depth = std::min({reach*.10f, settings.width*.05f, .065f});
    const float fold = 4*t*(1-t);
    return {(across-.5f)*settings.width, -settings.dropHeight*t*t,
            reach*t*(2-t) + depth*corrugation*fold*fold};
}

std::shared_ptr<Material> aeratedMaterial(const WaterfallSettings& settings) {
    auto material = std::make_shared<Material>();
    material->name = "Entrained air";
    material->baseColorTexture = makeTexture("Stretching whitewater threads", 64, 128, [](float u, float v) {
        const float curl = noise(u*3, v, 4)-.5f;
        const float filament = noise(u*14+curl*2, v, 5);
        const float bubble = noise(u*7+filament, v, 14);
        const float air = smoothRamp((filament*.65f+bubble*.35f-.24f)*2.5f);
        const float feather = smoothRamp(6*std::min(u,1-u));
        return std::array<float,4>{.75f+.24f*air,.86f+.14f*air,.89f+.11f*air,feather*air*.93f};
    });
    material->advanced.uvSpeed.y = -settings.flowSpeed/sheetTileLength(settings);
    material->roughness = .46f;
    material->emissive = {.012f,.018f,.02f};
    material->alphaMode = AlphaMode::Blend;
    material->doubleSided = true;
    return material;
}

std::shared_ptr<Mesh> makeSheet(const WaterfallSettings& settings) {
    constexpr unsigned columns=48, rows=40;
    auto mesh = std::make_shared<Mesh>();
    std::array<float,rows+1> flowV{};
    const float tile = sheetTileLength(settings);
    const float gain = std::clamp(std::sqrt(settings.dropHeight)*1.1f, .55f, 3.8f);
    const float reach = waterfallImpactOffset(settings);
    for (unsigned r=1; r<=rows; ++r) {
        const float t = (float(r)-.5f)/rows;
        const float dy = -2*settings.dropHeight*t, dz = 2*reach*(1-t);
        // V measures travel time. The same scrolling texture stretches as the
        // current accelerates; its phase and metre scale match the stream at the lip.
        const float velocityRatio = std::sqrt(1+gain*gain*t*t);
        flowV[r] = flowV[r-1]+std::hypot(dy,dz)/(rows*tile*velocityRatio);
    }
    for (unsigned c=0; c<=columns; ++c) {
        const float u = float(c)/columns;
        mesh->vertices.push_back({sheetPosition(settings,0,u), {}, {u,0}});
    }

    // At the lip the seven strips share vertices. As the curtain thins, small
    // streams at either margin take independent paths and leave real gaps.
    constexpr std::array<unsigned,8> boundary{0,2,5,8,40,44,47,48};
    constexpr std::array<float,7> onset{.20f,.43f,.57f,.44f,.31f,.50f,.26f};
    for (unsigned band=0; band<onset.size(); ++band) {
        const unsigned left=boundary[band], right=boundary[band+1];
        const bool middle = band==3;
        unsigned previous = left;
        for (unsigned r=1; r<=rows; ++r) {
            const float t=float(r)/rows;
            const float split=smoothRamp((t-onset[band])/(1-onset[band]));
            const float trim=middle ? .021f : float(right-left)/columns*.30f;
            const float wander = middle ? 0.f : std::sin(band*1.9f+t*5.2f)*trim*.55f*split;
            const auto row = static_cast<unsigned>(mesh->vertices.size());
            for (unsigned c=left; c<=right; ++c) {
                const float u=float(c)/columns;
                const float across = u+std::lerp(trim,-trim,float(c-left)/(right-left))*split+wander;
                auto p = sheetPosition(settings,t,across);
                if (!middle)
                    p.z += reach*.055f*std::sin(band*2.7f+t*4)*split*4*t*(1-t);
                mesh->vertices.push_back({p, {}, {u,flowV[r]}});
            }
            connectRows(*mesh,previous,row,right-left);
            previous=row;
        }
    }
    finishPart(*mesh,0,sheetMaterial(settings));

    // White air pockets arise at different heights, widen and braid toward the
    // plunge. Their roots are narrow; gaps keep the clear film visible between them.
    const auto firstAir = static_cast<unsigned>(mesh->indices.size());
    const unsigned threads = std::clamp(static_cast<unsigned>(settings.width*3)+4u, 6u, 26u);
    for (unsigned i=0; i<threads; ++i) {
        const float center = .185f+.63f*(i+.5f)/threads;
        const unsigned start = 10u+(i*17u)%19u;
        unsigned previous=0;
        for (unsigned r=start; r<=rows; ++r) {
            const float t=float(r)/rows, age=float(r-start)/(rows-start);
            const float width=(.018f+.77f*smoothRamp(age))*.65f/threads;
            const float strand=center+.18f/threads*std::sin(7*t+2.3f*i);
            const auto row = static_cast<unsigned>(mesh->vertices.size());
            for (unsigned c=0; c<=3; ++c) {
                const float u=float(c)/3;
                auto p = sheetPosition(settings,t,strand+(u-.5f)*width);
                p.z += std::min({.025f, settings.width*.012f, reach*.03f})*(.6f+.4f*age);
                mesh->vertices.push_back({p, {}, {u,flowV[r]+i*.37f}});
            }
            if (r>start) connectRows(*mesh,previous,row,3);
            previous=row;
        }
    }
    finishPart(*mesh,firstAir,aeratedMaterial(settings));
    surfaceNormals(*mesh);
    mesh->generateTangents();
    return mesh;
}

// A narrow outlet starts as a coherent sheet. This profile bends forward with
// flight time, then develops small folds and separates at the thinning edges.
Vec3 spillwayPosition(const WaterfallSettings& settings, float t, float across) {
    const float fall = settings.dropHeight;
    const float reach = waterfallImpactOffset(settings);
    const float start = std::sqrt(std::min(.036f / fall, .055f));
    const float emerging = std::max(0.f,(t-start)/(1-start));
    const float flare = emerging*(1.34f-.34f*emerging);
    const float lip = settings.lipWidth > 0 ? settings.lipWidth : settings.width;
    const float width = std::lerp(lip, settings.width, flare);
    const float foldEnvelope = smoothRamp((t-start)*3.2f)*smoothRamp((1-t)*5.f);
    const float foldDepth = std::min({width*.058f, reach*.083f, fall*.021f});
    const float rolls = .59f*std::sin(across*19.f+t*11.f)
                      + .31f*std::sin(across*44.f-t*17.f)
                      + .18f*std::sin(across*91.f+t*27.f);
    const float wander = foldEnvelope*(.034f*std::sin(t*16.f+across*2.f)
                       + .019f*std::sin(t*74.f+across*8.f)*t);
    return {(across-.5f+wander)*width, -fall*t*t,
            reach*t*(2.f-t) + foldDepth*foldEnvelope*rolls};
}

Vec3 spillwayNormal(const WaterfallSettings& settings, float t, float across) {
    if (t==0) return {0,1,0};
    constexpr float step=.002f;
    const auto along = spillwayPosition(settings,std::min(1.f,t+step),across)
                     - spillwayPosition(settings,std::max(0.f,t-step),across);
    const auto width = spillwayPosition(settings,t,across+step)
                     - spillwayPosition(settings,t,across-step);
    // Use derivatives per unit parameter so small valid spouts retain normals.
    return normalized(cross(along*(1/step),width*(1/step)));
}

// The coverage, refracting normals and optical depth share a periodic relief
// field. A roll in the film briefly catches light as it turns across the flow.
// Clear channels between the folds transmit the background.
struct FilmSample {
    float relief, ridge, body, cover;
};
FilmSample filmSample(float u, float v) {
    const float sweep = noise(u*3.1f+7.f,v,4)-.5f;
    const float ripple = noise(u*14.f+2.f*sweep,v,11)-.5f;
    const float curl = u+.065f*sweep+.029f*ripple+.014f*(noise(u*17.f,v,37)-.5f);
    const float vein = noise(curl*9.f+11.f,v,5);
    const float wave = noise(curl*22.f+vein,v,8);
    const float fleck = noise(curl*68.f+.6f*wave,v,48);
    const float bead = noise(curl*107.f+1.1f*fleck,v,112);
    const float relief = .37f*vein+.30f*wave+.16f*fleck+.086f*bead+.084f*(ripple+.5f);
    const float lip = std::min(u,1-u);
    const float envelope = smoothRamp((lip-.019f*(1.f-wave))*53.f);
    const float rim = smoothRamp(1.f-std::abs(lip-.034f-.02f*sweep)*58.f);
    const float line = smoothRamp(1.f-std::abs(vein+.29f*wave+.09f*fleck-.71f)*11.f);
    const float glint = smoothRamp((bead+.47f*fleck-1.11f)*5.5f);
    const float ridge = std::max(glint, std::max(rim, line)*smoothRamp((fleck*.55f+wave*.45f-.29f)*2.8f));
    const float body = smoothRamp((relief-.22f)*1.95f);
    return {relief, ridge, body, envelope*(.32f+.42f*body+.26f*ridge)};
}

std::shared_ptr<Material> spillwayMaterial(float scroll) {
    constexpr unsigned width=256, height=512;
    auto heightMap = makeTexture("Spillway flow relief", width, height, [](float u, float v) {
        const float h=filmSample(u,v).relief;
        return std::array<float,4>{h,h,h,1};
    });
    auto material = std::make_shared<Material>();
    material->name = "Clear spillway water";
    material->baseColorTexture = makeTexture("Spillway clear film coverage", width, height,
        [](float u, float v) {
            const auto s=filmSample(u,v);
            const float light=std::min(1.f,.17f+.54f*s.body+.66f*s.ridge);
            return std::array<float,4>{light, light, light, s.cover};
        });
    material->advanced.surfaceTexture = makeTexture("Spillway optical depth",width,height,
        [](float u, float v) {
            const auto s=filmSample(u,v);
            // Coat, micro-roughness, transmission, thickness. Folds scatter
            // more light. The smooth central film stays almost transparent.
            return std::array<float,4>{.52f+.48f*s.body,.55f+.45f*s.relief,
                (.99f-.43f*s.body)*(1.f-.91f*s.ridge), .24f+.76f*s.relief};
        });
    material->normalTexture = Texture::normalHeightFromBump(*heightMap,.031f);
    material->normalScale = 1.39f;
    material->advanced.coatNormalTexture = material->normalTexture;
    material->advanced.clearcoatNormalScale = .69f;
    material->advanced.uvSpeed.y = -scroll;
    material->advanced.clearcoat = .45f;
    material->advanced.clearcoatRoughness = .17f;
    material->advanced.transmission = .86f;
    material->advanced.ior = 1.333f;
    material->advanced.specular = .86f;
    material->advanced.thickness = 1.57f;
    material->roughness = .16f;
    material->alphaMode = AlphaMode::Blend;
    material->doubleSided = true;
    return material;
}

std::shared_ptr<Material> spillwayAeration(float scroll) {
    auto material = std::make_shared<Material>();
    material->name = "Spillway bubbles";
    material->baseColorTexture = makeTexture("Spillway broken bubble threads", 128, 384,
        [](float u, float v) {
            const float curl = noise(u*3.6f+1.f, v, 29)-.5f;
            const float pockets = noise(u*7.f+3.1f*curl, v, 65);
            const float beads = noise(u*23.f+1.4f*pockets, v, 141);
            const float air = smoothRamp((pockets*.52f+beads*.48f-.42f)*3.4f);
            const float edge = smoothRamp(std::min(u,1-u)*7.f);
            return std::array<float,4>{.99f,.98f,.95f,.59f*edge*air};
        });
    material->advanced.uvSpeed.y = -scroll*1.14f;
    material->emissive = {.086f, .081f, .073f};
    material->roughness = .58f;
    material->alphaMode = AlphaMode::Blend;
    material->doubleSided = true;
    return material;
}

// A sine/cosine pair moves a fold down the sheet using only standard mesh
// morphs. Both the film and the air strands sample this field in local space.
// Pinned ends keep the opening sealed and the impact on its authored line.
void addSpillwayMotion(Mesh& mesh, const WaterfallSettings& settings) {
    const float fall = settings.dropHeight;
    const float width = settings.width;
    const float lateral = std::min({.025f, .039f*width, .013f*fall});
    const float depth = std::min(lateral*.84f, waterfallImpactOffset(settings)*.052f);
    const float h = std::min(.001f, .002f*fall);
    for (unsigned phase=0; phase<2; ++phase) {
        auto& target = mesh.morphTargets.emplace_back();
        target.name = phase==0 ? "Spillway cosine" : "Spillway sine";
        target.positions.reserve(mesh.vertices.size());
        target.normals.reserve(mesh.vertices.size());
        target.tangents.reserve(mesh.vertices.size());
        const auto displacement = [&](Vec3 p) {
            const float f = std::clamp(-p.y/fall, 0.f, 1.f);
            const float envelope = smoothRamp((f-.028f)/.22f)*smoothRamp((.99f-f)/.16f);
            const float x = p.x/width;
            const float angle = spillwayWaveSpan*std::sqrt(f) + 2.4f*x
                              + .47f*std::sin(34.f*f+9.f*x) - phase*pi*.5f;
            return Vec3{lateral*std::sin(angle), 0, depth*std::cos(angle)} * envelope;
        };
        for (const auto& vertex : mesh.vertices) {
            const auto p = vertex.position;
            target.positions.push_back(displacement(p));
            // Transform the local surface basis by the displacement gradient.
            // Retaining the undeformed normals would leave the highlights fixed.
            const Vec3 dx = (displacement(p+Vec3{h,0,0})-displacement(p-Vec3{h,0,0}))*(.5f/h);
            const Vec3 dy = (displacement(p+Vec3{0,h,0})-displacement(p-Vec3{0,h,0}))*(.5f/h);
            const auto deform = [&](Vec3 v) { return v + dx*v.x + dy*v.y; };
            const Vec3 tangent{vertex.tangent[0], vertex.tangent[1], vertex.tangent[2]};
            const Vec3 t = normalized(deform(tangent));
            const Vec3 n = normalized(cross(t, deform(cross(vertex.normal, tangent))));
            target.normals.push_back(n-vertex.normal);
            target.tangents.push_back(t-tangent);
        }
    }
}

std::shared_ptr<Mesh> makeSpillwaySheet(const WaterfallSettings& settings) {
    constexpr unsigned columns=48, rows=56;
    const float fall = settings.dropHeight;
    const float reach = waterfallImpactOffset(settings);
    const float tile = sheetTileLength(settings);
    const float gain = std::clamp(std::sqrt(fall)*1.25f, .65f, 4.5f);
    const float scroll = settings.flowSpeed/tile;
    std::array<float,rows+1> flow{};
    for (unsigned r=1; r<=rows; ++r) {
        const float t=(float(r)-.5f)/rows;
        const float velocityRatio=std::sqrt(1+gain*gain*t*t);
        flow[r]=flow[r-1]+std::hypot(2*fall*t, 2.f*reach*(1.f-t))/(rows*tile*velocityRatio);
    }

    auto mesh=std::make_shared<Mesh>();
    constexpr std::array<unsigned,8> boundaries{0,3,7,11,37,42,46,48};
    constexpr std::array<float,6> separation{.25f,.37f,.51f,.46f,.58f,.33f};
    const auto gap = [&](unsigned seam, float t) {
        if (seam==0 || seam==separation.size()+1) return 0.f;
        const float start=separation[seam-1];
        const float tear=smoothRamp((t-start)/(1-start));
        return tear*(.003f+.009f*noise(float(seam)+.5f,.2f+.62f*t,7));
    };
    for (unsigned strip=0; strip<boundaries.size()-1; ++strip) {
        const unsigned left=boundaries[strip], right=boundaries[strip+1];
        unsigned previous=0;
        for (unsigned r=0; r<=rows; ++r) {
            const float t=float(r)/rows;
            const float trimLeft=gap(strip,t), trimRight=gap(strip+1,t);
            const auto first=static_cast<unsigned>(mesh->vertices.size());
            for (unsigned c=left; c<=right; ++c) {
                const float u=float(c)/columns;
                const float across=u+std::lerp(trimLeft,-trimRight,float(c-left)/(right-left));
                mesh->vertices.push_back({spillwayPosition(settings,t,across),
                                          spillwayNormal(settings,t,across), {u,flow[r]}});
            }
            if (r) connectRows(*mesh,previous,first,right-left);
            previous=first;
        }
    }
    finishPart(*mesh,0,spillwayMaterial(scroll));

    // Entrained bubbles collect in narrow, discontinuous threads near the plunge.
    const auto firstAir=static_cast<unsigned>(mesh->indices.size());
    const unsigned threads=std::clamp(static_cast<unsigned>(settings.width*2)+7u, 7u, 20u);
    const float lift=std::min({.014f, settings.width*.012f, reach*.035f});
    for (unsigned i=0; i<threads; ++i) {
        const float center=.12f+.76f*(i+.5f)/threads;
        const unsigned start=40u+(i*7u)%11u;
        unsigned previous=0;
        for (unsigned r=start; r<=rows; ++r) {
            const float t=float(r)/rows, age=float(r-start)/(rows-start);
            const float width=(.022f+1.61f*smoothRamp(age))*.76f/threads;
            const float strand=center+(.46f*std::sin(27.f*t+2.7f*i)+.19f*std::sin(67.f*t+i))/threads;
            const auto first=static_cast<unsigned>(mesh->vertices.size());
            for (unsigned c=0; c<=5; ++c) {
                const float u=float(c)/5, across=strand+(u-.5f)*width;
                auto p=spillwayPosition(settings,t,across);
                const auto normal=spillwayNormal(settings,t,across);
                p.z+=lift;
                mesh->vertices.push_back({p,normal,{u,flow[r]+i*.619f}});
            }
            if (r>start) connectRows(*mesh,previous,first,5);
            previous=first;
        }
    }
    finishPart(*mesh,firstAir,spillwayAeration(scroll));
    mesh->generateTangents();
    addSpillwayMotion(*mesh, settings);
    return mesh;
}

std::shared_ptr<Material> foamMaterial(float scroll, bool tail) {
    auto texture = makeTexture(tail ? "Downstream foam lace" : "Waterfall impact froth", 96, 192,
                               [tail](float u, float v) {
        const float eddy = noise(3.2f*u+.7f,v,3);
        const float cells = noise(9*u+eddy*2,v+.05f*eddy,11);
        const float lace = smoothRamp(1-std::abs(cells-.53f)*9);
        const float bubble = noise(32*u+cells*2,v,33);
        const float edge = smoothRamp((std::min(u,1-u)-.09f*(1-cells))*7);
        const float mass = tail ? smoothRamp((eddy+.18f*bubble-.47f)*3.2f) : .45f+.55f*eddy;
        const float cover = edge*mass*(.17f+.63f*lace+.20f*bubble);
        const float white = .58f+.30f*lace+.12f*bubble;
        return std::array<float,4>{.64f+.35f*white,.81f+.18f*white,.85f+.15f*white,cover};
    });
    auto material = std::make_shared<Material>();
    material->name = tail ? "Drifting foam" : "Impact foam";
    material->baseColorTexture = texture;
    material->advanced.uvSpeed.y = -scroll;
    material->emissive = {.017f,.020f,.020f};
    material->roughness = .68f;
    material->alphaMode = AlphaMode::Blend;
    material->doubleSided = true;
    return material;
}

std::shared_ptr<Mesh> makeFoam(const WaterfallSettings& settings) {
    auto mesh = std::make_shared<Mesh>();
    const float spread = std::clamp(std::sqrt(settings.width*settings.dropHeight)*.24f, .12f, 2.4f);
    const float waterline = -settings.dropHeight+std::min(settings.dropHeight*.024f, .035f);
    const float impactZ = waterfallImpactOffset(settings);
    const unsigned plumes = std::clamp(static_cast<unsigned>(settings.width*2)+2u,4u,24u);
    const float spacing = settings.width/plumes;
    // Both layers advect down +Z. Overlapping short boils cover the impact line.
    // The longer plumes separate, thin and leave open pool between drifting islands.
    for (bool tail : {false,true}) {
        const auto first = static_cast<unsigned>(mesh->indices.size());
        const float tile = spread*(tail ? 1.52f : .91f);
        for (unsigned i=0; i<plumes; ++i) {
            const float center = ((i+.5f)/plumes-.5f)*settings.width;
            const float seed = noise(i+.3f,.23f,7);
            const float start = spread*(tail ? .03f+seed*.32f : -.38f+seed*.17f);
            const float length = spread*(tail ? 1.7f+1.6f*seed : .85f+.48f*seed);
            const float breadth = spacing*(tail ? .82f+seed*.6f : 1.80f+seed*.55f);
            constexpr unsigned rows=18, columns=5;
            unsigned previous=0;
            for (unsigned row=0; row<=rows; ++row) {
                const float along=float(row)/rows;
                const float z=start+along*length;
                const float arc=std::sin(pi*along);
                const float cap=.018f+.982f*std::pow(std::max(0.f,arc),tail ? .56f : .38f);
                const float drift=spread*along*(.31f*std::sin(i*4.3f+along*2.7f)+.42f*center/settings.width);
                const auto top=static_cast<unsigned>(mesh->vertices.size());
                for (unsigned c=0; c<=columns; ++c) {
                    const float u=float(c)/columns;
                    const float bend=1+.14f*std::sin(5.3f*i+along*9+1.8f*u);
                    const float x=center+drift+(u-.5f)*cap*breadth*bend;
                    mesh->vertices.push_back({{x,waterline,impactZ+z}, {0,1,0}, {u,z/tile+i*.29f}});
                }
                if (row) connectRows(*mesh,previous,top,columns);
                previous=top;
            }
        }
        finishPart(*mesh,first,foamMaterial(settings.flowSpeed*(tail ? .37f : .44f)/tile,tail));
    }
    mesh->generateTangents();
    return mesh;
}
}

void addWaterfallVisuals(Actor& root, const WaterfallSettings& settings) {
    const auto attach = [&root](const char* key, const char* name, std::shared_ptr<Mesh> mesh) -> MeshComponent& {
        auto& visual = root.addComponent<MeshComponent>(name, std::move(mesh));
        visual.setSavedId(key);
        visual.color = {1,1,1};
        visual.castsShadow = false;
        visual.receivesDecals = false;
        return visual;
    };
    if (settings.profile == WaterfallProfile::ClearSpillway) {
        // Keep the actor at the lip but sort the sheet and foam together at
        // the impact. This also lets a valve retract the sheet about its foot.
        const Vec3 impact{0, -settings.dropHeight, waterfallImpactOffset(settings)};
        auto sheet = makeSpillwaySheet(settings);
        for (auto& vertex : sheet->vertices) vertex.position = vertex.position-impact;
        sheet->invalidateBounds();
        attach("waterfall.sheet", "Falling sheet", std::move(sheet)).transform.position = impact;
        return;
    }
    attach("waterfall.sheet", "Falling sheet", makeSheet(settings));
    attach("waterfall.foam", "Impact foam", makeFoam(settings));
}
}
